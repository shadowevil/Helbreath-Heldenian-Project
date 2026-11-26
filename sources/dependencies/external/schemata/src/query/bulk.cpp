#include <schemata/query/bulk.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include <schemata/core/identifier.h>
#include <schemata/query/query.h>
#include <schemata/sql/expr.h>

#include "core/format.h"
#include "driver/session_facts.h"
#include "query/named_table.h"
#include "schema/target_schema.h"

namespace schemata {
namespace {

// `bulk_kept_shorts` is the option's default under the name the tests and
// the comments here have for it.
static_assert(driver::StatementCacheOptions{}.max_partial_bulk_statements ==
              detail::bulk_kept_shorts);

/// The savepoint a call that joins the caller's transaction runs under:
/// `schemata_bulk_` and a number no other call in the process has had. MySQL
/// replaces a savepoint of the same name, so a fixed one would have taken the
/// caller's own of that name and then released it.
[[nodiscard]] std::string bulk_savepoint() {
    static std::atomic<std::uint64_t> calls{0};
    return detail::format("schemata_bulk_{}",
                          calls.fetch_add(1, std::memory_order_relaxed) + 1);
}

using detail::same_name;

[[nodiscard]] bool contains(const std::vector<std::string>& names, std::string_view name) {
    return std::any_of(names.begin(), names.end(),
                       [&](const std::string& held) { return same_name(held, name); });
}

/// The same columns, in any order. Neither list holds a name twice.
[[nodiscard]] bool same_columns(const std::vector<std::string>& a,
                                const std::vector<std::string>& b) {
    return a.size() == b.size() &&
           std::all_of(a.begin(), a.end(), [&](const std::string& name) {
               return contains(b, name);
           });
}

[[nodiscard]] std::string listed(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& name : names) {
        if (!out.empty()) {
            out += ", ";
        }
        out += name;
    }
    return out;
}

using detail::mapped_column;
using detail::require_distinct;

/// What a generated key holds before its entity is first saved: the zero a
/// tracked insert leaves unsent and replaces with the key the engine gave.
[[nodiscard]] bool is_unsaved_key(const Value& value) {
    const auto& storage = value.storage();
    if (const auto* signed_key = std::get_if<std::int64_t>(&storage)) {
        return *signed_key == 0;
    }
    if (const auto* unsigned_key = std::get_if<std::uint64_t>(&storage)) {
        return *unsigned_key == 0;
    }
    return false;
}

/// What one call writes, once its arguments have been checked: the table and
/// the schema it is in, as `BulkOptions` names them, and then the rest.
struct Write : detail::NamedTable {
    const Table*             modelled = nullptr;
    std::vector<std::string> columns;

    /// Parallel to `columns` where the model holds the table; empty otherwise.
    std::vector<const Column*> mapped;

    bool               upsert = false;
    detail::BulkUpsert plan;
};

/// The key an upsert names, or the primary key the model gives the table.
[[nodiscard]] std::vector<std::string> upsert_keys(const Table*       modelled,
                                                   std::string_view   table,
                                                   const BulkOptions& options) {
    if (!options.key_columns.empty()) {
        return options.key_columns;
    }
    std::vector<std::string> keys;
    if (modelled != nullptr) {
        for (const Column* key : modelled->key_columns()) {
            keys.push_back(key->name);
        }
    }
    if (keys.empty()) {
        throw query_build_error(detail::format(
            "schemata: an upsert into '{}' needs BulkOptions::key_columns: {}, so there is "
            "no primary key to key on by default",
            table,
            modelled != nullptr ? "the model gives the table none"
                                : "the model does not hold the table"));
    }
    return keys;
}

/// Check the options against the kind of write, and settle an upsert's key and
/// the columns it overwrites.
void plan_upsert(Write& write, const BulkOptions& options) {
    if (!write.upsert) {
        if (!options.key_columns.empty() || options.update_columns.has_value()) {
            throw query_build_error(
                "schemata: key_columns and update_columns say how an upsert treats a row "
                "that is already there, and insert_many() and insert_rows() only insert. "
                "Call upsert_many() or upsert_rows() to overwrite rows under their key.");
        }
        return;
    }

    auto keys = upsert_keys(write.modelled, write.shown, options);
    require_distinct(keys, "key_columns", write.shown);
    for (const auto& key : keys) {
        if (write.modelled != nullptr && mapped_column(*write.modelled, key) == nullptr) {
            throw query_build_error(detail::format(
                "schemata: the upsert into '{}' keys on '{}', which the model does not map "
                "as a column of it",
                write.shown, key));
        }
        if (!contains(write.columns, key)) {
            throw query_build_error(detail::format(
                "schemata: the upsert into '{}' keys on '{}', which is not one of the columns "
                "written. A row's key has to be sent for the engine to find the row it "
                "collides with.",
                write.shown, key));
        }
    }

    std::vector<std::string> updates;
    if (options.update_columns.has_value()) {
        updates = *options.update_columns;
        require_distinct(updates, "update_columns", write.shown);
        for (const auto& name : updates) {
            if (contains(keys, name)) {
                throw query_build_error(detail::format(
                    "schemata: update_columns names '{}', a key column of the upsert into "
                    "'{}'. The key is what finds the row, so it is not overwritten.",
                    name, write.shown));
            }
            if (!contains(write.columns, name)) {
                throw query_build_error(detail::format(
                    "schemata: update_columns names '{}', which is not one of the columns "
                    "written to '{}'. An upsert overwrites a column with the value the row "
                    "was sent with, so it has to be sent.",
                    name, write.shown));
            }
        }
    } else {
        for (const auto& column : write.columns) {
            if (!contains(keys, column)) {
                updates.push_back(column);
            }
        }
    }

    write.plan.keys    = std::move(keys);
    write.plan.updates = std::move(updates);
}

using detail::qualified_table;
using detail::refuse_lost_target;
using detail::require_target;
using detail::settle_target;

/// Refuse a value no engine stores alike, as a save refuses it.
void require_storable_row(const Write& write, const std::vector<Value>& row) {
    for (std::size_t i = 0; i < row.size(); ++i) {
        if (!write.mapped.empty()) {
            detail::require_storable(row[i], *write.modelled, *write.mapped[i]);
            continue;
        }
        // Tested first, so the message is only formatted for a value refused.
        if (std::holds_alternative<double>(row[i].storage()) &&
            !std::isfinite(row[i].as_real())) {
            detail::require_storable(row[i],
                                     detail::format("'{}.{}'", write.shown, write.columns[i]));
        }
    }
}

/// Refuse, as the caller's mistake, the key check's finding no table to read:
/// no such table (1146, or 1109 in a schema such as information_schema), a
/// default schema dropped since (1049), or no default schema and none named
/// (1046). A target schema gone is `refuse_lost_target()`'s. Any other error is
/// left to go on as it came.
void refuse_missing_table(const Write& write, const database_error& e) {
    const int code = e.native_code();
    if (code == 1046) {
        throw query_build_error(detail::format(
            "schemata: the upsert into '{}' found no table to check its key against: the "
            "connection has no default schema, and BulkOptions::schema names none. Name the "
            "table's schema there.",
            write.shown));
    }
    if (code == 1049 && write.target.name.empty()) {
        throw query_build_error(detail::format(
            "schemata: the upsert into '{}' found no table to check its key against. The "
            "connection's default schema is no longer on this server.",
            write.shown));
    }
    if (code != 1146 && code != 1109) {
        return;
    }
    throw query_build_error(detail::format(
        "schemata: the upsert into '{}' found no table of that name in {}, so there is no "
        "unique key to check its key against.{}",
        write.shown,
        write.target.name.empty()
            ? std::string{"the connection's default schema"}
            : detail::format("schema '{}'{}", write.target.name, write.target.alias_note),
        write.target.name.empty() && write.table.find('.') != std::string::npos
            ? detail::format(
                  " A schema-qualified name is not supported: '{}' is quoted as one "
                  "name, dot and all, not as a schema and a table in it. Name the "
                  "schema in BulkOptions::schema.",
                  write.table)
            : std::string{}));
}

/// The column sets `ON DUPLICATE KEY UPDATE` can fire on: the primary key and
/// every unique index, as the model has them or, for a table it does not
/// hold, as the server reports them.
[[nodiscard]] std::vector<std::vector<std::string>> unique_keys(driver::Connection& connection,
                                                                const Write&        write) {
    std::vector<std::vector<std::string>> keys;
    if (write.modelled != nullptr) {
        std::vector<std::string> primary;
        for (const Column* key : write.modelled->key_columns()) {
            primary.push_back(key->name);
        }
        if (!primary.empty()) {
            keys.push_back(std::move(primary));
        }
        for (const Column& column : write.modelled->columns) {
            if (column.unique) {
                keys.push_back({column.name});
            }
        }
        for (const Index& index : write.modelled->indexes) {
            if (index.unique) {
                keys.push_back(index.columns);
            }
        }
        return keys;
    }

    // Asked once per connection, table and target schema, and kept until the
    // statement cache is next emptied: a USE or DDL through the connection,
    // a session reset, a pool's catch-up. The pilot upserts every 20 ms, and
    // a SHOW INDEX each time was a round trip per call.
    auto&      facts = detail::session_facts(connection);
    const auto known = std::pair{write.target.name, write.table};
    if (const auto found = facts.unique_keys.find(known); found != facts.unique_keys.end()) {
        return found->second;
    }

    // SHOW INDEX rather than information_schema.STATISTICS: it finds the table
    // as a statement would, by its exact name and a TEMPORARY table first,
    // where STATISTICS lists no temporary table and MariaDB matches its name
    // there without regard to case -- `Foo` and `foo` as one table under
    // lower_case_table_names=0. And a table that is not there is an error,
    // not a table without a unique key.
    std::vector<std::string> names;
    std::vector<bool>        usable;
    try {
        auto stmt = connection.prepare("SHOW INDEX FROM " +
                                       qualified_table(write, connection.dialect()));

        // By name: MySQL adds Visible and Expression, MariaDB Ignored.
        int non_unique = -1;
        int key_name   = -1;
        int column     = -1;
        int sub_part   = -1;
        int expression = -1;
        for (int i = 0; i < stmt->column_count(); ++i) {
            const auto name = stmt->column_name(i);
            for (auto [wanted, slot] : {std::pair{"Non_unique", &non_unique},
                                        std::pair{"Key_name", &key_name},
                                        std::pair{"Column_name", &column},
                                        std::pair{"Sub_part", &sub_part},
                                        std::pair{"Expression", &expression}}) {
                if (same_name(name, wanted)) {
                    *slot = i;
                }
            }
        }
        if (non_unique < 0 || key_name < 0 || column < 0 || sub_part < 0) {
            throw query_build_error(detail::format(
                "schemata: SHOW INDEX FROM '{}' did not report the columns the upsert's key "
                "is checked against (Non_unique, Key_name, Column_name, Sub_part)",
                write.shown));
        }

        while (stmt->step()) {
            if (stmt->get_int64(non_unique) != 0) {
                continue;
            }
            const auto name = stmt->get_string(key_name);
            auto       at   = std::find(names.begin(), names.end(), name);
            if (at == names.end()) {
                names.push_back(name);
                keys.emplace_back();
                usable.push_back(true);
                at = names.end() - 1;
            }
            const auto i = static_cast<std::size_t>(at - names.begin());

            // A prefix part (Sub_part) or a functional one (an Expression, and
            // no Column_name) is unique over something other than the column,
            // so naming the columns is not keying on it: two rows that differ
            // past the prefix still collide.
            if (stmt->is_null(column) || !stmt->is_null(sub_part) ||
                (expression >= 0 && !stmt->is_null(expression))) {
                usable[i] = false;
                continue;
            }
            keys[i].push_back(stmt->get_string(column));
        }
    } catch (const database_error& e) {
        refuse_lost_target(connection, write, e.native_code());
        refuse_missing_table(write, e);
        throw;
    }

    std::vector<std::vector<std::string>> whole;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (usable[i]) {
            whole.push_back(std::move(keys[i]));
        }
    }
    try {
        facts.unique_keys.emplace(known, whole);
    } catch (...) {
        // Not remembered: the next call asks again, which is all it costs.
    }
    return whole;
}

/// Refuse a MySQL-family upsert whose key is not one the server keys on.
void require_unique_key(driver::Connection& connection, const Write& write) {
    const auto keys = unique_keys(connection, write);
    for (const auto& key : keys) {
        if (same_columns(key, write.plan.keys)) {
            return;
        }
    }

    std::string known;
    for (const auto& key : keys) {
        known += known.empty() ? "(" : ", (";
        known += listed(key);
        known += ")";
    }
    throw query_build_error(detail::format(
        "schemata: the upsert into '{}' keys on ({}), which is neither the primary key nor a "
        "unique index of the table{}. MySQL and MariaDB cannot be told what to key on: ON "
        "DUPLICATE KEY UPDATE fires on a collision with any unique key of the table, so the "
        "rows would be matched on {} and never on the columns named. Name the columns of the "
        "primary key or of a unique index.",
        write.shown, listed(write.plan.keys),
        write.modelled != nullptr ? " as the model has it" : "",
        known.empty()
            ? detail::format(
                  "nothing -- it has no unique key, and every row would be inserted{}",
                  write.modelled != nullptr
                      ? ""
                      : " (if it is a view, it has no keys of its own; upsert into "
                        "its base table)")
            : detail::format("its unique keys, {},", known)));
}

/// The server's `max_allowed_packet`, for this session.
///
/// Asked once per session and kept on the connection: the session's value is
/// read only, set from the global one when the session starts, so nothing a
/// caller sends can move it -- `SET SESSION` is refused by the server, and a
/// `SET GLOBAL` reaches only the sessions started after it. A session reset
/// starts one, and forgets this. Read every call, it was a round trip per
/// call for an answer that could not change.
[[nodiscard]] std::size_t max_allowed_packet(driver::Connection& connection) {
    auto& facts = detail::session_facts(connection);
    if (facts.max_allowed_packet.has_value()) {
        return *facts.max_allowed_packet;
    }

    // Not through the statement cache: asked once, it is not worth a place.
    std::size_t packet = 0;
    {
        auto stmt = connection.prepare("SELECT @@max_allowed_packet");
        if (stmt->step() && !stmt->is_null(0)) {
            const auto bytes = stmt->get_int64(0);
            packet           = bytes > 0 ? static_cast<std::size_t>(bytes) : 0;
        }
    }
    facts.max_allowed_packet = packet;
    return packet;
}

/// Whether a statement cut short is to be kept in the statement cache, making
/// room for it among the ones of its kind where it is.
///
/// A short statement's text is its shape -- the table, the columns, the kind
/// of write and the row count -- so a call repeated in the same shape finds
/// its statement prepared. But a caller whose row count varies sends a new
/// text every call, and left to the statement cache alone those would push
/// out everything else it holds. So a place that is another statement's has
/// to be earned by coming back:
///
/// - with a place free in the cache, it is kept at once;
/// - with the cache full, one not seen before is not kept, and is remembered;
///   one remembered -- sent a second time -- is kept as any statement is, and
///   the cache lets its least recently used go;
/// - never more than `StatementCacheOptions::max_partial_bulk_statements`
///   of them at once (16 unless set), nor more than half of what the cache
///   may hold -- none, in a cache of one. Past that, where the statement can
///   be sent as chunks instead (`composing`), it is not kept and the ones
///   kept stay, so a caller whose count varies stops preparing -- but for a
///   row count sent much more than the least sent of them, below. Where it
///   cannot, the one kept takes the place of the least recently sent of the
///   others.
///
/// So a shape that never comes back takes no statement's place, and one that
/// does costs a full cache one Prepare more than an empty one. Nor is one
/// kept that binds more than `bulk_default_parameters`: the bound is on how
/// many are kept, and one of 60,000 parameters is not one of 16.
///
/// What is remembered of the ones not kept is sized from the bound, twice it
/// and never fewer than `bulk_remembered_shorts`: a caller whose row counts
/// fit the bound sends no more than that many others between two sendings of
/// one, so each is still remembered when it comes back.
///
/// At the bound where `composing`, a row count sent often takes the place of
/// the one sent least: the connection remembers the row counts of the last
/// `bulk_recent_shorts` statements cut short, and one not kept that is
/// `bulk_earned_sendings` of them, and twice what the least sent of the kept
/// ones is besides, is kept in its place. A window and not a running count,
/// so that an old burst holds nothing once that many statements have passed;
/// and the margin is what keeps row counts that merely take turns -- 21 of
/// them at a bound of 16, or 200 -- from ever meeting it.
///
/// \param composing whether a statement not kept is sent as chunks, which is
///        what decides what happens at the bound.
/// \param most the bound on the ones kept.
/// \returns false where it is not to be kept: it is then sent as chunks, or
///          where it cannot be, prepared and closed on its own as every short
///          statement once was.
[[nodiscard]] bool keep_short(driver::Connection& connection, const std::string& text,
                              std::size_t parameters, bool composing, std::size_t most) {
    const auto capacity = detail::statement_cache_capacity(connection);
    auto&      facts    = detail::session_facts(connection);
    auto&      kept     = facts.short_statements;
    const auto is_text  = [&](const detail::KeptShort& one) { return one.text == text; };

    // The bound lowered since -- `set_statement_cache()` on a live connection
    // -- takes the least recently sent beyond it now, whatever this one is.
    while (kept.size() > most) {
        detail::drop_cached_statement(connection, kept.front().text);
        kept.erase(kept.begin());
    }
    if (most == 0 || parameters > detail::bulk_default_parameters) {
        return false;
    }
    // What has sat idle too long goes first, as it would when the statement
    // is asked for: a place about to come free is a free place.
    connection.evict_idle_statements();

    try {
        const auto shape = std::hash<std::string_view>{}(text);
        auto&      recent = facts.short_recent;
        if (composing) {
            if (recent.size() < detail::bulk_recent_shorts) {
                recent.push_back(shape);
            } else {
                recent[facts.short_recent_next] = shape;
                facts.short_recent_next = (facts.short_recent_next + 1) % recent.size();
            }
        }

        if (const auto found = std::find_if(kept.begin(), kept.end(), is_text);
            found != kept.end()) {
            if (detail::statement_is_cached(connection, text)) {
                // The most recently sent last, so a shape in use is never the
                // one closed for the shapes that come and go around it.
                std::rotate(found, found + 1, kept.end());
                return true;
            }
            // The cache let go of it since -- evicted, idle, or closed for
            // failing -- so it is a new one again, to find room for.
            kept.erase(found);
        }

        if (composing && kept.size() >= most) {
            // The bound reached, and chunks to send it as. First the places
            // the cache has let go of are given up.
            std::erase_if(kept, [&](const detail::KeptShort& one) {
                return !detail::statement_is_cached(connection, one.text);
            });
        }
        if (composing && kept.size() >= most) {
            // The ones kept stay, unless this one is sent so much more than
            // the least sent of them that the place is better its own.
            const auto sent = [&](std::size_t one) {
                return static_cast<std::size_t>(std::count(recent.begin(), recent.end(), one));
            };
            const auto mine = sent(shape);
            if (mine < detail::bulk_earned_sendings) {
                return false;
            }
            auto        least = kept.begin();
            std::size_t fewest = sent(least->shape);
            for (auto one = kept.begin() + 1; one != kept.end(); ++one) {
                if (const auto count = sent(one->shape); count < fewest) {
                    least  = one;
                    fewest = count;
                }
            }
            if (mine < 2 * fewest + detail::bulk_earned_sendings) {
                return false;
            }
            detail::drop_cached_statement(connection, least->text);
            kept.erase(least);
        }

        if (connection.cached_statements() >= capacity) {
            // A full cache: the place would be another statement's.
            auto&      seen  = facts.short_statements_seen;
            const auto again = std::find(seen.begin(), seen.end(), shape);
            if (again == seen.end()) {
                const auto remembered = std::max(detail::bulk_remembered_shorts, 2 * most);
                while (seen.size() >= remembered) {
                    seen.erase(seen.begin());
                }
                seen.push_back(shape);
                return false;
            }
            seen.erase(again);
        }
        while (kept.size() >= most) {
            detail::drop_cached_statement(connection, kept.front().text);
            kept.erase(kept.begin());
        }
        kept.push_back({text, shape});
    } catch (...) {
        // Not counted, so not kept: prepared and closed, which is all it costs.
        return false;
    }
    return true;
}

/// Take back the place `keep_short()` gave a statement that was then not
/// prepared.
void forget_short(driver::Connection& connection, const std::string& text) noexcept {
    auto& kept = detail::session_facts(connection).short_statements;
    if (const auto found = std::find_if(
            kept.begin(), kept.end(),
            [&](const detail::KeptShort& one) { return one.text == text; });
        found != kept.end()) {
        kept.erase(found);
    }
}

/// What a connection composes by: whether it does at all, and how many of
/// the statements cut short it keeps under their own row count.
struct Composing {
    /// The MySQL family, in a statement cache with room for one shape's
    /// chunks past the ones kept.
    bool on = false;

    /// The bound on the ones kept.
    std::size_t most = 0;

    /// How many shapes are composed at once.
    std::size_t shapes = 0;
};

/// Whether `shape` is one of the shapes this connection composes, or may
/// become one: there are fewer than the cache has room for, or the one that
/// has gone longest without being composed has gone long enough. Nothing is
/// taken yet; `compose_shape()` does that, once a statement is composed.
[[nodiscard]] bool may_compose(detail::SessionFacts& facts, std::size_t shape,
                               std::size_t shapes) noexcept {
    auto& composed = facts.composed_shapes;
    // The cache made smaller since: the ones longest unused go.
    while (composed.size() > shapes) {
        composed.erase(std::min_element(
            composed.begin(), composed.end(),
            [](const detail::ComposedShape& a, const detail::ComposedShape& b) {
                return a.last < b.last;
            }));
    }
    for (const auto& one : composed) {
        if (one.shape == shape) {
            return true;
        }
    }
    if (composed.size() < shapes) {
        return true;
    }
    for (const auto& one : composed) {
        if (facts.partial_writes - one.last >= detail::bulk_composed_shape_idle) {
            return true;
        }
    }
    return false;
}

/// Note that `shape` was composed now, taking a place among the composed
/// shapes if it has none: a free one, or the one longest unused.
void compose_shape(detail::SessionFacts& facts, std::size_t shape, std::size_t shapes) {
    auto& composed = facts.composed_shapes;
    for (auto& one : composed) {
        if (one.shape == shape) {
            one.last = facts.partial_writes;
            return;
        }
    }
    if (composed.size() < shapes) {
        composed.push_back({shape, facts.partial_writes});
        return;
    }
    auto oldest = std::min_element(
        composed.begin(), composed.end(),
        [](const detail::ComposedShape& a, const detail::ComposedShape& b) {
            return a.last < b.last;
        });
    if (oldest != composed.end()) {
        *oldest = {shape, facts.partial_writes};
    }
}

/// What becomes of a statement short of a full one.
struct ShortPlan {
    /// Its own SQL, by its row count.
    std::string text;

    /// Kept in the statement cache under that SQL, as `keep_short()` said.
    bool kept = false;

    /// Not kept: the row counts of the statements it is sent as, largest
    /// first, each an ordinary entry of the statement cache. Empty where it
    /// is not composed, and is prepared and closed under its own SQL.
    std::vector<std::size_t> parts;
};

/// Decide it, once for each short statement of a call.
///
/// A row count that is kept, or that the rule keeps now, is one statement of
/// its own. One the rule would have prepared and closed -- the bound on kept
/// ones reached or set to zero, a first sending in a full cache, more than
/// 4,096 parameters -- is composed of the fixed sizes of
/// `detail::compose_bulk_statement()`, so that a caller whose row count
/// varies prepares those few statements and no other. That is for as many
/// shapes as the cache has room for the chunk statements of: a shape past
/// those is left the rule of a connection that composes nothing.
[[nodiscard]] ShortPlan plan_short(driver::Connection& connection, const detail::BulkSql& sql,
                                   std::size_t count, std::size_t columns,
                                   const Composing& composing) {
    auto& facts = detail::session_facts(connection);
    ++facts.partial_writes;

    // The shape: the statement's text without its rows.
    const std::size_t shape =
        std::hash<std::string_view>{}(sql.head) * static_cast<std::size_t>(1099511628211ull) ^
        std::hash<std::string_view>{}(sql.tail);
    const bool may = composing.on && may_compose(facts, shape, composing.shapes);

    ShortPlan plan;
    plan.text = sql.text(count);
    plan.kept = keep_short(connection, plan.text, count * columns, may, composing.most);
    if (!plan.kept && may) {
        plan.parts = detail::compose_bulk_statement(count, columns);
        if (!plan.parts.empty()) {
            compose_shape(facts, shape, composing.shapes);
        }
    }
    return plan;
}

/// Send every statement, in order, and add up what the engine counted.
///
/// \param only the plan of the call's one statement, where it has one and it
///        is short: made by the caller, who needed it to know whether the
///        call is one statement or several.
[[nodiscard]] std::int64_t run_statements(driver::Connection&                    connection,
                                          const detail::BulkSql&                 sql,
                                          const std::vector<std::vector<Value>>& rows,
                                          const std::vector<std::size_t>&        chunks,
                                          std::size_t      per_statement,
                                          const Composing& composing, const ShortPlan* only) {
    std::int64_t total = 0;
    std::size_t  next  = 0;

    // The full statement, held for the chunks that run it one after another:
    // prepared once a call even with the statement cache off, where giving it
    // back after every chunk closed it every time.
    driver::CachedStatement full;

    // Bound from the rows where they are: the driver copies what it keeps of
    // a string or a blob, and a copy here as well would hold every payload of
    // the statement twice.
    const auto bind_chunk = [&](driver::Statement& stmt, std::size_t first,
                                std::size_t count) {
        int index = 0;
        for (std::size_t i = first; i < first + count; ++i) {
            for (const Value& value : rows[i]) {
                detail::bind_value(stmt, index++, value);
            }
        }
    };

    for (const std::size_t count : chunks) {
        // Every full statement has the same text, so it is prepared once and
        // kept. One cut short has a text of its own, by its row count, and is
        // kept as well -- a call repeated in the same shape is one Execute --
        // among a bounded few of its kind; past those it is sent as chunks,
        // whose texts every row count shares.
        if (count == per_statement) {
            if (!full) {
                full = connection.prepare_cached(sql.text(count));
            } else {
                full->reset();
            }
            bind_chunk(*full, next, count);
            while (full->step()) {
            }
            total += connection.affected_rows();
        } else {
            // Given back first, so the room a short statement is found has
            // the full one already in it.
            full = driver::CachedStatement{};
            const ShortPlan made = only != nullptr
                                       ? ShortPlan{}
                                       : plan_short(connection, sql, count, rows[next].size(),
                                                    composing);
            const ShortPlan& plan = only != nullptr ? *only : made;
            if (plan.kept) {
                driver::CachedStatement stmt;
                try {
                    stmt = connection.prepare_cached(plan.text);
                } catch (...) {
                    forget_short(connection, plan.text);
                    throw;
                }
                bind_chunk(*stmt, next, count);
                while (stmt->step()) {
                }
                total += connection.affected_rows();
            } else if (plan.parts.empty()) {
                auto stmt = connection.prepare(plan.text);
                bind_chunk(*stmt, next, count);
                while (stmt->step()) {
                }
                total += connection.affected_rows();
            } else {
                // Composed: each size has one text whatever the call, kept
                // as a full statement is. One that follows itself is held,
                // since the cache does not have a statement while it is lent.
                driver::CachedStatement part;
                std::size_t             part_rows = 0;
                std::size_t             first     = next;
                for (const std::size_t size : plan.parts) {
                    if (size != part_rows) {
                        part      = driver::CachedStatement{};
                        part      = connection.prepare_cached(sql.text(size));
                        part_rows = size;
                    } else {
                        part->reset();
                    }
                    bind_chunk(*part, first, size);
                    while (part->step()) {
                    }
                    total += connection.affected_rows();
                    first += size;
                }
            }
        }
        next += count;
    }
    return total;
}

/// Check the key, cut the rows into statements and send them, once the
/// target schema has been found.
[[nodiscard]] std::int64_t send(driver::Connection& connection, const Write& write,
                                const std::vector<std::vector<Value>>& rows,
                                const BulkOptions& options, bool joining) {
    const Dialect dialect = connection.dialect();
    if (write.upsert && is_mysql_family(dialect)) {
        require_unique_key(connection, write);
    }

    const ServerVersion version = dialect == Dialect::mysql
                                      ? parse_server_version(connection.server_version())
                                      : ServerVersion{};
    const auto sql = detail::bulk_sql(dialect, version, write.table, write.columns,
                                      write.upsert ? &write.plan : nullptr, write.target.name);

    detail::BulkChunkLimits limits;
    limits.columns        = write.columns.size();
    limits.max_rows       = options.max_rows_per_statement;
    limits.max_parameters = connection.max_parameters();
    limits.fixed_bytes    = sql.head.size() + sql.tail.size();
    limits.row_text_bytes = sql.row.size() + 2;
    limits.table          = write.shown;
    if (is_mysql_family(dialect)) {
        limits.packet_budget = max_allowed_packet(connection) / 10 * 9;
        // Cut smaller only where the statements cut are kept: with the
        // statement cache off every one is prepared and closed, and one
        // statement for the call is the fewest of those.
        if (detail::statement_cache_capacity(connection) != 0) {
            limits.default_parameters = detail::bulk_default_parameters;
        }
    }

    const auto per_statement = detail::bulk_rows_per_statement(limits);
    const auto chunks        = detail::plan_bulk_chunks(rows, limits);

    // A short statement the cache will not keep under its own row count is
    // sent as chunks of a few fixed sizes, on the MySQL family and in a cache
    // with room for them: a caller whose count varies then prepares those and
    // nothing else. SQLite prepares in the process, and a small cache would
    // be handed over to them, so both are left as they were.
    // And for as many shapes as the cache has room for the chunks of, beside
    // the row counts it keeps: see `bulk_composed_shapes()`.
    const auto capacity = detail::statement_cache_capacity(connection);
    Composing  composing;
    composing.most = detail::partial_statement_capacity(connection);
    if (is_mysql_family(dialect)) {
        composing.shapes = detail::bulk_composed_shapes(capacity, composing.most);
    }
    composing.on = composing.shapes != 0;

    // A call of one statement, and that one short: planned here, since
    // composed of several it is a call of several.
    ShortPlan        plan;
    const ShortPlan* only = nullptr;
    if (chunks.size() == 1 && chunks.front() != per_statement) {
        plan = plan_short(connection, sql, chunks.front(), write.columns.size(), composing);
        only = &plan;
    }

    // One statement is atomic on its own, on every engine, where the table
    // keeps transactions.
    if (chunks.size() == 1 && (only == nullptr || plan.kept || plan.parts.size() <= 1)) {
        return run_statements(connection, sql, rows, chunks, per_statement, composing, only);
    }

    // A transaction the server has open and the connection's count does not
    // know -- one begun as raw SQL, or the standing one of a session at
    // `autocommit = 0` with work pending -- is joined like the caller's own.
    // A BEGIN there would commit that work on the MySQL family, and with it
    // every row of this call, past any ROLLBACK the caller sends; SQLite
    // would refuse it. Read from the status the server last sent: no round
    // trip, except after an error.
    if (!joining) {
        joining = detail::server_has_transaction(connection);
    }

    std::int64_t total = 0;
    if (!joining) {
        connection.begin();
        try {
            total = run_statements(connection, sql, rows, chunks, per_statement, composing,
                                   only);
        } catch (...) {
            try {
                connection.rollback();
            } catch (...) {
                // The failure that brought us here is the one worth reporting.
            }
            throw;
        }
        connection.commit();
        return total;
    }

    // Inside the caller's transaction, under a savepoint of its own: a failed
    // statement is undone by every engine, the statements before it are not.
    // On a table that keeps no transaction -- MyISAM, MEMORY -- neither is.
    // Nothing is committed here: the transaction is the caller's to end.
    const auto savepoint = bulk_savepoint();
    connection.savepoint(savepoint);
    try {
        total = run_statements(connection, sql, rows, chunks, per_statement, composing, only);
        connection.release_savepoint(savepoint);
    } catch (...) {
        try {
            // Refused before it is sent if the failure took the whole
            // transaction with it, which leaves nothing to roll back to.
            connection.rollback_to(savepoint);
            connection.release_savepoint(savepoint);
        } catch (...) {
            // The failure that brought us here is the one worth reporting.
        }
        throw;
    }
    return total;
}

[[nodiscard]] std::int64_t run(driver::Connection& connection, const Write& write,
                               const std::vector<std::vector<Value>>& rows,
                               const BulkOptions&                     options) {
    if (write.columns.empty()) {
        // An entity whose only column is its generated key: there is nothing to
        // put in a row, and the engines spell a row of defaults differently.
        throw query_build_error(detail::format(
            "schemata: '{}' has no column to write but its generated key, so a multi-row "
            "insert has nothing to put in a row. Save such rows one at a time.",
            write.shown));
    }

    // Everything that can be refused without the server is refused first, so a
    // bad row late in the list leaves nothing written ahead of it.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].size() != write.columns.size()) {
            throw query_build_error(detail::format(
                "schemata: row {} of the write to '{}' holds {} value(s), and {} column(s) "
                "are named",
                i, write.shown, rows[i].size(), write.columns.size()));
        }
        require_storable_row(write, rows[i]);
    }
    if (rows.empty()) {
        return 0;
    }

    const bool joining = connection.in_transaction();
    if (joining) {
        // Before anything is sent: joining a transaction the server has ended
        // would run each statement on its own, committed at once.
        connection.require_live_transaction("a multi-row write");
    }
    require_target(connection, write);

    // Remembered, the schema may have been dropped since; found gone, it is
    // refused as it would have been up front.
    try {
        return send(connection, write, rows, options, joining);
    } catch (const database_error& e) {
        refuse_lost_target(connection, write, e.native_code());
        throw;
    }
}

[[nodiscard]] std::int64_t bulk_rows(driver::Connection& connection, const Model* model,
                                     std::string_view table,
                                     const std::vector<std::string>&        columns,
                                     const std::vector<std::vector<Value>>& rows,
                                     const BulkOptions& options, bool upsert) {
    Write write;
    write.table   = std::string(table);
    write.columns = columns;
    write.upsert  = upsert;

    // A name the caller hands the library to quote, so a name quoting cannot
    // take is the caller's mistake, not the model's defect.
    detail::require_quotable(table, "a multi-row write's table name");
    // Sends nothing. Settled first, so every refusal below names the table as
    // schema.table.
    settle_target(write, connection.dialect(), options);
    if (columns.empty()) {
        throw query_build_error(
            detail::format("schemata: the write to '{}' names no columns", write.shown));
    }
    for (const auto& name : columns) {
        detail::require_quotable(
            name, detail::format("a multi-row write's column name for '{}'", write.shown));
    }
    require_distinct(columns, "the column list", write.shown);

    write.modelled = model != nullptr ? model->find_table(table) : nullptr;
    if (write.modelled != nullptr) {
        for (const auto& name : columns) {
            const Column* column = mapped_column(*write.modelled, name);
            if (column == nullptr) {
                throw query_build_error(detail::format(
                    "schemata: the model maps no column '{}' on '{}'", name, write.shown));
            }
            write.mapped.push_back(column);
        }
    }

    plan_upsert(write, options);
    return run(connection, write, rows, options);
}

} // namespace

namespace detail {

std::string BulkSql::text(std::size_t rows) const {
    std::string out;
    out.reserve(head.size() + tail.size() + rows * (row.size() + 2));
    out += head;
    for (std::size_t i = 0; i < rows; ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += row;
    }
    out += tail;
    return out;
}

BulkSql bulk_sql(Dialect dialect, ServerVersion version, std::string_view table,
                 const std::vector<std::string>& columns, const BulkUpsert* upsert,
                 std::string_view schema) {
    BulkSql out;
    out.head = "INSERT INTO ";
    if (!schema.empty()) {
        out.head += quote_identifier(schema, dialect);
        out.head += ".";
    }
    out.head += quote_identifier(table, dialect);
    out.head += " (";
    out.row = "(";
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (i != 0) {
            out.head += ", ";
            out.row += ", ";
        }
        out.head += quote_identifier(columns[i], dialect);
        out.row += "?";
    }
    out.head += ") VALUES ";
    out.row += ")";

    if (upsert == nullptr) {
        return out;
    }

    if (dialect == Dialect::sqlite) {
        out.tail = " ON CONFLICT (";
        for (std::size_t i = 0; i < upsert->keys.size(); ++i) {
            out.tail += i == 0 ? "" : ", ";
            out.tail += quote_identifier(upsert->keys[i], dialect);
        }
        out.tail += ") DO ";
        if (upsert->updates.empty()) {
            out.tail += "NOTHING";
            return out;
        }
        out.tail += "UPDATE SET ";
        for (std::size_t i = 0; i < upsert->updates.size(); ++i) {
            const auto column = quote_identifier(upsert->updates[i], dialect);
            out.tail += i == 0 ? "" : ", ";
            out.tail += column + " = excluded." + column;
        }
        return out;
    }

    out.tail = " ON DUPLICATE KEY UPDATE ";
    if (upsert->updates.empty()) {
        // Setting the first key column to itself changes nothing, and unlike
        // INSERT IGNORE it leaves every other error of the statement an error.
        const auto key = quote_identifier(upsert->keys.front(), dialect);
        out.tail += key + " = " + key;
        return out;
    }

    // MySQL 8.0.19 names the new row with an alias and deprecates VALUES() in
    // 8.0.20; MariaDB has no alias and takes VALUE(), its own name for it.
    const bool alias = dialect == Dialect::mysql &&
                       (!version.known() || version >= ServerVersion{8, 0, 19});
    std::string row_alias = "schemata_row";
    while (same_name(row_alias, table)) {
        row_alias += "_";
    }
    if (alias) {
        out.tail = " AS " + quote_identifier(row_alias, dialect) + out.tail;
    }
    for (std::size_t i = 0; i < upsert->updates.size(); ++i) {
        const auto column = quote_identifier(upsert->updates[i], dialect);
        out.tail += i == 0 ? "" : ", ";
        if (alias) {
            out.tail += column + " = " + quote_identifier(row_alias, dialect) + "." + column;
        } else {
            out.tail += column + (dialect == Dialect::mariadb ? " = VALUE(" : " = VALUES(") +
                        column + ")";
        }
    }
    return out;
}

std::size_t bulk_value_bytes(const Value& value) noexcept {
    // Two bytes of type and a byte of null map, more than either costs, and a
    // length prefix of the most the protocol spends on one.
    constexpr std::size_t around = 3;
    constexpr std::size_t prefix = 9;

    const auto& storage = value.storage();
    if (const auto* text = std::get_if<std::string>(&storage)) {
        return text->size() + prefix + around;
    }
    if (const auto* blob = std::get_if<Blob>(&storage)) {
        return blob->size() + prefix + around;
    }
    if (std::holds_alternative<std::monostate>(storage)) {
        return around;
    }
    // Any number, a bool included: the MySQL driver binds a bool as a
    // MYSQL_TYPE_LONGLONG, eight bytes like the rest.
    return 8 + around;
}

std::size_t bulk_rows_per_statement(const BulkChunkLimits& limits) {
    const std::size_t by_parameters =
        limits.columns == 0 ? limits.max_parameters : limits.max_parameters / limits.columns;
    if (by_parameters == 0) {
        throw query_build_error(detail::format(
            "schemata: a row of {} columns for '{}' needs more parameters than one statement "
            "may bind on this connection ({})",
            limits.columns, limits.table, limits.max_parameters));
    }
    if (limits.max_rows != 0) {
        return std::min(limits.max_rows, by_parameters);
    }
    if (limits.default_parameters == 0 || limits.columns == 0) {
        return by_parameters;
    }
    // At least a row, however wide: the parameter limit is the bound no
    // statement can pass, this one only where a call is cut by default.
    return std::clamp<std::size_t>(limits.default_parameters / limits.columns, 1,
                                   by_parameters);
}

std::vector<std::size_t> compose_bulk_statement(std::size_t rows, std::size_t columns) {
    std::vector<std::size_t> parts;
    if (columns == 0 || columns > bulk_default_parameters) {
        return parts;
    }
    // The most rows a part may carry: 4,096 parameters, as for any statement
    // of these that is kept.
    const std::size_t most = bulk_default_parameters / columns;
    std::size_t       left = rows;

    if (most >= bulk_chunk_unit) {
        std::size_t size = bulk_chunk_unit;
        while (size * 2 <= most) {
            size *= 2;
        }
        // Largest first. Only the largest can come more than once: a short
        // statement past 4,096 parameters, under a `max_rows_per_statement`
        // set above the default.
        for (; size >= bulk_chunk_unit; size /= 2) {
            while (left >= size) {
                parts.push_back(size);
                left -= size;
            }
        }
    }
    // What is left is under sixteen rows, or the rows are too wide for
    // sixteen of them to a statement.
    const std::size_t small = std::min(most, bulk_chunk_unit - 1);
    while (left != 0) {
        const std::size_t size = std::min(left, small);
        parts.push_back(size);
        left -= size;
    }
    return parts;
}

std::vector<std::size_t> plan_bulk_chunks(const std::vector<std::vector<Value>>& rows,
                                          const BulkChunkLimits&                 limits) {
    const std::size_t        per_statement = bulk_rows_per_statement(limits);
    std::vector<std::size_t> chunks;

    for (std::size_t next = 0; next < rows.size();) {
        std::size_t count = 0;
        std::size_t bytes = limits.fixed_bytes;
        while (next + count < rows.size() && count < per_statement) {
            if (limits.packet_budget != 0) {
                std::size_t row_bytes = limits.row_text_bytes;
                for (const Value& value : rows[next + count]) {
                    row_bytes += bulk_value_bytes(value);
                }
                if (bytes + row_bytes > limits.packet_budget) {
                    if (count == 0) {
                        throw query_build_error(detail::format(
                            "schemata: row {} of the write to '{}' comes to about {} bytes "
                            "with its statement, more than one statement may carry: nine "
                            "tenths of the server's max_allowed_packet is {}. Raise "
                            "max_allowed_packet, or write that row some other way. Nothing "
                            "was sent.",
                            next, limits.table, bytes + row_bytes, limits.packet_budget));
                    }
                    break;
                }
                bytes += row_bytes;
            }
            ++count;
        }
        chunks.push_back(count);
        next += count;
    }
    return chunks;
}

std::int64_t bulk_entities(driver::Connection& connection, const Model& model,
                           std::type_index entity, const std::vector<const void*>& entities,
                           const BulkOptions& options, bool upsert) {
    const Table* table = model.find(entity);
    if (table == nullptr) {
        throw query_build_error(
            "schemata: this entity is not registered in the model; call add<T>() first");
    }

    Write write;
    write.table    = table->name;
    write.modelled = table;
    write.upsert   = upsert;
    settle_target(write, connection.dialect(), options);

    // A generated key is the engine's to fill, as on a tracked insert -- unless
    // it is what an upsert keys on, when the row cannot be found without it.
    // Even then a new entity's is left to the engine, below.
    const auto keys = upsert ? upsert_keys(table, write.shown, options)
                             : std::vector<std::string>{};
    for (const Column& column : table->columns) {
        if (column.identity && !contains(keys, column.name)) {
            continue;
        }
        write.columns.push_back(column.name);
        write.mapped.push_back(&column);
    }
    plan_upsert(write, options);

    std::vector<std::vector<Value>> rows;
    rows.reserve(entities.size());
    for (const void* item : entities) {
        std::vector<Value> row;
        row.reserve(write.mapped.size());
        for (const Column* column : write.mapped) {
            if (!column->get) {
                throw query_build_error(detail::format(
                    "schemata: column '{}' has no accessor and cannot be written",
                    column->name));
            }
            Value value = column->get(item);
            // A generated key the upsert keys on, holding the zero of an
            // entity never saved: sent as NULL, which every engine fills with
            // a new key whatever its mode. Sent as 0 it would be the key 0 on
            // SQLite, and on the MySQL family under NO_AUTO_VALUE_ON_ZERO,
            // and the new rows of one call would all collide on it.
            if (column->identity && is_unsaved_key(value)) {
                value = Value{};
            }
            row.push_back(std::move(value));
        }
        rows.push_back(std::move(row));
    }
    return run(connection, write, rows, options);
}

} // namespace detail

std::int64_t insert_rows(driver::Connection& connection, std::string_view table,
                         const std::vector<std::string>&        columns,
                         const std::vector<std::vector<Value>>& rows,
                         const BulkOptions&                     options) {
    return bulk_rows(connection, nullptr, table, columns, rows, options, false);
}

std::int64_t insert_rows(driver::Connection& connection, const Model& model,
                         std::string_view table, const std::vector<std::string>& columns,
                         const std::vector<std::vector<Value>>& rows,
                         const BulkOptions&                     options) {
    return bulk_rows(connection, &model, table, columns, rows, options, false);
}

std::int64_t upsert_rows(driver::Connection& connection, std::string_view table,
                         const std::vector<std::string>&        columns,
                         const std::vector<std::vector<Value>>& rows,
                         const BulkOptions&                     options) {
    return bulk_rows(connection, nullptr, table, columns, rows, options, true);
}

std::int64_t upsert_rows(driver::Connection& connection, const Model& model,
                         std::string_view table, const std::vector<std::string>& columns,
                         const std::vector<std::vector<Value>>& rows,
                         const BulkOptions&                     options) {
    return bulk_rows(connection, &model, table, columns, rows, options, true);
}

} // namespace schemata
