#include <schemata/driver/driver.h>

#include <algorithm>
#include <atomic>
#include <exception>
#include <format>
#include <list>
#include <stdexcept>
#include <unordered_map>
#include <utility>

#include <schemata/core/error.h>

#include "core/format.h"
#include "driver/session_facts.h"

namespace schemata::detail {

SessionFacts& session_facts(driver::Connection& connection) {
    if (!connection.session_facts_) {
        connection.session_facts_.reset(new SessionFacts());
    }
    return *connection.session_facts_;
}

} // namespace schemata::detail

namespace schemata::driver {

namespace {

/// Where every transaction on every connection draws its generation from.
///
/// Process-wide rather than per connection, because the question a
/// generation answers -- "is this the transaction my work is sitting in?" --
/// is asked across connections as well as along one. Counting from zero on
/// each connection meant the first transaction on any two of them looked
/// identical, so staging left over on a reopened pool connection passed as
/// live in a different connection's transaction. A number can never be
/// confused with one issued elsewhere if it is only ever issued once.
std::atomic<std::uint64_t> next_generation{0};

/// Why a transaction is no longer there, and what that means for its work.
[[nodiscard]] std::string_view describe(Connection::TransactionLoss loss) noexcept {
    if (loss == Connection::TransactionLoss::rolled_back) {
        return "The engine rolled it back when it refused an earlier statement -- a deadlock, "
               "a lock-wait timeout under innodb_rollback_on_timeout, or a trigger's "
               "RAISE(ROLLBACK) -- so nothing in it survived. Roll it back and retry the work "
               "from the start.";
    }
    return "An earlier statement ended it: DDL on MySQL and MariaDB commits implicitly, and a "
           "stored procedure can commit or roll back where nothing here can see it. What it "
           "held may already be committed, so check the data before retrying anything.";
}

/// Appended to a COMMIT that failed with the connection under it.
constexpr std::string_view lost_commit_note =
    " The outcome of this commit is unknown. MySQL and MariaDB run the COMMIT on the server, "
    "so the transaction may have been committed and the reply lost with the connection, or "
    "rolled back as the session ended -- and nothing here can tell which, since reconnecting "
    "asks a different session. Any work staged in this transaction has been left as it stands "
    "rather than withdrawn: check the data, then say which way it went with "
    "ChangeTracker::commit_within() or rollback_within().";

} // namespace

// Out-of-line so each vtable is emitted once here rather than in every
// translation unit that sees the class definition.
/// Kept statements, most recently used first.
struct Connection::StatementCache {
    struct Entry {
        std::string                           sql;
        std::unique_ptr<Statement>            statement;
        std::chrono::steady_clock::time_point used;
    };

    StatementCacheOptions                                          options;
    std::list<Entry>                                               entries;
    std::unordered_map<std::string_view, std::list<Entry>::iterator> by_sql;

    /// Moved on by every `clear()`, so a statement lent before it -- prepared
    /// under a session since reset, or a schema since left -- is closed when
    /// it comes back rather than kept.
    std::uint64_t generation = 0;

    void trim() noexcept {
        while (entries.size() > options.max_statements) {
            by_sql.erase(entries.back().sql);
            entries.pop_back();
        }
    }

    void evict_idle() noexcept {
        const auto now = std::chrono::steady_clock::now();
        while (!entries.empty() && now - entries.back().used >= options.max_idle) {
            by_sql.erase(entries.back().sql);
            entries.pop_back();
        }
    }

    void clear() noexcept {
        by_sql.clear();
        entries.clear();
        ++generation;
    }
};

void Connection::StatementCacheDeleter::operator()(StatementCache* cache) const noexcept {
    delete cache;
}

} // namespace schemata::driver

namespace schemata::detail {

std::size_t statement_cache_capacity(const driver::Connection& connection) noexcept {
    return connection.statement_cache_ ? connection.statement_cache_->options.max_statements
                                       : 0;
}

std::size_t partial_statement_capacity(const driver::Connection& connection) noexcept {
    if (!connection.statement_cache_) {
        return 0;
    }
    const auto& options = connection.statement_cache_->options;
    return std::min(options.max_statements / 2, options.max_partial_bulk_statements);
}

bool server_has_transaction(const driver::Connection& connection) {
    const auto open = connection.server_in_transaction();
    return open.has_value() && *open;
}

bool statement_is_cached(const driver::Connection& connection, std::string_view sql) noexcept {
    return connection.statement_cache_ && connection.statement_cache_->by_sql.contains(sql);
}

void drop_cached_statement(driver::Connection& connection, std::string_view sql) noexcept {
    if (!connection.statement_cache_) {
        return;
    }
    auto& cache = *connection.statement_cache_;
    if (const auto found = cache.by_sql.find(sql); found != cache.by_sql.end()) {
        const auto entry = found->second;
        cache.by_sql.erase(found);
        cache.entries.erase(entry);
    }
}

} // namespace schemata::detail

namespace schemata::driver {

void Connection::SessionFactsDeleter::operator()(detail::SessionFacts* facts) const noexcept {
    delete facts;
}

Connection::~Connection() {
    // A driver empties it before closing its handle; this is for one that
    // holds nothing a statement needs to close.
    if (statement_cache_) {
        statement_cache_->clear();
    }
}
Statement::~Statement() = default;

namespace {

/// The slot the default views keep column `index` in: the index checked
/// against the columns -- after the driver's own read, so a driver that
/// refuses a bad index raises what it raises -- and the slots sized to every
/// column at once, so no view already lent out is moved by one taken later.
template <typename Slot>
[[nodiscard]] Slot& view_slot(std::vector<Slot>& slots, int index, int columns) {
    if (index < 0 || index >= columns) {
        throw std::out_of_range(detail::format(
            "schemata: column {} of a statement with {} column(s)", index, columns));
    }
    if (slots.size() != static_cast<std::size_t>(columns)) {
        slots.assign(static_cast<std::size_t>(columns), Slot{});
    }
    return slots[static_cast<std::size_t>(index)];
}

} // namespace

std::string_view Statement::get_text_view(int index) const {
    auto  text = get_string(index);
    auto& slot = view_slot(text_views_, index, column_count());
    // Kept where it reads the same, which within one row it always does: a
    // view taken earlier of this column goes on pointing at it. The default
    // cannot see a row change, so a new row's value replaces it.
    if (slot != text) {
        slot = std::move(text);
    }
    return slot;
}

std::span<const std::byte> Statement::get_blob_view(int index) const {
    auto  bytes = get_blob(index);
    auto& slot  = view_slot(blob_views_, index, column_count());
    if (slot != bytes) {
        slot = std::move(bytes);
    }
    return slot;
}

CellKind Statement::cell_kind(int index) const {
    return is_null(index) ? CellKind::null : CellKind::text;
}

// ---------------------------------------------------------------------------
// Statement cache
// ---------------------------------------------------------------------------

CachedStatement::~CachedStatement() {
    give_back();
}

CachedStatement::CachedStatement(Connection* owner, std::unique_ptr<Statement> statement,
                                 std::string sql, std::uint64_t generation) noexcept
    : owner_(owner),
      statement_(std::move(statement)),
      sql_(std::move(sql)),
      generation_(generation),
      unwinding_(std::uncaught_exceptions()) {}

CachedStatement::CachedStatement(CachedStatement&& other) noexcept
    : owner_(std::exchange(other.owner_, nullptr)),
      statement_(std::move(other.statement_)),
      sql_(std::move(other.sql_)),
      generation_(other.generation_),
      unwinding_(other.unwinding_) {}

CachedStatement& CachedStatement::operator=(CachedStatement&& other) noexcept {
    if (this != &other) {
        give_back();
        owner_      = std::exchange(other.owner_, nullptr);
        statement_  = std::move(other.statement_);
        sql_        = std::move(other.sql_);
        generation_ = other.generation_;
        unwinding_  = other.unwinding_;
    }
    return *this;
}

void CachedStatement::give_back() noexcept {
    if (statement_ == nullptr) {
        return;
    }
    Connection* owner = std::exchange(owner_, nullptr);
    // Closed rather than kept: a statement whose last run threw, which may be
    // left in a state no later caller should inherit, and one given back
    // while an exception unwinds past it, whose caller stopped somewhere
    // nobody can say.
    if (owner == nullptr || statement_->failed() || std::uncaught_exceptions() > unwinding_) {
        statement_.reset();
        return;
    }
    // Reset here rather than by the next borrower: what it clears -- an
    // unread result, bound parameters -- is this borrower's. A statement that
    // cannot be reset is in no state to lend, and is closed instead.
    try {
        statement_->reset();
    } catch (...) {
        statement_.reset();
        return;
    }
    owner->keep_statement(std::move(sql_), std::move(statement_), generation_);
}

CachedStatement Connection::prepare_cached(std::string_view sql) {
    if (!statement_cache_ || statement_cache_->options.max_statements == 0) {
        return CachedStatement(nullptr, prepare(sql), {}, 0);
    }
    auto& cache = *statement_cache_;
    cache.evict_idle();
    if (const auto found = cache.by_sql.find(sql); found != cache.by_sql.end()) {
        auto entry = found->second;
        cache.by_sql.erase(found);
        auto statement = std::move(entry->statement);
        auto text      = std::move(entry->sql);
        cache.entries.erase(entry);
        return CachedStatement(this, std::move(statement), std::move(text), cache.generation);
    }
    return CachedStatement(this, prepare(sql), std::string(sql), cache.generation);
}

void Connection::keep_statement(std::string sql, std::unique_ptr<Statement> statement,
                                std::uint64_t generation) noexcept {
    if (!statement_cache_ || statement_cache_->options.max_statements == 0) {
        return;  // turned off while lent out: closed as it goes
    }
    auto& cache = *statement_cache_;
    if (generation != cache.generation) {
        return;  // lent before the cache was emptied: closed with the rest
    }
    // Out of memory keeping it, at either step, closes the statement, which
    // is all a cache miss costs. The entry goes if its key cannot follow, so
    // nothing is left in the list that the map cannot find.
    try {
        if (cache.by_sql.contains(sql)) {
            return;  // a second copy lent out alongside it came back first
        }
        cache.entries.push_front(
            {std::move(sql), std::move(statement), std::chrono::steady_clock::now()});
    } catch (...) {
        return;
    }
    try {
        cache.by_sql.emplace(cache.entries.front().sql, cache.entries.begin());
    } catch (...) {
        cache.entries.pop_front();
        return;
    }
    cache.trim();
}

void Connection::set_statement_cache(const StatementCacheOptions& options) {
    if (!statement_cache_) {
        if (options.max_statements == 0) {
            return;
        }
        statement_cache_.reset(new StatementCache());
    }
    statement_cache_->options = options;
    statement_cache_->trim();
}

std::size_t Connection::cached_statements() const noexcept {
    return statement_cache_ ? statement_cache_->entries.size() : 0;
}

void Connection::evict_idle_statements() noexcept {
    if (statement_cache_) {
        statement_cache_->evict_idle();
    }
}

void Connection::clear_statement_cache() noexcept {
    if (statement_cache_) {
        statement_cache_->clear();
    }
    // Stale by the same rules: a USE moves the session's default schema, DDL
    // may add or drop a unique key or a schema.
    if (session_facts_) {
        session_facts_->clear();
    }
}

void Connection::begin() {
    if (in_transaction_) {
        throw query_build_error(
            "schemata: a transaction is already open on this connection, and neither "
            "engine nests them -- SQLite refuses a second BEGIN, and MySQL's START "
            "TRANSACTION silently commits whatever was in flight. Finish the outer "
            "transaction first, or use Context::savepoint() for partial rollback -- "
            "which also keeps the change tracker in step, where the connection's own "
            "savepoint() cannot.");
    }

    // Counted only once the statement has actually run: a BEGIN the server
    // refused leaves no transaction, and recording one would make every
    // later commit refuse.
    do_begin();
    in_transaction_         = true;
    loss_                   = TransactionLoss::none;
    transaction_generation_ = next_generation.fetch_add(1, std::memory_order_relaxed) + 1;
}

void Connection::commit() {
    if (!in_transaction_) {
        throw query_build_error(
            "schemata: there is no transaction open on this connection to commit. On the "
            "MySQL family the server would accept this COMMIT and do nothing, which is "
            "how work gets reported as saved after a deadlock, an implicit commit from "
            "DDL, or a rollback issued elsewhere has already discarded it.");
    }

    // The case the count cannot cover on its own: something already ended the
    // transaction, and the COMMIT below would succeed having committed nothing.
    // How it ended decides what the message may claim. A rollback by the
    // engine really did take the work with it; a statement that ended it may
    // just as well have committed it, and saying "it did not survive" there
    // is what sends a caller off to write it a second time.
    const auto live = server_in_transaction();
    if (loss_ != TransactionLoss::none || (live.has_value() && !*live)) {
        in_transaction_ = false;
        if (loss_ == TransactionLoss::none) {
            loss_ = TransactionLoss::outcome_unknown;
        }
        if (loss_ == TransactionLoss::rolled_back) {
            throw query_build_error(
                "schemata: the transaction this commit belongs to was rolled back by the "
                "engine when it refused an earlier statement -- a deadlock, a lock-wait "
                "timeout under innodb_rollback_on_timeout, or a trigger's RAISE(ROLLBACK) -- "
                "so the work inside it did not survive and committing now would report "
                "success for nothing. Treat it as rolled back and retry it.");
        }
        throw query_build_error(
            "schemata: the transaction this commit belongs to was already ended by a "
            "statement inside it -- DDL on MySQL and MariaDB commits implicitly, and a stored "
            "procedure can commit or roll back out of sight. Whether the work "
            "before that statement was committed or discarded cannot be told from here, so "
            "this neither reports it as saved nor puts it back as pending. Check the data, "
            "then say which way it went with ChangeTracker::commit_within() or "
            "rollback_within().");
    }

    // A refused COMMIT has not always ended the transaction. SQLite's busy
    // COMMIT in rollback-journal mode leaves it active, holding its write lock
    // -- and with the count already clear nothing would ever close it, so
    // neither this connection nor anybody else on the file could write again
    // until it closed. Where the server says it is still open, it is rolled
    // back here, which is what makes "a failed commit means nothing happened"
    // true wherever it is true at all.
    const auto roll_back_if_still_open = [this](std::optional<bool> after) {
        if (!after.has_value() || !*after) {
            return false;
        }
        try {
            do_rollback();
        } catch (...) {
            // The refused COMMIT is the failure worth reporting.
        }
        return true;
    };

    // Cleared before the statement, so the statement hooks see a connection
    // that is ending its own transaction rather than one that lost it.
    in_transaction_ = false;
    try {
        do_commit();
    } catch (const connection_error& e) {
        if (roll_back_if_still_open(server_in_transaction()) || dialect() == Dialect::sqlite) {
            throw;
        }
        // The MySQL family runs the COMMIT on the server, so a connection that
        // dies under one takes the answer with it rather than the commit: the
        // transaction may have been committed and the reply lost, or rolled
        // back as the session ended. Recorded as unknown rather than guessed,
        // and said out loud in the error, because the guess that a failed
        // commit changed nothing is the one that quietly loses a write.
        loss_ = TransactionLoss::outcome_unknown;
        throw connection_error(detail::format("{}{}", e.what(), lost_commit_note), e.dialect(),
                               e.native_code(), e.sqlstate());
    } catch (...) {
        const auto after = server_in_transaction();
        if (!roll_back_if_still_open(after) && !after.has_value() &&
            dialect() != Dialect::sqlite) {
            // The status could not be read afterwards, so whether the COMMIT
            // reached the server is exactly as unknown as above.
            loss_ = TransactionLoss::outcome_unknown;
        }
        throw;
    }
}

void Connection::rollback() {
    if (!in_transaction_) {
        return;
    }
    in_transaction_ = false;

    // Decided by the server wherever it can say, not by what the connection
    // last recorded. A ROLLBACK is sent whenever the transaction is still
    // open there, because nothing else will ever close it: a lock-wait
    // timeout that was taken for a rollback left exactly such an orphan, and
    // the next START TRANSACTION committed it implicitly.
    //
    // Nothing is sent once the server has let go of it. A stray ROLLBACK on
    // the MySQL family would be accepted silently -- harmless in itself, but
    // it would also roll back a transaction some later code had legitimately
    // opened.
    if (const auto live = server_in_transaction(); live.has_value() && !*live) {
        if (loss_ == TransactionLoss::none) {
            loss_ = TransactionLoss::outcome_unknown;
        }
        return;
    }
    do_rollback();
}

void Connection::reset_transaction() {
    const auto live    = server_in_transaction();
    const bool counted = std::exchange(in_transaction_, false);

    // Whatever the server says, where it can say; otherwise the count. A
    // BEGIN sent as raw SQL, or a SQLite SAVEPOINT outside a transaction, is
    // invisible to the count and plain to the server, and a connection
    // changing hands has to shed those too.
    if (live.has_value() ? *live : counted) {
        do_rollback();
    }
}

void Connection::reset_session() {
    // The rollback goes first. Rolling back is what the previous borrower's
    // transaction needs, and it has to happen while that borrower's settings
    // are still in force: a session left in autocommit = 0 has an open
    // transaction whether or not anybody said BEGIN.
    reset_transaction();
    // Before the reset: on the MySQL family it drops every prepared statement
    // on the server, and one kept here would fail on its next run.
    if (statement_cache_) {
        statement_cache_->clear();
    }
    // A temporary table goes with the session, and the unique keys read of
    // one with it. The schemas a write found are the server's, and stay.
    if (session_facts_) {
        session_facts_->forget_session();
    }
    do_reset_session();
}

void Connection::require_live_transaction(std::string_view what) const {
    if (!in_transaction_) {
        return;
    }
    const auto live = server_in_transaction();
    if (loss_ == TransactionLoss::none && (!live.has_value() || *live)) {
        return;
    }
    const auto loss =
        loss_ == TransactionLoss::none ? TransactionLoss::outcome_unknown : loss_;
    throw query_build_error(detail::format(
        "schemata: {} cannot join the transaction open on this connection, because the "
        "server has already ended it. Joining would run every statement on its own, "
        "committed at once, while the code around it still believed it could roll them "
        "back. {}",
        what, describe(loss)));
}

void Connection::before_statement() {
    if (!in_transaction_) {
        return;
    }
    if (loss_ == TransactionLoss::none) {
        const auto live = server_in_transaction();
        if (!live.has_value() || *live) {
            return;
        }
        // Ended without any statement here noticing: a driver that cannot
        // watch its own statements. Nothing says which way it went.
        loss_ = TransactionLoss::outcome_unknown;
    }
    throw query_build_error(detail::format(
        "schemata: the transaction open on this connection has already ended on the server, "
        "so this statement was not sent. Run now, it would execute outside that transaction "
        "and commit on its own. {}",
        describe(loss_)));
}

void Connection::after_statement(std::string_view sql) {
    // A statement prepared on the MySQL family keeps the default schema it
    // was prepared under, so one kept across a USE would go on reading the
    // schema the session has left. It keeps its columns' names as well, so
    // one kept across DDL would go on naming a renamed column as it was --
    // and `from_sql()`, which maps by name, would read two that swapped names
    // into each other's fields. SQLite prepares again on its own; the rule is
    // one for every engine all the same. DDL is counted besides, so that a
    // pool can have its other connections empty theirs; a USE changes only
    // this session, and leaves theirs as good as they were.
    if (changes_schema(sql)) {
        clear_statement_cache();
        ++schema_changes_seen_;
    } else if (switches_schema(sql)) {
        clear_statement_cache();
    }
    if (!in_transaction_ || loss_ != TransactionLoss::none) {
        return;
    }
    const auto live = server_in_transaction();
    if (!live.has_value() || *live) {
        return;
    }
    loss_ = TransactionLoss::outcome_unknown;
    throw query_error(
        detail::format(
            "schemata: '{}' ended the transaction open on this connection. On MySQL and "
            "MariaDB DDL commits implicitly -- CREATE, ALTER, DROP, TRUNCATE and RENAME among "
            "others -- and a stored procedure can commit or roll back inside itself. Either way "
            "the work before this statement is no longer the transaction's to roll back, and "
            "nothing more will be sent inside it. Finish the transaction, check what was "
            "committed, and resolve any staged work with ChangeTracker::commit_within() or "
            "rollback_within().",
            sql),
        dialect(), 0);
}

std::string_view Connection::after_failed_statement(TransactionEnding ending) noexcept {
    if (!in_transaction_ || loss_ != TransactionLoss::none) {
        return {};
    }
    try {
        const auto live = server_in_transaction();
        if (!live.has_value() || *live) {
            return {};
        }
    } catch (...) {
        return {};
    }
    if (ending == TransactionEnding::rolled_back) {
        loss_ = TransactionLoss::rolled_back;
        return " The engine rolled back the whole transaction along with this statement, so "
               "nothing in it survived and nothing more will be sent inside it: roll it back "
               "and retry the work from the start.";
    }
    loss_ = TransactionLoss::outcome_unknown;
    if (ending == TransactionEnding::implicit_commit) {
        return " The transaction open on this connection ended along with it: on MySQL and "
               "MariaDB a DDL statement commits implicitly before it runs, so the work before "
               "it is committed whether the statement itself succeeded or not, and nothing "
               "more will be sent inside it.";
    }
    return " The transaction open on this connection ended along with it, and what ended it "
           "is not visible from here -- a stored procedure or a script can commit or roll back "
           "statements of its own. What the transaction held may or may not have been "
           "committed, so check the data; nothing more will be sent inside it.";
}

} // namespace schemata::driver
