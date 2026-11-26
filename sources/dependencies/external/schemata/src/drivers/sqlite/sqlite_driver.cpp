#include <schemata/sqlite.h>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <format>
#include <limits>
#include <stdexcept>
#include <thread>
#include <utility>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>

#include <sqlite3.h>

#include "core/format.h"

namespace schemata {
namespace {

// ---------------------------------------------------------------------------
// Error mapping
// ---------------------------------------------------------------------------

/// True when nothing but whitespace and statement separators remain.
///
/// Used to tell "one statement, trailing semicolon" apart from "a script",
/// so the second can be refused rather than half-run.
[[nodiscard]] bool is_only_trailing_whitespace(std::string_view text) noexcept {
    for (const char c : text) {
        const bool ignorable = c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' ||
                               c == '\v' || c == ';';
        if (!ignorable) {
            return false;
        }
    }
    return true;
}

/// The message for a failure: what was being done, SQLite's own words, the
/// code, and `note`.
[[nodiscard]] std::string describe(sqlite3* db, int code, std::string_view context,
                                   std::string_view note = {}) {
    const char* message = db ? sqlite3_errmsg(db) : sqlite3_errstr(code);
    return detail::format("schemata: {}: {} (sqlite {}){}",
                          context,
                          message ? message : "unknown error",
                          code,
                          note);
}

/// Translate a SQLite result code into the matching Schemata exception.
///
/// SQLite reports constraint failures through extended result codes, which
/// pack a sub-code into the high bits of SQLITE_CONSTRAINT. Extended codes
/// are enabled on connect; without that, every constraint failure arrives as
/// the same undifferentiated SQLITE_CONSTRAINT and the normalisation below
/// cannot happen.
///
/// `note` is appended as it stands: the sentence a connection adds when the
/// failure took the whole transaction with it.
[[noreturn]] void raise(sqlite3* db, int code, std::string_view context,
                        std::string_view note = {}) {
    const auto what = describe(db, code, context, note);

    // SQLite has no SQLSTATE.
    constexpr auto d = Dialect::sqlite;

    switch (code) {
        case SQLITE_CONSTRAINT_UNIQUE:
        case SQLITE_CONSTRAINT_PRIMARYKEY:
            throw unique_violation(what, d, code);
        case SQLITE_CONSTRAINT_FOREIGNKEY:
            throw foreign_key_violation(what, d, code);
        case SQLITE_CONSTRAINT_NOTNULL:
            throw not_null_violation(what, d, code);
        case SQLITE_CONSTRAINT_CHECK:
            throw check_violation(what, d, code);
        default:
            break;
    }

    // The low byte carries the primary code that the extended code refines.
    switch (code & 0xFF) {
        case SQLITE_CONSTRAINT:
            throw constraint_violation(what, d, code);
        case SQLITE_BUSY:
        case SQLITE_LOCKED:
            // Every extended form alike. BUSY_RECOVERY, BUSY_SNAPSHOT and
            // LOCKED_SHAREDCACHE are each a lock somebody else holds, met at a
            // different moment, and each is cured the same way: try again.
            // Plain LOCKED is the connection's own -- a DROP TABLE while a read
            // of the table is open -- and retryable() says false for it.
            throw lock_timeout(what, d, code);
        default:
            // SQLITE_CANTOPEN, SQLITE_NOTADB, SQLITE_PERM and SQLITE_AUTH among
            // them: on a statement they are that statement's -- an ATTACH of
            // a file that cannot be opened or is no database, an authorizer's
            // refusal -- and the connection is still there to run the next
            // one. While the file is opened they are the connection's; see
            // raise_opening().
            throw query_error(what, d, code);
    }
}

/// Raise the failure of a statement run while the file is being opened.
///
/// A file that cannot be opened, is no database, or is refused makes a
/// connection that was never handed out, so those are a connection_error
/// here, as a failed `sqlite3_open_v2()` is. Anything else is raised as a
/// statement's.
[[noreturn]] void raise_opening(sqlite3* db, int code, std::string_view context) {
    switch (code & 0xFF) {
        case SQLITE_CANTOPEN:
        case SQLITE_NOTADB:
        case SQLITE_PERM:
        case SQLITE_AUTH:
            throw connection_error(describe(db, code, context), Dialect::sqlite, code);
        default:
            raise(db, code, context);
    }
}

// ---------------------------------------------------------------------------
// Statement
// ---------------------------------------------------------------------------

class SqliteStatement final : public driver::Statement {
public:
    SqliteStatement(sqlite3* db, sqlite3_stmt* stmt, driver::Connection& owner) noexcept
        : db_(db), stmt_(stmt), owner_(&owner) {}

    ~SqliteStatement() override { sqlite3_finalize(stmt_); }

    // -- binding ---------------------------------------------------------
    //
    // The public interface is zero-based for both parameters and columns.
    // SQLite numbers parameters from one and columns from zero, so the
    // offset is applied here and nowhere else.

    void bind_null(int index) override {
        check(sqlite3_bind_null(stmt_, index + 1), "bind null");
    }

    void bind(int index, bool value) override {
        check(sqlite3_bind_int(stmt_, index + 1, value ? 1 : 0), "bind bool");
    }

    void bind(int index, std::int64_t value) override {
        check(sqlite3_bind_int64(stmt_, index + 1, value), "bind int64");
    }

    void bind(int index, std::uint64_t value) override {
        // SQLite has one integer type and it is signed 64-bit. Everything up
        // to 2^63 - 1 stores exactly; above that there is no representation
        // at all, and binding the raw bits would put a negative number in the
        // column and hand it back as one. Refusing is the only reading that
        // does not quietly corrupt the row.
        if (value > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            throw query_build_error(detail::format(
                "schemata: {} does not fit a SQLite INTEGER, which is signed 64-bit. "
                "Values above {} have no representation in SQLite and would read back "
                "as negative; store the column as text, or keep it under the limit.",
                value, std::numeric_limits<std::int64_t>::max()));
        }
        check(sqlite3_bind_int64(stmt_, index + 1, static_cast<std::int64_t>(value)),
              "bind uint64");
    }

    void bind(int index, double value) override {
        // SQLite has no representation for NaN and binds NULL in its place,
        // with no error. Written to a nullable column that is silent data
        // loss: the row reads back as "not measured" and nothing downstream
        // can tell it from a value that was never written. Compared against,
        // it turns every operator into a comparison with NULL that matches
        // nothing, whatever the operator says.
        //
        // Only NaN, because it is the one double this engine cannot bind at
        // all. Infinity binds as itself and compares correctly, and refusing
        // it here took `x < inf` down on SQLite while the same query ran on
        // the MySQL family. Whether a value may be *stored* is not a question
        // a bind can answer -- it cannot see whether the statement writes --
        // so the library asks it on the paths that do, identically on every
        // engine, and this is the floor beneath them.
        if (std::isnan(value)) {
            throw query_build_error(
                "schemata: NaN cannot be bound to a SQLite statement. SQLite has no "
                "representation for it and would bind NULL in its place without a word, so "
                "a comparison with it would match no row and a write would put a null in "
                "the column that nobody wrote.");
        }
        check(sqlite3_bind_double(stmt_, index + 1, value), "bind double");
    }

    void bind(int index, std::string_view value) override {
        // SQLITE_TRANSIENT makes SQLite copy the buffer. SQLITE_STATIC would
        // avoid the copy but require the caller's buffer to outlive the
        // step, and the failure mode of getting that wrong is a
        // use-after-free rather than an error.
        check(sqlite3_bind_text64(stmt_,
                                  index + 1,
                                  value.data(),
                                  static_cast<sqlite3_uint64>(value.size()),
                                  SQLITE_TRANSIENT,
                                  SQLITE_UTF8),
              "bind text");
    }

    void bind(int index, std::span<const std::byte> value) override {
        // A null data pointer makes SQLite ignore the length and bind NULL,
        // which would turn an empty blob into a null column. An empty blob
        // is not null, so it needs a valid pointer with a zero length.
        static constexpr std::byte kEmpty{};
        check(sqlite3_bind_blob64(stmt_,
                                  index + 1,
                                  value.empty() ? &kEmpty : value.data(),
                                  static_cast<sqlite3_uint64>(value.size()),
                                  SQLITE_TRANSIENT),
              "bind blob");
    }

    [[nodiscard]] int parameter_count() const override {
        return sqlite3_bind_parameter_count(stmt_);
    }

    // -- execution -------------------------------------------------------

    [[nodiscard]] bool step() override {
        set_failed(true);  // until this returns

        // Only the first step sends the statement to the engine; the rest
        // read rows it is already producing. Not busy means it has not been
        // stepped since it was prepared, reset or last ran to completion.
        if (sqlite3_stmt_busy(stmt_) == 0) {
            before_statement(*owner_);
        }

        const int rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW) {
            ++row_;
            set_failed(false);
            return true;
        }
        if (rc == SQLITE_DONE) {
            const char* sql = sqlite3_sql(stmt_);
            after_statement(*owner_, sql != nullptr ? sql : "");
            set_failed(false);
            return false;
        }

        // SQLite never commits on its own, so a failure that leaves the
        // connection in autocommit mid-transaction rolled it back: a trigger's
        // RAISE(ROLLBACK), or the disk-full, I/O and out-of-memory errors that
        // SQLite answers by abandoning the transaction.
        const int  code = sqlite3_extended_errcode(db_);
        const auto note = after_failed_statement(*owner_, driver::TransactionEnding::rolled_back);
        raise(db_, code, "step", note);
    }

    void reset() override {
        // sqlite3_reset returns the error code of the preceding step. That
        // failure has already been reported by step(), so the return is
        // deliberately ignored here rather than raised a second time.
        sqlite3_reset(stmt_);
        sqlite3_clear_bindings(stmt_);
    }

    // -- results ---------------------------------------------------------

    [[nodiscard]] int column_count() const override {
        return sqlite3_column_count(stmt_);
    }

    [[nodiscard]] std::string column_name(int index) const override {
        const char* name = sqlite3_column_name(stmt_, index);
        return name ? name : "";
    }

    [[nodiscard]] bool is_null(int index) const override {
        return storage_class(index) == SQLITE_NULL;
    }

    [[nodiscard]] bool get_bool(int index) const override {
        return sqlite3_column_int(stmt_, index) != 0;
    }

    [[nodiscard]] std::int64_t get_int64(int index) const override {
        return sqlite3_column_int64(stmt_, index);
    }

    [[nodiscard]] double get_double(int index) const override {
        return sqlite3_column_double(stmt_, index);
    }

    [[nodiscard]] std::string get_string(int index) const override {
        (void)storage_class(index);
        const auto* text = sqlite3_column_text(stmt_, index);
        if (text == nullptr) {
            return {};
        }
        // Length from column_bytes rather than strlen: a TEXT value may
        // legitimately contain an embedded NUL, and strlen would truncate.
        const int size = sqlite3_column_bytes(stmt_, index);
        return std::string(reinterpret_cast<const char*>(text),
                           static_cast<std::size_t>(size));
    }

    [[nodiscard]] std::vector<std::byte> get_blob(int index) const override {
        (void)storage_class(index);
        const void* data = sqlite3_column_blob(stmt_, index);
        const int   size = sqlite3_column_bytes(stmt_, index);
        if (data == nullptr || size <= 0) {
            // A zero-length blob is not null, and column_blob returns
            // nullptr for it. Both cases yield an empty vector.
            return {};
        }
        const auto* bytes = static_cast<const std::byte*>(data);
        return std::vector<std::byte>(bytes, bytes + size);
    }

    /// The engine's own text, valid until the next step, reset or finalize.
    /// SQLite also moves a column's text on a conversion to or from UTF-16,
    /// which nothing here asks for.
    [[nodiscard]] std::string_view get_text_view(int index) const override {
        (void)storage_class(index);
        const auto* text = sqlite3_column_text(stmt_, index);
        if (text == nullptr) {
            return {};
        }
        // Text first, then its length: the order SQLite documents as leaving
        // the pointer valid.
        const int size = sqlite3_column_bytes(stmt_, index);
        return {reinterpret_cast<const char*>(text), static_cast<std::size_t>(size)};
    }

    /// The engine's own bytes, as `get_text_view()` lives.
    ///
    /// A BLOB value's text is asked for first. Read as text, SQLite gives a
    /// BLOB a terminating NUL, which can move it -- so a text view taken after
    /// a view of the bytes, or a `get_string()`, left the bytes' view pointing
    /// at freed memory. Terminated now, it is not moved again: the text and
    /// the bytes of one BLOB are then the one buffer, and either view can be
    /// taken in either order and held beside the other. The cost is the copy
    /// SQLite may make of a BLOB to terminate it, which a text read of it would
    /// have made anyway. Text and numbers need nothing: their bytes are their
    /// text, which `sqlite3_column_blob()` leaves where it is.
    [[nodiscard]] std::span<const std::byte> get_blob_view(int index) const override {
        if (storage_class(index) == SQLITE_BLOB) {
            (void)sqlite3_column_text(stmt_, index);
        }
        const void* data = sqlite3_column_blob(stmt_, index);
        const int   size = sqlite3_column_bytes(stmt_, index);
        if (data == nullptr || size <= 0) {
            return {};
        }
        return {static_cast<const std::byte*>(data), static_cast<std::size_t>(size)};
    }

    /// By the value itself: a column's affinity leaves each row free to hold
    /// its own storage class -- as the row held it, before a read converted it.
    [[nodiscard]] driver::CellKind cell_kind(int index) const override {
        switch (storage_class(index)) {
            case SQLITE_INTEGER: return driver::CellKind::integer;
            case SQLITE_FLOAT:   return driver::CellKind::real;
            case SQLITE_TEXT:    return driver::CellKind::text;
            case SQLITE_BLOB:    return driver::CellKind::blob;
            default:             return driver::CellKind::null;
        }
    }

private:
    /// The column's storage class as the row brought it, taken before
    /// anything here converts it.
    ///
    /// `sqlite3_column_type()` answers for the value as it is now, and SQLite
    /// converts a value in place when it is read as something else: a BLOB
    /// read as text reports TEXT afterwards. So each converting read notes the
    /// class first, once a row, and `is_null()` and `cell_kind()` answer from
    /// the note.
    [[nodiscard]] int storage_class(int index) const {
        const int columns = sqlite3_column_count(stmt_);
        if (index < 0 || index >= columns) {
            return sqlite3_column_type(stmt_, index);
        }
        if (classes_.size() != static_cast<std::size_t>(columns)) {
            classes_.assign(static_cast<std::size_t>(columns), StorageClass{});
        }
        auto& noted = classes_[static_cast<std::size_t>(index)];
        if (noted.row != row_) {
            noted.type = sqlite3_column_type(stmt_, index);
            noted.row  = row_;
        }
        return noted.type;
    }

    void check(int rc, std::string_view context) const {
        if (rc == SQLITE_OK) {
            return;
        }
        if (rc == SQLITE_RANGE) {
            // A bind index outside the statement's parameters is a
            // programmer error rather than a database fault, and D11 keeps
            // the two apart: callers that catch database_error to mean
            // "the database said no" must not swallow this.
            throw std::invalid_argument(
                detail::format("schemata: parameter index out of range while {}", context));
        }
        // Classify on the code this call returned. sqlite3_extended_errcode
        // reports the connection's last error, which is not necessarily this
        // one.
        raise(db_, rc == SQLITE_MISUSE ? rc : sqlite3_extended_errcode(db_), context);
    }

    sqlite3*      db_;
    sqlite3_stmt* stmt_;

    /// The connection this was prepared on, whose transaction it runs in.
    /// Outlives the statement.
    driver::Connection* owner_;

    /// A column's storage class, and the row it was noted for.
    struct StorageClass {
        std::uint64_t row  = 0;
        int           type = SQLITE_NULL;
    };

    /// One per column, for `storage_class()`.
    mutable std::vector<StorageClass> classes_;

    /// Counts the rows stepped to, from 1; 0 is none.
    std::uint64_t row_ = 0;
};

// ---------------------------------------------------------------------------
// Connection
// ---------------------------------------------------------------------------

class SqliteConnection final : public driver::Connection {
public:
    SqliteConnection(sqlite3*                  handle,
                     std::chrono::milliseconds busy_timeout,
                     bool                      foreign_keys) noexcept
        : handle_(handle), busy_timeout_(busy_timeout), foreign_keys_(foreign_keys) {}

    ~SqliteConnection() override {
        clear_statement_cache();  // finalised while the handle is open
        // close_v2 rather than close: it succeeds even with unfinalised
        // statements outstanding, deferring the actual close until the last
        // one is released. Destructors must not fail.
        sqlite3_close_v2(handle_);
    }

    [[nodiscard]] Dialect dialect() const noexcept override { return Dialect::sqlite; }

    [[nodiscard]] std::string server_version() const override {
        return sqlite3_libversion();
    }

    [[nodiscard]] std::unique_ptr<driver::Statement> prepare(std::string_view sql) override {
        sqlite3_stmt* stmt = nullptr;
        const char*   tail = nullptr;
        const int     rc   = sqlite3_prepare_v2(handle_,
                                            sql.data(),
                                            static_cast<int>(sql.size()),
                                            &stmt,
                                            &tail);
        if (rc != SQLITE_OK) {
            raise(handle_, sqlite3_extended_errcode(handle_),
                  detail::format("preparing '{}'", sql));
        }

        // sqlite3_prepare_v2 compiles the first statement and hands back the
        // rest. Silently dropping the remainder would run part of what was
        // asked for and report success, so the remainder is refused instead.
        const std::string_view remainder(tail, sql.data() + sql.size() - tail);
        if (!is_only_trailing_whitespace(remainder)) {
            sqlite3_finalize(stmt);
            throw std::invalid_argument(detail::format(
                "schemata: prepare() takes one statement, but '{}' contains more; "
                "use execute() for a script",
                sql));
        }
        return std::make_unique<SqliteStatement>(handle_, stmt, *this);
    }

    [[nodiscard]] std::size_t max_parameters() const override {
        // A negative new value only asks: the handle's own limit, which a
        // build may have lowered below the compile-time default.
        const int limit = sqlite3_limit(handle_, SQLITE_LIMIT_VARIABLE_NUMBER, -1);
        return limit > 0 ? static_cast<std::size_t>(limit) : std::size_t{999};
    }

    void execute(std::string_view sql) override {
        before_statement();

        // sqlite3_exec needs NUL termination; string_view does not promise it.
        const std::string text(sql);
        char*             message = nullptr;
        if (sqlite3_exec(handle_, text.c_str(), nullptr, nullptr, &message) != SQLITE_OK) {
            sqlite3_free(message);
            // Not reported as a rollback, although it usually is one: this may
            // be a script, and statements before the failing one -- a COMMIT
            // among them -- have already run, so which way the transaction
            // went cannot be told from here.
            const int  code = sqlite3_extended_errcode(handle_);
            const auto note = after_failed_statement(driver::TransactionEnding::unknown);
            raise(handle_, code, detail::format("executing '{}'", sql), note);
        }

        after_statement(sql);
    }

    [[nodiscard]] std::int64_t affected_rows() const override {
        // sqlite3_changes64 arrived in 3.37.0, and the SQLite a distribution
        // ships is often older: 3.34 on Debian 11 and RHEL 9. The int count
        // before it only differs past two billion rows in one statement.
#if SQLITE_VERSION_NUMBER >= 3037000
        return sqlite3_changes64(handle_);
#else
        return sqlite3_changes(handle_);
#endif
    }

    [[nodiscard]] std::int64_t last_insert_id() const override {
        return sqlite3_last_insert_rowid(handle_);
    }

    // -- transactions ----------------------------------------------------

    void do_begin() override {
        // IMMEDIATE rather than DEFERRED. SQLite allows exactly one writer,
        // and a deferred transaction takes the write lock on first write --
        // which means contention surfaces partway through, after work has
        // been done. IMMEDIATE takes it up front, turning that into a clean
        // failure at the start, subject to the busy timeout.
        execute("BEGIN IMMEDIATE");
    }

    void do_commit() override { execute("COMMIT"); }

    void do_rollback() override { execute("ROLLBACK"); }

    /// Autocommit off means a transaction is open. No round trip: SQLite is
    /// a library, and this reads a flag it already maintains.
    [[nodiscard]] std::optional<bool> server_in_transaction() const override {
        return sqlite3_get_autocommit(handle_) == 0;
    }

    void savepoint(std::string_view name) override {
        detail::require_quotable(name, "the savepoint name");
        execute(detail::format("SAVEPOINT {}", quote_identifier(name, Dialect::sqlite)));
    }

    void release_savepoint(std::string_view name) override {
        detail::require_quotable(name, "the savepoint name");
        execute(detail::format("RELEASE {}", quote_identifier(name, Dialect::sqlite)));
    }

    void rollback_to(std::string_view name) override {
        detail::require_quotable(name, "the savepoint name");
        execute(detail::format("ROLLBACK TO {}", quote_identifier(name, Dialect::sqlite)));
    }

    [[nodiscard]] bool is_alive() override {
        // SQLite is a library reading a local file, not a network client:
        // there is no idle timeout, no server to drop the connection, and
        // nothing to ping. A handle that was opened is usable until closed.
        return handle_ != nullptr;
    }

protected:
    /// Put back what this driver set when it opened the handle.
    ///
    /// SQLite has no session for a server to reset. There is no server: a
    /// PRAGMA a borrower changed stays changed on the handle, and nothing can
    /// enumerate what was changed. So what the driver itself applied is
    /// applied again -- the busy timeout and `foreign_keys` -- and what a
    /// borrower can still leave behind is documented on
    /// `ConnectionPool::Lease::release()`.
    void do_reset_session() override {
        sqlite3_busy_timeout(handle_, static_cast<int>(busy_timeout_.count()));
        execute(foreign_keys_ ? "PRAGMA foreign_keys=ON" : "PRAGMA foreign_keys=OFF");
    }

private:
    sqlite3* handle_;

    /// What the driver applied at open, so a connection changing hands can be
    /// given it back.
    std::chrono::milliseconds busy_timeout_{};
    bool                      foreign_keys_ = false;
};

/// Run a connect-time statement, before a Connection exists to route through.
void exec_raw(sqlite3* db, const char* sql) {
    char* message = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &message) != SQLITE_OK) {
        sqlite3_free(message);
        raise_opening(db, sqlite3_extended_errcode(db), detail::format("executing '{}'", sql));
    }
}

/// Switch the file into WAL mode, waiting out whoever is already doing it.
///
/// The switch takes an exclusive lock on the file, and SQLite does not run
/// the busy handler for it -- so `sqlite3_busy_timeout`, set just above and
/// covering every other statement, does nothing here. A pool opening its
/// first connections on a fresh file therefore had several of them fail at
/// once with SQLITE_BUSY, which is a cold start and a first deploy rather
/// than anything that recurs: once the file is in WAL mode the pragma is a
/// no-op and never contends again.
///
/// Waiting is the whole fix. Whoever holds the lock is setting the same mode
/// this connection wants, so losing the race is not a failure, it is being
/// second.
void enable_wal(sqlite3* db, std::chrono::milliseconds budget) {
    const auto deadline = std::chrono::steady_clock::now() + budget;

    for (auto pause = std::chrono::milliseconds{1};; pause = std::min(pause * 2,
                                                                     std::chrono::milliseconds{50})) {
        char*     message = nullptr;
        const int rc      = sqlite3_exec(db, "PRAGMA journal_mode=WAL", nullptr, nullptr, &message);
        sqlite3_free(message);

        if (rc == SQLITE_OK) {
            return;
        }

        // Changing the journal mode is a write, and a read-only file will not
        // take one -- so asking for WAL made a database Schemata did not
        // create impossible to open at all. WAL is an optimisation the caller
        // asked for rather than something the library needs: a file already
        // in WAL mode opens fine, and one in rollback-journal mode works,
        // just with a reader or a writer at a time instead of both. Leaving
        // the mode alone is the honest answer to "I cannot write here".
        //
        // Compared on the primary code. Extended result codes are on for this
        // connection, so a read-only file answers SQLITE_READONLY_DBMOVED or
        // one of its siblings as often as the bare code, and a busy one can
        // answer SQLITE_BUSY_SNAPSHOT; compared whole, each of those skipped
        // the branch meant for it and failed the open.
        const int primary = rc & 0xFF;
        if (primary == SQLITE_READONLY) {
            return;
        }

        if ((primary != SQLITE_BUSY && primary != SQLITE_LOCKED) ||
            std::chrono::steady_clock::now() >= deadline) {
            raise_opening(db, sqlite3_extended_errcode(db),
                          "executing 'PRAGMA journal_mode=WAL'");
        }
        std::this_thread::sleep_for(pause);
    }
}

} // namespace

std::unique_ptr<driver::Connection> sqlite(SqliteOptions options) {
    sqlite3* handle = nullptr;

    // No CREATE when the caller only means to read: a path that is not there
    // is then an error rather than a new empty database, which is what a tool
    // pointed at the wrong file should say.
    const int flags = options.read_only
                          ? SQLITE_OPEN_READONLY | SQLITE_OPEN_URI
                          : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_URI;

    if (sqlite3_open_v2(options.path.c_str(), &handle, flags, nullptr) != SQLITE_OK) {
        // A failed open still yields a handle carrying the error message, so
        // it has to be read before closing.
        const std::string detail = handle ? sqlite3_errmsg(handle) : "out of memory";
        const int         code   = handle ? sqlite3_extended_errcode(handle) : SQLITE_NOMEM;
        sqlite3_close_v2(handle);
        throw connection_error(
            detail::format("schemata: cannot open '{}': {}", options.path, detail),
            Dialect::sqlite,
            code);
    }

    // Without this, every constraint failure arrives as an undifferentiated
    // SQLITE_CONSTRAINT and cannot be mapped to a specific exception type.
    sqlite3_extended_result_codes(handle, 1);

    auto connection =
        std::make_unique<SqliteConnection>(handle, options.busy_timeout, options.foreign_keys);

    // Ordering matters: the busy timeout goes first so the pragmas below
    // wait for a competing writer rather than failing outright on a
    // contended file.
    sqlite3_busy_timeout(handle, static_cast<int>(options.busy_timeout.count()));

    if (options.wal && !options.read_only && options.path != ":memory:") {
        // An in-memory database has no WAL to enable and reports a journal
        // mode of "memory"; asking anyway is harmless but pointless.
        enable_wal(handle, options.busy_timeout);
    }

    // sqlite3_open_v2() reads nothing of the file, so a file that is no
    // database -- or one encrypted under a key this build does not have --
    // opens without complaint, and the WAL switch above is the first to read
    // it only when it runs. Read the header here in every mode, so such a
    // file is a connection_error now rather than a query_error from the
    // first statement a caller sends. `sqlite_master` rather than its newer
    // name `sqlite_schema`, which a system SQLite before 3.33 does not know.
    exec_raw(handle, "SELECT count(*) FROM sqlite_master");

    if (options.foreign_keys) {
        exec_raw(handle, "PRAGMA foreign_keys=ON");
    }

    return connection;
}

std::unique_ptr<driver::Connection> sqlite(std::string path) {
    SqliteOptions options;
    options.path = std::move(path);
    return sqlite(std::move(options));
}

} // namespace schemata
