#include <schemata/query/tracker.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <string>
#include <string_view>

#include <schemata/query/query.h>
#include <schemata/schema/differ.h>
#include <schemata/sql/dml.h>

#include "core/format.h"

namespace schemata {
namespace {

/// The savepoint each `save_within()` runs under.
constexpr std::string_view save_within_savepoint = "schemata_save_within";

/// Run one statement and its bindings.
void run(driver::Connection& connection, const SqlFragment& fragment) {
    auto stmt = connection.prepare_cached(fragment.text);
    bind_params(*stmt, fragment.params);
    (void)stmt->step();
}

/// Run an UPDATE or DELETE addressed by key, and refuse one that reached more
/// than one row.
///
/// The WHERE clause names the model's key, and only the database can make
/// that key unique. A model keyed on columns the table is not keyed on -- a
/// key moved in the model and not yet in the database -- addresses every row
/// sharing the value, and saving one entity rewrote or deleted all of them
/// while reporting one statement. Raised inside the save's own transaction or
/// savepoint, so the rows are put back rather than reported as saved.
///
/// More than one, and not "anything but one": a statement that reaches no row
/// is not an error, as `Context::save_changes` documents. The MySQL family
/// counts the rows an UPDATE changed rather than the rows it matched, unless
/// the connection was opened with `MySqlOptions::found_rows`, so there a second
/// row already holding the new values goes uncounted -- which is also the one
/// case where reaching it wrote nothing.
void run_keyed(driver::Connection& connection, const SqlFragment& fragment, const Table& table,
               std::string_view what) {
    run(connection, fragment);
    const auto reached = connection.affected_rows();
    if (reached <= 1) {
        return;
    }
    throw schema_error(detail::format(
        "schemata: {} one '{}' entity reached {} rows, so the columns the model keys that "
        "table on do not single out a row in the database -- its primary key is not the "
        "model's. Nothing was saved. verify_schema() reports the difference, and "
        "ensure_schema() with allow_destructive moves the key once the rows allow it.",
        what, table.name, reached));
}

/// A key as it would read in a message. Keys are integers or text in
/// practice, and anything else is not worth a special case here.
[[nodiscard]] std::string describe_key(const Value& value) {
    switch (value.kind()) {
        case ColumnType::int8:
        case ColumnType::int16:
        case ColumnType::int32:
        case ColumnType::int64:
            return detail::format("{}", value.as_int64());
        case ColumnType::text:
            return detail::format("'{}'", value.as_text());
        default:
            return "that key";
    }
}

/// Every primary key column of `row`, as it would read in a message.
[[nodiscard]] std::string describe_row_key(const Table& table, const std::vector<Value>& row) {
    std::string out;
    for (std::size_t i = 0; i < table.columns.size() && i < row.size(); ++i) {
        if (!table.columns[i].primary_key) {
            continue;
        }
        if (!out.empty()) {
            out += ", ";
        }
        out += describe_key(row[i]);
    }
    return out;
}

/// Whether the entity at `entity` holds the key `row` was stored under.
[[nodiscard]] bool holds_key(const Table& table, const std::vector<Value>& row, void* entity) {
    bool keyed = false;
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        const Column& column = table.columns[i];
        if (!column.primary_key) {
            continue;
        }
        if (!column.get || i >= row.size() || !(column.get(entity) == row[i])) {
            return false;
        }
        keyed = true;
    }
    return keyed;
}

/// Whether `row` of `table` points through `fk` at `target_row` of `target`.
///
/// Both rows as stored, column for column: what the database would compare
/// when one of them is deleted.
[[nodiscard]] bool points_at(const Table& table, const std::vector<Value>& row,
                             const ForeignKey& fk, const Table& target,
                             const std::vector<Value>& target_row) {
    // A key into another schema points at a table this model does not hold,
    // whatever it is called.
    if (!fk.referenced_schema.empty() || fk.referenced_table != target.name ||
        fk.columns.empty() || fk.columns.size() != fk.referenced_columns.size()) {
        return false;
    }
    for (std::size_t i = 0; i < fk.columns.size(); ++i) {
        const Column* local  = table.find_column(fk.columns[i]);
        const Column* remote = target.find_column(fk.referenced_columns[i]);
        if (local == nullptr || remote == nullptr) {
            return false;
        }
        const auto local_index  = static_cast<std::size_t>(local - table.columns.data());
        const auto remote_index = static_cast<std::size_t>(remote - target.columns.data());
        if (local_index >= row.size() || remote_index >= target_row.size() ||
            !(row[local_index] == target_row[remote_index])) {
            return false;
        }
    }
    return true;
}

} // namespace

void ChangeTracker::enter(void* entity, std::type_index type, EntityState state) {
    const Table* table = model_->find(type);
    if (table == nullptr) {
        throw query_build_error(
            "schemata: this entity is not registered in the model; call add<T>() first");
    }

    // Re-registering an entity replaces its state rather than duplicating
    // it, so add() then remove() on the same object is the last word instead
    // of two conflicting statements.
    //
    // Matched on the table as well as the address, because an address alone
    // is not an identity: an entity destroyed without forget() leaves its
    // slot free for something else, and rebinding a stale entry would read
    // the new object through the old type's accessors -- a string accessor
    // at the wrong offset. Re-pointing the entry is the repair; it costs one
    // comparison and turns memory corruption into correct behaviour.
    for (Entry& existing : entries_) {
        if (existing.entity != entity) {
            continue;
        }

        // A different table at the same address means a different entity --
        // the old object was destroyed without forget() and something else
        // took its slot -- so whatever snapshot is held describes something
        // that is no longer there.
        const bool rebound = existing.table != table;

        if (state == EntityState::added) {
            // Nothing to compare against: every column is new.
            existing.table = table;
            existing.state = state;
            existing.snapshot.clear();
            return;
        }

        auto now = capture(*table, entity);

        // The snapshot is what the DELETE is addressed by, and the row it
        // describes is the one this entity was tracked as. If the key the
        // entity holds now is a different one, two quite different things
        // look exactly alike from here: a key edited on a tracked entity,
        // where the snapshot's row is the one meant, and an object reused to
        // hold another row -- reassignment, or a loop local at the same
        // address -- where the snapshot's row is the one that must survive.
        // Keeping the old snapshot deleted the wrong row in the second case;
        // re-capturing it deleted the wrong row in the first. Refusing is the
        // only answer that is right in both.
        if (!rebound && !existing.snapshot.empty()) {
            for (std::size_t i = 0; i < table->columns.size(); ++i) {
                if (!table->columns[i].primary_key || i >= existing.snapshot.size() ||
                    now[i] == existing.snapshot[i]) {
                    continue;
                }
                throw query_build_error(detail::format(
                    "schemata: this '{}' entity is tracked as the row with key {}, and it now "
                    "holds key {}. Either the key was changed on a tracked entity or the object "
                    "was reused for a different row, and the two cannot be told apart from "
                    "here: guessing one deletes the row it used to hold, guessing the other "
                    "deletes a row nobody asked about. If it now stands for a different row, "
                    "forget() it and then track() or remove() it again; if the key was changed "
                    "by mistake, put it back.",
                    table->name, describe_row_key(*table, existing.snapshot),
                    describe_row_key(*table, now)));
            }
        }

        // The same row, so the snapshot is taken afresh, as track() says:
        // an entity reloaded after somebody else changed its row compares
        // against what the row holds now, not what it held when first seen.
        existing.table    = table;
        existing.state    = state;
        existing.snapshot = std::move(now);
        return;
    }

    Entry entry;
    entry.entity = entity;
    entry.table  = table;
    entry.state  = state;
    if (state != EntityState::added) {
        // An added entity has nothing to compare against: every column is
        // new. Only an existing row gets a snapshot.
        entry.snapshot = capture(*table, entity);
    }
    entries_.push_back(std::move(entry));
}

void ChangeTracker::release(const void* entity) noexcept {
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [&](const Entry& e) { return e.entity == entity; });
    if (it != entries_.end()) {
        entries_.erase(it);
    }

    // What was staged for it goes too. A rollback reached the entity through
    // these -- writing its withdrawn key back, and putting it back as pending
    // -- and forget() is the documented way to release an entity about to be
    // destroyed, so by then that write lands in freed memory, or in whatever
    // was allocated there next.
    //
    // Cleared in place rather than erased, because a savepoint mark is a
    // position in these lists and has to keep meaning the same place.
    if (staged_) {
        for (Entry& saved : staged_->entries) {
            if (saved.entity == entity) {
                saved.entity = nullptr;
            }
        }
        for (WrittenKey& key : staged_->keys) {
            if (key.entity == entity) {
                key.entity = nullptr;
            }
        }
    }
}

void ChangeTracker::clear() noexcept {
    entries_.clear();
    staged_.reset();
    stale_keys_.clear();
}

bool ChangeTracker::has_work(const Entry& entry) {
    if (entry.state != EntityState::unchanged) {
        return true;  // an insert or a delete always has something to do
    }
    for (std::size_t i = 0; i < entry.table->columns.size(); ++i) {
        const Column& column = entry.table->columns[i];
        if (!column.get) {
            continue;
        }
        // Key and identity columns count too, though nothing will be
        // written for them. `update_statement` refuses a key changed on a
        // tracked entity, with a message that says what to do instead --
        // and skipping them here meant that refusal was only ever reached
        // when some *other* column had also changed. On its own, the same
        // mistake returned 0 and reported success.
        if (!(column.get(entry.entity) == entry.snapshot[i])) {
            return true;
        }
    }
    return false;
}

bool ChangeTracker::has_work() const {
    return std::any_of(entries_.begin(), entries_.end(),
                       [](const Entry& entry) { return has_work(entry); });
}

std::vector<std::size_t> ChangeTracker::ordered_indices() const {
    // creation_order sorts tables so that a foreign key's target comes
    // first, which is the same order rows have to be inserted in.
    std::vector<std::string> cyclic;
    const auto               order = creation_order(*model_, &cyclic);

    std::vector<std::size_t> indices;
    indices.reserve(entries_.size());

    for (const Table* table : order) {
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            if (entries_[i].table == table) {
                indices.push_back(i);
            }
        }
    }

    // Tables in a dependency cycle cannot be ordered against each other, so
    // their rows keep the order they were registered in. A self-referencing
    // table is the usual case, and there the caller has to add the parent
    // before the child regardless -- no automatic ordering could know which
    // row is which.
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (std::find(indices.begin(), indices.end(), i) == indices.end()) {
            indices.push_back(i);
        }
    }
    return indices;
}

std::vector<bool> ChangeTracker::deletes_before_inserts() const {
    std::vector<bool> early(entries_.size(), false);

    // A key removed and added again in the same save. Inserting first meets
    // the old row's key, so its delete cannot wait for the rest.
    bool any = false;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const Entry& removed = entries_[i];
        if (removed.state != EntityState::removed) {
            continue;
        }
        for (const Entry& added : entries_) {
            if (added.state == EntityState::added && added.table == removed.table &&
                holds_key(*removed.table, removed.snapshot, added.entity)) {
                early[i] = true;
                any      = true;
                break;
            }
        }
    }
    if (!any) {
        return early;
    }

    // What points at a row going first, going first itself. Among the removed
    // that is simply more deletes, which the usual children-first order then
    // lines up; among the updated there is no order at all.
    const auto pointing_at_early = [&](const Entry& entry) -> const Entry* {
        for (const ForeignKey& fk : entry.table->foreign_keys) {
            for (std::size_t j = 0; j < entries_.size(); ++j) {
                if (early[j] && points_at(*entry.table, entry.snapshot, fk, *entries_[j].table,
                                          entries_[j].snapshot)) {
                    return &entries_[j];
                }
            }
        }
        return nullptr;
    };

    for (bool grew = true; grew;) {
        grew = false;
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            if (!early[i] && entries_[i].state == EntityState::removed &&
                pointing_at_early(entries_[i]) != nullptr) {
                early[i] = true;
                grew     = true;
            }
        }
    }

    for (const Entry& entry : entries_) {
        if (entry.state != EntityState::unchanged || !has_work(entry)) {
            continue;
        }
        if (const Entry* target = pointing_at_early(entry)) {
            throw query_build_error(detail::format(
                "schemata: this save deletes the '{}' row with key {} before anything is "
                "inserted, because it -- or a row it points at -- is removed and added again "
                "under the same key. A pending update to the '{}' row with key {} still points "
                "at it, and updates run after inserts: deleting first would meet the foreign "
                "key, or on a cascading one take the updated row with it and leave its UPDATE "
                "matching nothing. Save the update first, then the replacement.",
                target->table->name, describe_row_key(*target->table, target->snapshot),
                entry.table->name, describe_row_key(*entry.table, entry.snapshot)));
        }
    }
    return early;
}

std::size_t ChangeTracker::apply_all(driver::Connection&      connection,
                                    std::vector<WrittenKey>& written_keys,
                                    const std::vector<bool>& early) {
    const auto  dialect = connection.dialect();
    const auto  order   = ordered_indices();
    std::size_t applied = 0;

    // Deletes that cannot wait for the inserts, children first.
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const Entry& entry = entries_[*it];
        if (!early[*it]) {
            continue;
        }
        // Keyed like every other delete: going first is about order, not about
        // being trusted, and a model key the database does not enforce would
        // take the rows sharing it here as readily as anywhere else.
        run_keyed(connection, delete_statement(*entry.table, entry.snapshot, dialect),
                  *entry.table, "deleting");
        ++applied;
    }

    // Inserts, parents first.
    for (const std::size_t i : order) {
        Entry& entry = entries_[i];
        if (entry.state != EntityState::added) {
            continue;
        }
        run(connection, insert_statement(*entry.table, entry.entity, dialect));
        ++applied;

        // Read the generated key back, so the entity holds the row's actual
        // identity and anything referencing it can be given the real value
        // rather than a zero.
        if (const Column* identity = identity_column(*entry.table)) {
            WrittenKey key{entry.entity, identity, identity->get(entry.entity), Value{},
                           entry.table->name};
            identity->set(entry.entity, Value{connection.last_insert_id()});
            // Read back through the accessor, so it compares equal to the
            // copy a child's foreign key will hold, whatever width the
            // column is.
            key.written = identity->get(entry.entity);
            written_keys.push_back(std::move(key));
        }
    }
    return apply_rest(connection, order, applied, early);
}

void ChangeTracker::undo_written_keys(const std::vector<WrittenKey>& keys) noexcept {
    for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
        try {
            // Remembered before it is taken away. A copy of it may be sitting
            // in a child entity the tracker cannot reach, and that copy is
            // about to point at a row that will never exist. Taken from the
            // record rather than the entity, which may have been forgotten.
            stale_keys_.push_back(StaleKey{it->table, it->written});
            if (it->entity != nullptr) {
                it->column->set(it->entity, it->previous);
            }
        } catch (...) {
            // Whatever brought us here is the failure worth reporting.
        }
    }
}

void ChangeTracker::require_no_stale_foreign_keys() const {
    if (stale_keys_.empty()) {
        return;
    }

    for (const Entry& entry : entries_) {
        if (entry.state == EntityState::removed || entry.table == nullptr) {
            continue;
        }
        for (const ForeignKey& fk : entry.table->foreign_keys) {
            if (fk.columns.size() != 1) {
                continue;  // a composite key cannot be written by hand this way
            }
            const Column* local = entry.table->find_column(fk.columns.front());
            if (local == nullptr || !local->get) {
                continue;
            }

            const Value held = local->get(entry.entity);

            // Only a write of the column is a hazard. An UPDATE sends the
            // columns that differ from the snapshot and nothing else, so a
            // tracked row whose foreign key is what it was when tracked does
            // not write it at all -- and refusing it anyway blocked unrelated
            // work for good once somebody else legitimately took the id, which
            // SQLite hands straight back out after a rollback.
            if (entry.state == EntityState::unchanged) {
                const auto index = static_cast<std::size_t>(local - entry.table->columns.data());
                if (index < entry.snapshot.size() && held == entry.snapshot[index]) {
                    continue;
                }
            }

            for (const StaleKey& stale : stale_keys_) {
                if (!fk.referenced_schema.empty() || stale.table != fk.referenced_table ||
                    !(held == stale.value)) {
                    continue;
                }
                throw query_build_error(detail::format(
                    "schemata: '{}.{}' still holds {}, the key of a '{}' row whose insert "
                    "was rolled back. The parent's own key was put back, but a copy taken "
                    "into this entity by hand cannot be reached from here. Writing it now "
                    "would attach this row to whatever ends up with that key -- a "
                    "different row entirely on SQLite, which reuses ids, and a foreign key "
                    "violation on MySQL and MariaDB, which do not. Re-read the parent's "
                    "key after the retry and assign it again.",
                    entry.table->name, local->name, describe_key(stale.value),
                    fk.referenced_table));
            }
        }
    }
}

std::size_t ChangeTracker::apply_rest(driver::Connection&             connection,
                                      const std::vector<std::size_t>& order,
                                      std::size_t                     applied,
                                      const std::vector<bool>&        early) {
    const auto dialect = connection.dialect();

    // Updates. Order among them does not matter: every one addresses a row
    // that already exists and none creates a dependency.
    for (const std::size_t i : order) {
        Entry& entry = entries_[i];
        if (entry.state != EntityState::unchanged) {
            continue;
        }
        const auto statement =
            update_statement(*entry.table, entry.entity, entry.snapshot, dialect);
        if (!statement) {
            continue;  // nothing changed, so nothing is sent
        }
        run_keyed(connection, *statement, *entry.table, "updating");
        ++applied;
    }

    // Deletes, children first: the reverse of the insert order. Those that
    // could not wait for the inserts have already gone.
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        Entry& entry = entries_[*it];
        if (entry.state != EntityState::removed || early[*it]) {
            continue;
        }
        // By the snapshotted key, not the entity's current one: a key
        // changed on a tracked entity would otherwise address a different
        // row entirely, and delete it.
        run_keyed(connection, delete_statement(*entry.table, entry.snapshot, dialect),
                  *entry.table, "deleting");
        ++applied;
    }

    return applied;
}

void ChangeTracker::rebaseline() {
    // Anything applied has been applied, so the keys taken back earlier are
    // no longer a hazard to anything still pending.
    stale_keys_.clear();

    // What was added is now an ordinary row, what was updated matches its
    // snapshot again, and what was removed is gone. Without this, saving
    // twice would repeat every statement.
    std::vector<Entry> kept;
    kept.reserve(entries_.size());
    for (Entry& entry : entries_) {
        if (entry.state == EntityState::removed) {
            continue;
        }
        entry.state    = EntityState::unchanged;
        entry.snapshot = capture(*entry.table, entry.entity);
        kept.push_back(std::move(entry));
    }
    entries_ = std::move(kept);
}

std::size_t ChangeTracker::save_changes(driver::Connection& connection) {
    // Anything staged here belongs to a transaction that is over -- this call
    // is about to open one of its own, so no transaction of the caller's can
    // still be running.
    require_live_staging(connection);
    require_no_stale_foreign_keys();

    if (!has_work()) {
        // Nothing to send, so no transaction either. On SQLite that matters
        // beyond the round trip: BEGIN IMMEDIATE takes the write lock up
        // front, so a no-op save would block other writers for the busy
        // timeout or fail outright with SQLITE_BUSY.
        return 0;
    }

    // Decided before the transaction opens, so an order that cannot be had is
    // refused with nothing sent.
    const auto early = deletes_before_inserts();

    // Every entity this save has work for, as it stands now. Only a commit
    // whose outcome is unknown needs it, and by then the entities have been
    // baselined -- so it is taken here, as save_within() takes it.
    std::vector<Entry> before;
    for (const Entry& entry : entries_) {
        if (has_work(entry)) {
            before.push_back(entry);
        }
    }

    std::size_t             applied = 0;
    std::vector<WrittenKey> written;

    connection.begin();
    const auto generation = connection.transaction_generation();

    // The apply and the commit fail differently, which is why they are no
    // longer in one try. A statement that fails inside the transaction leaves
    // nothing behind once it is rolled back; a commit can fail having done its
    // work anyway.
    try {
        applied = apply_all(connection, written, early);
    } catch (...) {
        // Undone here rather than inside apply_all: those rows are gone, and
        // an entity still holding one of their ids would hand it to a child on
        // the retry.
        undo_written_keys(written);
        try {
            connection.rollback();
        } catch (...) {
            // The original failure is the one worth reporting.
        }
        throw;
    }

    try {
        connection.commit();
    } catch (...) {
        if (connection.transaction_loss() ==
            driver::Connection::TransactionLoss::outcome_unknown) {
            // The COMMIT may have been executed by a server that then lost the
            // connection. Then the rows are there, with the keys these
            // entities were given, and withdrawing them would write every one
            // of them a second time on the retry. So the work is staged
            // exactly as save_within() stages it and left for commit_within()
            // or rollback_within(), once somebody has looked at the data.
            // Every save until then is refused, because nothing else can be
            // said about entities whose rows may or may not exist.
            rebaseline();
            stage(generation, std::move(before), std::move(written));
            throw;
        }
        undo_written_keys(written);
        try {
            connection.rollback();
        } catch (...) {
            // The original failure is the one worth reporting.
        }
        throw;
    }

    rebaseline();
    return applied;
}

void ChangeTracker::stage(std::uint64_t generation, std::vector<Entry> entries,
                          std::vector<WrittenKey> keys) {
    if (!staged_) {
        staged_.emplace();
    }
    staged_->generation = generation;
    staged_->entries.insert(staged_->entries.end(), std::make_move_iterator(entries.begin()),
                            std::make_move_iterator(entries.end()));
    staged_->keys.insert(staged_->keys.end(), std::make_move_iterator(keys.begin()),
                         std::make_move_iterator(keys.end()));
}

void ChangeTracker::require_live_staging(const driver::Connection& connection) const {
    if (!staged_) {
        return;
    }
    if (connection.in_transaction() &&
        staged_->generation == connection.transaction_generation()) {
        return;
    }

    throw query_build_error(
        "schemata: this tracker still holds work staged inside a transaction that has "
        "since ended, and neither commit_within() nor rollback_within() was called to "
        "say how it went. Whether those rows survived cannot be known from here: "
        "carrying the staging forward would write them a second time if the transaction "
        "committed, and dropping it would lose them if it did not. That is also where a "
        "transaction ended by a statement inside it is left -- DDL's implicit commit, or a "
        "COMMIT or ROLLBACK sent as raw SQL -- because nothing here knows which of the two "
        "it was. Check the data and call whichever is true; otherwise use Context::begin() "
        "or Context::transaction(), which pair the calls for you.");
}

std::size_t ChangeTracker::save_within(driver::Connection& connection) {
    require_live_staging(connection);
    require_no_stale_foreign_keys();

    if (!connection.in_transaction()) {
        throw query_build_error(
            "schemata: save_within() applies changes inside a transaction the caller "
            "owns, and there is none open on this connection. Without one there is "
            "nothing to hold the work pending, and nothing to resolve it afterwards -- "
            "call save_changes(), which opens a transaction of its own.");
    }

    // Before anything is sent: a transaction the engine has already rolled
    // back, or a statement has already ended, is not one to join. Carrying on
    // is what used to run each statement on its own, committed at once, and
    // stage it as if the caller could still roll it back.
    connection.require_live_transaction("a save");

    if (!has_work()) {
        return 0;
    }

    // Before the savepoint, so an order that cannot be had is refused with
    // nothing sent.
    const auto early = deletes_before_inserts();

    // Every entity this save has work for, as it stands now. The caller's
    // transaction can still roll back after this returns, and then these
    // rows are gone and the entities have to go back to being pending.
    //
    // Recorded on every save, not only the first to touch an entity: the
    // rollback wants the row as the transaction found it and the last thing
    // the transaction did to it, and a savepoint wants a record on its own
    // side of the mark.
    std::vector<Entry> before;
    for (const Entry& entry : entries_) {
        if (has_work(entry)) {
            before.push_back(entry);
        }
    }

    // One savepoint around the save, so it is all or nothing inside the
    // caller's transaction. A statement failing does not end the transaction
    // on any engine, so without this the statements before the failure stayed
    // applied while every entity went back to pending -- and a caller who
    // caught the error and carried on applied them a second time.
    connection.savepoint(save_within_savepoint);

    std::vector<WrittenKey> written;
    std::size_t             applied = 0;
    try {
        applied = apply_all(connection, written, early);
        connection.release_savepoint(save_within_savepoint);
    } catch (...) {
        undo_written_keys(written);
        try {
            // Refused before it is sent if the failure took the whole
            // transaction with it, which leaves nothing to roll back to.
            connection.rollback_to(save_within_savepoint);
            connection.release_savepoint(save_within_savepoint);
        } catch (...) {
            // The failure that brought us here is the one worth reporting.
        }
        throw;
    }

    rebaseline();
    stage(connection.transaction_generation(), std::move(before), std::move(written));
    return applied;
}

ChangeTracker::StageMark ChangeTracker::stage_mark() const noexcept {
    if (!staged_) {
        return StageMark{};
    }
    return StageMark{staged_->entries.size(), staged_->keys.size()};
}

void ChangeTracker::restore_since(std::size_t entries, std::size_t keys) noexcept {
    if (!staged_) {
        return;
    }

    // Clamp rather than trust. A mark from before a resolve, or from another
    // tracker, would otherwise index past the end -- and this runs where
    // throwing is not an option.
    entries = std::min(entries, staged_->entries.size());
    keys    = std::min(keys, staged_->keys.size());

    try {
        const std::vector<WrittenKey> undo(
            staged_->keys.begin() + static_cast<std::ptrdiff_t>(keys), staged_->keys.end());
        undo_written_keys(undo);

        std::vector<const void*> restored;
        for (std::size_t i = entries; i < staged_->entries.size(); ++i) {
            Entry& first = staged_->entries[i];
            if (first.entity == nullptr ||
                std::find(restored.begin(), restored.end(), first.entity) != restored.end()) {
                // Forgotten since, or already restored from an earlier record.
                continue;
            }
            restored.push_back(first.entity);

            // Two things decide what the entity becomes, and they come from
            // opposite ends. The earliest record in range is the row as it
            // stood before any of this work -- which is what the database
            // holds again after the rollback, so it is the snapshot. The
            // caller's intent is the latest word: whatever the entity is
            // registered as now, or removed if the last save removed it and
            // dropped it from tracking.
            const auto live = std::find_if(entries_.begin(), entries_.end(),
                                           [&](const Entry& e) { return e.entity == first.entity; });
            const EntityState intent =
                live != entries_.end() ? live->state : EntityState::removed;
            const bool existed = first.state != EntityState::added;

            if (!existed && intent == EntityState::removed) {
                // Inserted and then deleted, and now neither happened: there
                // is nothing to insert and nothing to delete.
                if (live != entries_.end()) {
                    entries_.erase(live);
                }
                continue;
            }

            Entry back;
            back.entity = first.entity;
            back.table  = first.table;
            if (!existed) {
                // The row is gone again, so whatever the caller made of it
                // since, the first thing it needs is to be inserted.
                back.state = EntityState::added;
            } else {
                back.state = intent;
                if (intent != EntityState::added) {
                    back.snapshot = std::move(first.snapshot);
                }
            }

            if (live != entries_.end()) {
                *live = std::move(back);
            } else {
                entries_.push_back(std::move(back));
            }
        }
    } catch (...) {
        // Bookkeeping over memory already held, from a path that must not
        // throw.
    }

    staged_->entries.resize(entries);
    staged_->keys.resize(keys);
}

void ChangeTracker::rollback_within_to(StageMark mark) noexcept {
    restore_since(mark.entries, mark.keys);

    // `staged_` itself stays, even when it is now empty. An empty staging is
    // not the same as none: the transaction is still open, and `save_within()`
    // reads the generation held here to know it is still the same one.
}

void ChangeTracker::commit_within() noexcept {
    staged_.reset();
}

void ChangeTracker::rollback_within() noexcept {
    restore_since(0, 0);
    staged_.reset();
}

} // namespace schemata
