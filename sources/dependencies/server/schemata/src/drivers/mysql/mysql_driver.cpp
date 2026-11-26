// Driver for the MySQL family.
//
// Compiled twice: once into sch_mysql against Oracle's client library, once
// into sch_mariadb against MariaDB Connector/C. Both export the same mysql_*
// API, so the source is identical and only the linked library and the
// flavour define differ.

#if !defined(SCHEMATA_FLAVOUR_MYSQL) && !defined(SCHEMATA_FLAVOUR_MARIADB)
#  error "Build this file into sch_mysql or sch_mariadb, not directly."
#endif

#if defined(SCHEMATA_FLAVOUR_MARIADB)
#  include <schemata/mariadb.h>
#else
#  include <schemata/mysql.h>
#endif

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>

#include <mysql.h>

#include "core/format.h"

namespace schemata {
namespace {

// ---------------------------------------------------------------------------
// Error mapping
// ---------------------------------------------------------------------------

// Server error numbers, spelled out rather than relying on mysqld_error.h,
// whose contents differ between the two client packages.
constexpr unsigned kDupEntry             = 1062;  // ER_DUP_ENTRY
constexpr unsigned kDupEntryWithKeyName  = 1586;  // ER_DUP_ENTRY_WITH_KEY_NAME
constexpr unsigned kDupUnique            = 1169;  // ER_DUP_UNIQUE
constexpr unsigned kRowIsReferenced      = 1451;  // ER_ROW_IS_REFERENCED_2
constexpr unsigned kNoReferencedRow      = 1452;  // ER_NO_REFERENCED_ROW_2
constexpr unsigned kRowIsReferencedOld   = 1217;  // ER_ROW_IS_REFERENCED
constexpr unsigned kNoReferencedRowOld   = 1216;  // ER_NO_REFERENCED_ROW
constexpr unsigned kBadNull              = 1048;  // ER_BAD_NULL_ERROR
constexpr unsigned kNoDefaultForField    = 1364;  // ER_NO_DEFAULT_FOR_FIELD
constexpr unsigned kCheckConstraint      = 3819;  // ER_CHECK_CONSTRAINT_VIOLATED
constexpr unsigned kConstraintFailed     = 4025;  // MariaDB ER_CONSTRAINT_FAILED

constexpr unsigned kAccessDenied         = 1045;  // ER_ACCESS_DENIED_ERROR
constexpr unsigned kDbAccessDenied       = 1044;  // ER_DBACCESS_DENIED_ERROR
constexpr unsigned kUnknownDatabase      = 1049;  // ER_BAD_DB_ERROR
constexpr unsigned kCantConnect          = 2002;  // CR_CONNECTION_ERROR
constexpr unsigned kCantConnectHost      = 2003;  // CR_CONN_HOST_ERROR
constexpr unsigned kServerGone           = 2006;  // CR_SERVER_GONE_ERROR
constexpr unsigned kServerLost           = 2013;  // CR_SERVER_LOST
constexpr unsigned kServerLostExtended   = 2055;  // CR_SERVER_LOST_EXTENDED
constexpr unsigned kLockWaitTimeout      = 1205;  // ER_LOCK_WAIT_TIMEOUT
constexpr unsigned kDeadlock             = 1213;  // ER_LOCK_DEADLOCK
constexpr unsigned kNewStmtMetadata      = 2057;  // CR_NEW_STMT_METADATA

// Each defined by one client package's mysqld_error.h and not the other's, so
// neither could be spelled by name in both builds even if it were included --
// and each means something else on the other server, so each is matched
// together with its dialect. See raise().
constexpr unsigned kInteractionTimeout   = 4031;  // MySQL ER_CLIENT_INTERACTION_TIMEOUT
constexpr unsigned kConnectionKilled     = 1927;  // MariaDB ER_CONNECTION_KILLED

/// Raise the exception matching a server error.
///
/// `note` is appended as it stands: the sentence a connection adds when the
/// failure took the whole transaction with it.
[[noreturn]] void raise(Dialect          dialect,
                        unsigned         code,
                        std::string_view sqlstate,
                        std::string_view message,
                        std::string_view context,
                        std::string_view note = {}) {
    const auto what = detail::format("schemata: {}: {} ({} {}){}",
                                     context,
                                     message,
                                     to_string(dialect),
                                     code,
                                     note);
    const std::string state(sqlstate);
    const int         native = static_cast<int>(code);

    // The server hanging up on a session idle past wait_timeout, as MySQL
    // 8.0.24 and later say so at the next statement, and a session KILLed
    // under its statement, as MariaDB says so. By dialect as well as number:
    // each number is another error on the other server -- 4031 is MariaDB's
    // ER_REFERENCED_TRG_DOES_NOT_EXIST, a CREATE TRIGGER naming a trigger to
    // follow that is not there, which is the statement's failure and leaves
    // the connection as it was.
    if ((dialect == Dialect::mysql && code == kInteractionTimeout) ||
        (dialect == Dialect::mariadb && code == kConnectionKilled)) {
        throw connection_error(what, dialect, native, state);
    }

    switch (code) {
        case kDupEntry:
        case kDupEntryWithKeyName:
        case kDupUnique:
            throw unique_violation(what, dialect, native, state);

        case kRowIsReferenced:
        case kNoReferencedRow:
        case kRowIsReferencedOld:
        case kNoReferencedRowOld:
            throw foreign_key_violation(what, dialect, native, state);

        case kBadNull:
        case kNoDefaultForField:
            throw not_null_violation(what, dialect, native, state);

        case kCheckConstraint:
        case kConstraintFailed:
            throw check_violation(what, dialect, native, state);

        // Refused a privilege, or named a database that is not there: this
        // statement's failure, and the connection is still there to run the
        // next one. Raised as a connection_error, a caller that reconnects on
        // one reconnected and was refused again, for ever. Refused while
        // connecting, they are a connection_error, which connect() raises
        // itself for whatever code the handshake failed with.
        case kAccessDenied:
        case kDbAccessDenied:
        case kUnknownDatabase:
            throw query_error(what, dialect, native, state);

        case kCantConnect:
        case kCantConnectHost:
        case kServerGone:
        case kServerLost:
        case kServerLostExtended:
            throw connection_error(what, dialect, native, state);

        case kLockWaitTimeout:
            // Only why the statement failed. What became of the transaction
            // is the connection's to read from the server, and is not decided
            // here: see rolls_back_the_transaction.
            throw lock_timeout(what, dialect, native, state);

        case kDeadlock:
            // The victim's whole transaction is gone, which the connection
            // records from the server's flags: see rolls_back_the_transaction.
            throw deadlock(what, dialect, native, state);

        default:
            throw query_error(what, dialect, native, state);
    }
}

[[noreturn]] void raise_conn(MYSQL* handle, Dialect dialect, std::string_view context) {
    raise(dialect, mysql_errno(handle), mysql_sqlstate(handle), mysql_error(handle), context);
}

/// Whether an error that ended the transaction did so by rolling it back.
///
/// Asked only once the server's status flag has said the transaction is
/// gone, so this classifies rather than decides. That ordering is the point:
/// deciding from the code alone is how a lock-wait timeout came to be taken
/// for a rollback. With the default `innodb_rollback_on_timeout=0` a timeout
/// rolls back only the statement, the transaction stays open with everything
/// before it applied -- and a connection that believed it gone sent no
/// ROLLBACK, so the next START TRANSACTION committed the orphan.
///
/// A deadlock always takes the transaction with it, a timeout does under
/// `innodb_rollback_on_timeout=1`, and MariaDB's snapshot isolation aborts the
/// transaction whose write lost the race; where the flag says one of those
/// ended it, it was a rollback. Every other code is left to the statement it
/// came from -- see `failure_ending` below.
[[nodiscard]] bool rolls_back_the_transaction(unsigned int code) noexcept {
    constexpr unsigned int record_changed = 1020;  // MariaDB, under innodb_snapshot_isolation
    return code == kDeadlock || code == kLockWaitTimeout || code == record_changed;
}

/// Which way a failed statement ended the transaction it ran in.
///
/// The code alone cannot say. The list above is the set of errors that roll a
/// transaction back whatever ran into them, and treating everything else as
/// DDL's implicit commit made every other rollback -- a foreign key failing
/// inside a transaction InnoDB had already abandoned, a killed query, a
/// statement refused while the server was rolling back around it -- look like
/// work that might have been committed, which is not something a caller can
/// retry.
///
/// So the statement decides. Nothing in a SELECT or a DML statement can
/// commit, so when one of those ends a transaction the engine rolled it back.
/// DDL commits implicitly before it runs. A routine runs statements nobody
/// here saw, and only there is the outcome genuinely unknown.
[[nodiscard]] driver::TransactionEnding failure_ending(unsigned int    code,
                                                       std::string_view sql) noexcept {
    if (rolls_back_the_transaction(code)) {
        return driver::TransactionEnding::rolled_back;
    }
    switch (driver::statement_kind(sql)) {
        case driver::StatementKind::rows:
            return driver::TransactionEnding::rolled_back;
        case driver::StatementKind::schema:
            return driver::TransactionEnding::implicit_commit;
        default:
            return driver::TransactionEnding::unknown;
    }
}

[[noreturn]] void raise_stmt(MYSQL_STMT* stmt, Dialect dialect, std::string_view context) {
    raise(dialect, mysql_stmt_errno(stmt), mysql_stmt_sqlstate(stmt),
          mysql_stmt_error(stmt), context);
}

/// Which dialect a connected server actually speaks.
///
/// Decided from the server, never from the linked client library. MariaDB
/// Connector/C talks to MySQL servers and vice versa, and the DDL the two
/// accept genuinely differs, so trusting the link-time choice would emit the
/// wrong migrations for a perfectly working connection.
[[nodiscard]] Dialect detect_dialect(MYSQL* handle) noexcept {
    const char* info = mysql_get_server_info(handle);
    if (info == nullptr) {
        return Dialect::mysql;
    }
    // MariaDB puts its name in the version string, e.g. "10.11.6-MariaDB".
    return std::string_view{info}.find("MariaDB") != std::string_view::npos
               ? Dialect::mariadb
               : Dialect::mysql;
}

/// How far the server's status flags can be trusted right now.
///
/// Every OK and EOF packet carries them, so after a statement succeeds they
/// are exactly the server's word. An error packet carries none, which leaves
/// the flags describing the statement *before* the failure -- and a failure
/// is exactly when the transaction may have gone. Owned by the connection and
/// shared with its statements, which are the ones that see the packets.
struct StatusFreshness {
    /// The last packet was an error, so the flags are from before it.
    bool stale = false;

    /// Refreshing them failed too: the connection is too far gone to ask.
    bool unreadable = false;

    void note_success() noexcept {
        stale      = false;
        unreadable = false;
    }

    void note_error() noexcept { stale = true; }
};

/// What the last statement on a connection counted. Owned by the connection
/// and shared with its statements, which are the ones that see the counts.
struct RowCounts {
    /// `mysql_affected_rows()`: for an UPDATE, the rows it changed.
    std::int64_t affected = 0;

    /// For an UPDATE, the rows its WHERE matched; `affected` otherwise.
    std::int64_t matched = 0;

    /// `mysql_warning_count()`: the warnings, errors and notes it drew.
    std::int64_t warnings = 0;
};

/// The rows an UPDATE matched, from the info line the server sent with it:
/// `Rows matched: 1  Changed: 0  Warnings: 0`, whose first number is the rows
/// matched. `affected` where there is no such line or no number in it.
[[nodiscard]] std::int64_t matched_rows_of(const char* info, std::int64_t affected) noexcept {
    if (info == nullptr) {
        return affected;
    }
    const std::string_view text(info);
    const auto             digit = text.find_first_of("0123456789");
    if (digit == std::string_view::npos) {
        return affected;
    }
    const char*  last   = text.data() + text.size();
    std::int64_t value  = 0;
    const auto   result = std::from_chars(text.data() + digit, last, value);
    return result.ec == std::errc{} ? value : affected;
}

/// Record what a statement that just ran counted, before anything else runs.
void note_counts(RowCounts& counts, MYSQL* handle, my_ulonglong rows, std::string_view sql) {
    // The API reports failure as (unsigned)-1.
    counts.affected =
        rows == static_cast<my_ulonglong>(-1) ? 0 : static_cast<std::int64_t>(rows);
    counts.matched = driver::is_update(sql)
                         ? matched_rows_of(mysql_info(handle), counts.affected)
                         : counts.affected;
    counts.warnings = static_cast<std::int64_t>(mysql_warning_count(handle));
}

// ---------------------------------------------------------------------------
// Bind storage
// ---------------------------------------------------------------------------

/// Backing store for one bound parameter or fetched column.
///
/// MYSQL_BIND holds raw pointers into memory the caller owns, and the client
/// library reads and writes through them during execute and fetch. Every
/// slot therefore needs an address that stays valid for the statement's
/// lifetime, which is why these live in a vector that is sized once and
/// never resized.
struct Slot {
    // is_null and error are declared as one-byte types by both client
    // packages, but not the *same* one-byte type: MySQL 8 uses bool, MariaDB
    // uses my_bool (a char). Storing them as char and casting on assignment
    // works for either without a compile-time dependency on which is which.
    char              is_null = 0;
    char              error   = 0;
    unsigned long     length  = 0;
    std::int64_t      integer = 0;
    double            real    = 0.0;
    std::vector<char> buffer;
};

/// Read a floating-point value out of text the server sent.
///
/// Not `strtod`: that follows the host program's global C locale, where a
/// comma is the decimal separator -- and `12.34` parsed under one of those
/// stops at the point and silently becomes 12. A library has no business
/// depending on what its caller set that to.
///
/// Not `from_chars` either, whose floating-point overload is still missing
/// from some of the C++20 standard libraries this targets. A stream imbued
/// with the classic locale is available everywhere and reads the same digits
/// on every machine.
///
/// Reached whenever the MySQL family answers with text and a double is asked
/// for: a `DECIMAL` read by `rows_from_sql<double>`, most often.
///
/// Empty rather than zero when the text is not one number from end to end.
/// A zero is a value, and passed off as one it answered a question the
/// server never did.
[[nodiscard]] std::optional<double> parse_double(std::string_view text) {
    std::istringstream stream{std::string(text)};
    stream.imbue(std::locale::classic());
    double value = 0.0;
    stream >> value;
    if (stream.fail() || stream.peek() != std::char_traits<char>::eof()) {
        return std::nullopt;
    }
    return value;
}

/// The first double past the int64 range, which is 2^63 and so is exact in a
/// double. A value belongs to the range when it is at least -kInt64Bound and
/// below kInt64Bound; every comparison against a NaN is false, which puts one
/// outside without a test of its own.
constexpr double kInt64Bound = 9223372036854775808.0;

/// Refuse a column whose text is not the number it is being read as.
///
/// A `query_error`, as SQLite's own "integer overflow" is for the same total,
/// naming what the server sent so that a log holds the real answer. Native
/// code 0, because the server reported no error: it answered with a number
/// the type asked for cannot hold.
[[noreturn]] void raise_unreadable_number(Dialect          dialect,
                                          std::string_view column,
                                          std::string_view text,
                                          std::string_view wanted) {
    throw query_error(
        detail::format("schemata: reading column '{}': the server sent '{}', which "
                       "does not fit {}",
                       column, text, wanted),
        dialect, 0);
}

/// How a fetched column is held in its Slot.
enum class Storage { integer, real, text, bits };

/// A BIT(n) value, which the server sends as bytes, most significant first.
///
/// There is no integer buffer that will take one. Bound to MYSQL_TYPE_LONGLONG,
/// MySQL's client leaves the buffer untouched and every BIT column reads back
/// as zero, while MariaDB's copies the bytes in as they are -- so BIT(12)'s
/// 0x0F 0xFF became 65295 on a little-endian host rather than 4095. Read as
/// bytes and assembled here, both clients agree, and BIT(64) of all ones
/// survives the trip.
[[nodiscard]] std::uint64_t bits_value(std::string_view bytes) noexcept {
    std::uint64_t value = 0;
    for (const char byte : bytes) {
        value = (value << 8) | static_cast<unsigned char>(byte);
    }
    return value;
}

[[nodiscard]] Storage storage_for(enum_field_types type) noexcept {
    switch (type) {
        case MYSQL_TYPE_TINY:
        case MYSQL_TYPE_SHORT:
        case MYSQL_TYPE_LONG:
        case MYSQL_TYPE_INT24:
        case MYSQL_TYPE_LONGLONG:
        case MYSQL_TYPE_YEAR:
            return Storage::integer;
        case MYSQL_TYPE_BIT:
            return Storage::bits;
        case MYSQL_TYPE_FLOAT:
        case MYSQL_TYPE_DOUBLE:
            return Storage::real;
        default:
            // Strings, blobs, dates, times, decimals and JSON all come back
            // as text. DECIMAL in particular must not become a double.
            return Storage::text;
    }
}

/// The character set number both servers give binary data: `binary`, 63.
constexpr unsigned kBinaryCharset = 63;

/// Whether a column holds bytes rather than text: a BINARY, VARBINARY, BLOB
/// or GEOMETRY column. Numbers, dates and JSON report the binary character
/// set too, and are not bytes.
[[nodiscard]] bool holds_bytes(const MYSQL_FIELD& field) noexcept {
    switch (field.type) {
        case MYSQL_TYPE_STRING:
        case MYSQL_TYPE_VAR_STRING:
        case MYSQL_TYPE_VARCHAR:
        case MYSQL_TYPE_TINY_BLOB:
        case MYSQL_TYPE_MEDIUM_BLOB:
        case MYSQL_TYPE_LONG_BLOB:
        case MYSQL_TYPE_BLOB:
            return field.charsetnr == kBinaryCharset;
        case MYSQL_TYPE_GEOMETRY:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] enum_field_types buffer_type_for(Storage s) noexcept {
    switch (s) {
        case Storage::integer: return MYSQL_TYPE_LONGLONG;
        case Storage::real:    return MYSQL_TYPE_DOUBLE;
        // Both come back as a run of bytes of a length only the row knows.
        case Storage::text:
        case Storage::bits:    break;
    }
    return MYSQL_TYPE_STRING;
}

// ---------------------------------------------------------------------------
// Statement
// ---------------------------------------------------------------------------

class MySqlStatement final : public driver::Statement {
public:
    MySqlStatement(MYSQL*              handle,
                   MYSQL_STMT*         stmt,
                   Dialect             dialect,
                   RowCounts*          counts,
                   driver::Connection& owner,
                   StatusFreshness*    status,
                   std::string         sql)
        : handle_(handle),
          stmt_(stmt),
          dialect_(dialect),
          counts_(counts),
          owner_(&owner),
          status_(status),
          sql_(std::move(sql)) {
        const auto params = mysql_stmt_param_count(stmt_);
        param_slots_.resize(params);
        param_binds_.resize(params);
        clear_parameters();

        // Absent for a statement that returns no rows, which is not an error:
        // INSERT and DDL land here. Absent too for a CALL, whose result sets
        // the server cannot describe until the procedure has run -- so this is
        // asked again after execute rather than only here, which is why
        // from_sql() over a procedure used to come back empty.
        read_metadata();
    }

    ~MySqlStatement() override {
        drain_results();
        if (stmt_ != nullptr) {
            mysql_stmt_close(stmt_);
        }
    }

    // -- binding ---------------------------------------------------------

    void bind_null(int index) override {
        auto [slot, bind] = param(index);   // ParamRef holds references
        bind.buffer_type   = MYSQL_TYPE_NULL;
        slot.is_null       = 1;
        set_is_null(bind, slot);
    }

    void bind(int index, bool value) override {
        auto [slot, bind] = value_param(index);   // ParamRef holds references
        slot.integer     = value ? 1 : 0;
        // Not MYSQL_TYPE_TINY: that tells the client to read one byte out of
        // an eight-byte buffer, which is the low byte only on a
        // little-endian host. The server coerces a BIGINT into TINYINT(1)
        // without complaint, and this stays correct everywhere.
        bind.buffer_type = MYSQL_TYPE_LONGLONG;
        bind.buffer      = &slot.integer;
        bind.is_unsigned = 0;
    }

    void bind(int index, std::int64_t value) override {
        auto [slot, bind] = value_param(index);   // ParamRef holds references
        slot.integer       = value;
        bind.buffer_type = MYSQL_TYPE_LONGLONG;
        bind.buffer      = &slot.integer;
        bind.is_unsigned = 0;
    }

    void bind(int index, std::uint64_t value) override {
        auto [slot, bind] = value_param(index);   // ParamRef holds references
        // The same eight bytes as the signed binding; is_unsigned is what
        // tells the server the top bit is magnitude rather than sign, and it
        // is the whole difference between storing 2^63 and storing -2^63.
        slot.integer     = static_cast<std::int64_t>(value);
        bind.buffer_type = MYSQL_TYPE_LONGLONG;
        bind.buffer      = &slot.integer;
        bind.is_unsigned = 1;
    }

    void bind(int index, double value) override {
        auto [slot, bind] = value_param(index);   // ParamRef holds references
        slot.real        = value;
        bind.buffer_type = MYSQL_TYPE_DOUBLE;
        bind.buffer      = &slot.real;
    }

    void bind(int index, std::string_view value) override {
        auto [slot, bind] = value_param(index);   // ParamRef holds references
        slot.buffer.assign(value.begin(), value.end());
        slot.length      = static_cast<unsigned long>(slot.buffer.size());
        bind.buffer_type = MYSQL_TYPE_STRING;
        // An empty string still needs a non-null buffer pointer, or the
        // client treats the parameter as absent.
        bind.buffer        = slot.buffer.empty() ? const_cast<char*>("") : slot.buffer.data();
        bind.buffer_length = slot.length;
        bind.length        = &slot.length;
    }

    void bind(int index, std::span<const std::byte> value) override {
        auto [slot, bind] = value_param(index);   // ParamRef holds references
        slot.buffer.resize(value.size());
        std::memcpy(slot.buffer.data(), value.data(), value.size());
        slot.length        = static_cast<unsigned long>(value.size());
        bind.buffer_type   = MYSQL_TYPE_BLOB;
        bind.buffer        = slot.buffer.empty() ? const_cast<char*>("") : slot.buffer.data();
        bind.buffer_length = slot.length;
        bind.length        = &slot.length;
    }

    [[nodiscard]] int parameter_count() const override {
        return static_cast<int>(param_slots_.size());
    }

    // -- execution -------------------------------------------------------

    [[nodiscard]] bool step() override {
        set_failed(true);  // until this returns
        if (!executed_) {
            execute_once();
        }
        // No result set: one step runs the statement and reports done.
        bool row = false;
        if (!result_slots_.empty()) {
            row = fetch_row();
            if (!row) {
                // The rows are read, so anything the statement has left to
                // send is taken now, while there is still a caller to report
                // a failure to.
                report_drained();
            }
        }
        set_failed(false);
        return row;
    }

    /// Ready the statement to run again, without asking the server.
    ///
    /// `mysql_stmt_reset` is a round trip (COM_STMT_RESET, which waits for a
    /// reply), and made re-running a prepared statement cost as many trips as
    /// preparing a fresh one. What it clears on the server is long data sent
    /// with `mysql_stmt_send_long_data` and an open cursor, and this driver
    /// uses neither: every result is stored client-side at execute, so once
    /// the rest of a procedure's results are drained and the stored one freed,
    /// nothing is pending on the server and the next execute runs as the
    /// first did. Both client libraries clear the statement's own error and
    /// result state at execute.
    void reset() override {
        if (executed_) {
            drain_results();
            mysql_stmt_free_result(stmt_);
            executed_ = false;
        }
        clear_parameters();
    }

    // -- results ---------------------------------------------------------

    [[nodiscard]] int column_count() const override {
        return static_cast<int>(column_names_.size());
    }

    [[nodiscard]] std::string column_name(int index) const override {
        return at(column_names_, index);
    }

    [[nodiscard]] bool is_null(int index) const override {
        return result_slots_.at(static_cast<std::size_t>(index)).is_null != 0;
    }

    [[nodiscard]] bool get_bool(int index) const override { return get_int64(index) != 0; }

    [[nodiscard]] std::int64_t get_int64(int index) const override {
        const auto  i    = static_cast<std::size_t>(index);
        const auto& slot = result_slots_.at(i);
        // mysql_stmt_fetch does not touch the buffer for a NULL value, so
        // without this the previous row's number comes back. SQLite returns
        // zero, and the materialiser is written against that.
        if (slot.is_null != 0) {
            return 0;
        }
        switch (storage_.at(i)) {
            case Storage::integer: return slot.integer;
            case Storage::real:
                // A double outside the int64 range has no integer to be cast
                // to: the conversion is undefined, and what came back was
                // whatever the instruction happened to leave behind -- a
                // whole-looking number nobody stored. 2^63 is exact in a
                // double, so the bound is exact; a NaN fails it as well.
                if (!(slot.real >= -kInt64Bound && slot.real < kInt64Bound)) {
                    raise_unreadable_number(dialect_, column_names_.at(i),
                                            detail::format("{}", slot.real),
                                            "a 64-bit integer");
                }
                return static_cast<std::int64_t>(slot.real);
            case Storage::bits:
                // The bit pattern, as a uint64 column's value reaches the
                // caller: BIT(64) of all ones is -1 here and 2^64 - 1 there.
                // No range check: n is at most 64 bits, which is what this
                // returns, and every one of them is a value that was stored.
                return static_cast<std::int64_t>(bits_of(i));
            case Storage::text: break;
        }
        const std::string_view text(slot.buffer.data(), slot.buffer.size());
        const char* const      last   = text.data() + text.size();
        std::int64_t           value  = 0;
        const auto             result = std::from_chars(text.data(), last, value);
        if (result.ec != std::errc{} || result.ptr != last) {
            // The MySQL family answers SUM over an integer column with
            // DECIMAL, which holds a total no int64 can. Unchecked, from_chars
            // left the zero in place and a sum past the range read as 0 --
            // where SQLite refuses the same total with "integer overflow".
            raise_unreadable_number(dialect_, column_names_.at(i), text, "a 64-bit integer");
        }
        return value;
    }

    [[nodiscard]] double get_double(int index) const override {
        const auto  i    = static_cast<std::size_t>(index);
        const auto& slot = result_slots_.at(i);
        if (slot.is_null != 0) {
            return 0.0;
        }
        switch (storage_.at(i)) {
            case Storage::real:    return slot.real;
            case Storage::integer: return static_cast<double>(slot.integer);
            case Storage::bits:    return static_cast<double>(bits_of(i));
            case Storage::text:    break;
        }
        const std::string_view text(slot.buffer.data(), slot.buffer.size());
        const auto             value = parse_double(text);
        if (!value) {
            raise_unreadable_number(dialect_, column_names_.at(i), text, "a double");
        }
        return *value;
    }

    [[nodiscard]] std::string get_string(int index) const override {
        const auto  i    = static_cast<std::size_t>(index);
        const auto& slot = result_slots_.at(i);
        switch (storage_.at(i)) {
            case Storage::integer: return detail::format("{}", slot.integer);
            case Storage::real:    return detail::format("{}", slot.real);
            // As a number rather than as its bytes: BIT holds no text, and a
            // caller asking for the string form of one means its value.
            case Storage::bits:    return detail::format("{}", bits_of(i));
            case Storage::text:    break;
        }
        return std::string(slot.buffer.data(), slot.buffer.size());
    }

    [[nodiscard]] std::vector<std::byte> get_blob(int index) const override {
        const auto& slot = result_slots_.at(static_cast<std::size_t>(index));
        const auto* data = reinterpret_cast<const std::byte*>(slot.buffer.data());
        return std::vector<std::byte>(data, data + slot.buffer.size());
    }

    /// The buffer the row was fetched into, which the next fetch overwrites
    /// and the next execute may give back (`kKeptBufferCap`). A number column
    /// has no text of its own there, so it is formatted, as `get_string()`
    /// formats it, into a buffer the statement keeps for the column.
    ///
    /// Formatted once per row. Formatting again on a second read assigned a
    /// new string over the old, and one longer than the small-string buffer --
    /// a 20-digit BIGINT, `0.30000000000000004` -- freed the heap block the
    /// first view of it still pointed into.
    [[nodiscard]] std::string_view get_text_view(int index) const override {
        const auto  i    = static_cast<std::size_t>(index);
        const auto& slot = result_slots_.at(i);
        if (storage_.at(i) == Storage::text) {
            return {slot.buffer.data(), slot.buffer.size()};
        }
        // Sized to the columns in one go, before any view of this row is
        // taken from it: growing it later would move the strings under the
        // views already lent out.
        if (formatted_.size() != result_slots_.size()) {
            formatted_.assign(result_slots_.size(), Formatted{});
        }
        auto& cell = formatted_[i];
        if (cell.row != row_serial_) {
            cell.text = slot.is_null != 0 ? std::string{} : get_string(index);
            cell.row  = row_serial_;
        }
        return cell.text;
    }

    [[nodiscard]] std::span<const std::byte> get_blob_view(int index) const override {
        const auto& slot = result_slots_.at(static_cast<std::size_t>(index));
        return {reinterpret_cast<const std::byte*>(slot.buffer.data()), slot.buffer.size()};
    }

    /// By the column's type, the same for every row but a NULL.
    [[nodiscard]] driver::CellKind cell_kind(int index) const override {
        const auto i = static_cast<std::size_t>(index);
        if (result_slots_.at(i).is_null != 0) {
            return driver::CellKind::null;
        }
        switch (storage_.at(i)) {
            case Storage::integer:
                return unsigned_.at(i) ? driver::CellKind::unsigned_integer
                                       : driver::CellKind::integer;
            case Storage::bits: return driver::CellKind::unsigned_integer;
            case Storage::real: return driver::CellKind::real;
            case Storage::text: break;
        }
        return shape_.at(i).bytes ? driver::CellKind::blob : driver::CellKind::text;
    }

private:
    /// The value of a BIT column, from the bytes the row brought back.
    [[nodiscard]] std::uint64_t bits_of(std::size_t index) const {
        const auto& slot = result_slots_.at(index);
        return bits_value(std::string_view(slot.buffer.data(), slot.buffer.size()));
    }

    struct ParamRef {
        Slot&       slot;
        MYSQL_BIND& bind;
    };

    /// Reset every parameter to a well-formed NULL bind.
    ///
    /// A zeroed MYSQL_BIND is not a NULL bind: buffer_type 0 is
    /// MYSQL_TYPE_DECIMAL, with a null buffer behind it. Leaving parameters
    /// that way means an unbound one is sent as a malformed DECIMAL rather
    /// than as NULL, which is what SQLite does and what a caller expects.
    void clear_parameters() {
        std::memset(param_binds_.data(), 0, param_binds_.size() * sizeof(MYSQL_BIND));
        for (std::size_t i = 0; i < param_slots_.size(); ++i) {
            param_slots_[i]             = Slot{};
            param_slots_[i].is_null     = 1;
            param_binds_[i].buffer_type = MYSQL_TYPE_NULL;
            set_is_null(param_binds_[i], param_slots_[i]);
        }
    }

    /// Begin binding a value, clearing any NULL flag left by a previous bind.
    ///
    /// libmysql checks *is_null before it looks at the buffer, so a
    /// parameter rebound after bind_null() would otherwise still be sent as
    /// NULL and the new value dropped without a word. SQLite overwrites
    /// unconditionally; the two backends have to agree.
    [[nodiscard]] ParamRef value_param(int index) {
        ParamRef ref  = param(index);
        ref.slot.is_null = 0;
        set_is_null(ref.bind, ref.slot);
        return ref;
    }

    [[nodiscard]] ParamRef param(int index) {
        const auto i = static_cast<std::size_t>(index);
        if (i >= param_slots_.size()) {
            // A programmer error, not a database fault (D11). The
            // distinction is load-bearing: recorded_fingerprint() catches
            // database_error wholesale to mean "no meta table yet", so a
            // query_error here would be swallowed and every startup would
            // silently re-read the entire live schema.
            throw std::invalid_argument(detail::format(
                "schemata: parameter index {} out of range (statement takes {})", index,
                param_slots_.size()));
        }
        return {param_slots_[i], param_binds_[i]};
    }

    /// MYSQL_BIND::is_null points at bool on MySQL and my_bool on MariaDB.
    /// Both are one byte, so the cast is safe and keeps this source free of
    /// a compile-time dependency on which package is in use.
    static void set_is_null(MYSQL_BIND& bind, Slot& slot) {
        bind.is_null = reinterpret_cast<decltype(bind.is_null)>(&slot.is_null);
    }

    static void set_error(MYSQL_BIND& bind, Slot& slot) {
        bind.error = reinterpret_cast<decltype(bind.error)>(&slot.error);
    }

    template <typename T>
    [[nodiscard]] static T at(const std::vector<T>& v, int index) {
        return v.at(static_cast<std::size_t>(index));
    }

    /// Raise a failure of this statement, with whatever it did to the
    /// transaction.
    [[noreturn]] void raise_failure(std::string_view context) {
        // Captured first: finding out what became of the transaction may cost
        // a round trip on the connection.
        raise_failure(Failure::of(stmt_), context);
    }

    /// An error the statement reported, kept past whatever replaces it.
    struct Failure {
        unsigned    code = 0;
        std::string state;
        std::string message;

        [[nodiscard]] static Failure of(MYSQL_STMT* stmt) {
            return {mysql_stmt_errno(stmt), mysql_stmt_sqlstate(stmt), mysql_stmt_error(stmt)};
        }
    };

    [[noreturn]] void raise_failure(const Failure& failure, std::string_view context) {
        status_->note_error();
        const auto note = after_failed_statement(*owner_, failure_ending(failure.code, sql_));
        raise(dialect_, failure.code, failure.state, failure.message, context, note);
    }

    void execute_once() {
        if (stmt_ == nullptr) {
            // Only a SELECT is one to send again as it stands; anything else
            // has already done whatever it does, once.
            throw query_error(
                detail::format(
                    "schemata: '{}' could not be prepared again after the server ran "
                    "it and its result changed shape, and cannot be run through this "
                    "statement; {}",
                    sql_,
                    driver::is_select(sql_) ? "prepare it afresh"
                                            : "check what it did before preparing it afresh"),
                dialect_, 0);
        }
        before_statement(*owner_);

        if (!send()) {
            if (mysql_stmt_errno(stmt_) != kNewStmtMetadata) {
                raise_failure("executing statement");
            }
            // The server re-prepared the statement for a table that changed
            // since -- a column added under `SELECT *` -- and sent a result
            // with a different number of columns, which neither client will
            // hand out through a statement prepared for the old number.
            //
            // By then the server has run it: the refusal, CR_NEW_STMT_METADATA,
            // is the client library's, not the server's. The statement is
            // prepared again whatever it is, which reads the refused result
            // off the connection -- busy until it goes -- and leaves this one
            // fit to run again. The new one is prepared under the session's
            // default schema as it is now: a statement not in the cache, run
            // after a `USE`, reads that schema's table from here on.
            //
            // Only a SELECT, TABLE or VALUES -- `driver::is_select()` -- is
            // sent again, and it runs a second time: one that assigns a user
            // variable, calls a function that writes, or takes GET_LOCK()
            // does that twice. Anything else may have written -- MariaDB's
            // `INSERT ... RETURNING *`, committed under autocommit -- is not
            // run twice, and fails saying it ran; the client's own message
            // says to execute it again, which would do it twice.
            const auto refused = Failure::of(stmt_);
            const bool select  = driver::is_select(sql_);
            prepare_again(refused, "the server ran it",
                          select ? std::string_view{} : " -- do not run it again");
            if (!select) {
                raise_failure(refused,
                              "executing statement (the server ran it; its result changed "
                              "shape and was discarded -- do not run it again)");
            }
            if (!send()) {
                // Refused again, where the table changed once more between
                // the prepare and the send: that result is read off too,
                // before the failure is reported -- which may itself send a
                // statement on the connection. No third attempt.
                const auto again = Failure::of(stmt_);
                if (again.code == kNewStmtMetadata) {
                    prepare_again(again, "the server ran it twice", {});
                }
                raise_failure(again,
                              "executing statement again (the server ran it once already; "
                              "that result changed shape and was discarded)");
            }
        }
        executed_ = true;

        if (counts_ != nullptr) {
            note_counts(*counts_, handle_, mysql_stmt_affected_rows(stmt_), sql_);
        }

        // Read again on every run, not only the first. A CALL is described
        // only once it has run; and a statement run again after its tables
        // changed -- a column retyped, one added under `SELECT *` -- is
        // re-prepared by the server, which sends the result's new shape with
        // the execute. Kept from an earlier run, a DECIMAL that was an INT
        // read back as a truncated integer. The client keeps what it was
        // sent, so this is no round trip.
        read_metadata();

        // The client reads one bind for every column of the result, so a
        // vector any shorter would be read past its end. Not seen to happen:
        // both counts come from the one description. Should it, the result
        // is read off and dropped first, as a failed execute leaves it, so
        // the connection is not left busy with it.
        if (result_binds_.size() != mysql_stmt_field_count(stmt_)) {
            const auto returned = mysql_stmt_field_count(stmt_);
            abandon_result();
            throw query_error(
                detail::format("schemata: '{}' returned {} columns, and {} could be described",
                               sql_, returned, result_binds_.size()),
                dialect_, 0);
        }

        if (result_slots_.empty()) {
            // Nothing to read, but a procedure still has a final packet of its
            // own to send, and the connection is busy until it arrives.
            drain_results();
            finished();
            return;
        }

        // Variable-length columns are bound with a null buffer so the first
        // fetch reports their true length instead of silently truncating.
        // Fixed-width columns get their storage up front.
        for (std::size_t i = 0; i < result_slots_.size(); ++i) {
            auto& slot = result_slots_[i];
            auto& bind = result_binds_[i];

            bind.buffer_type = buffer_type_for(storage_[i]);
            bind.length      = &slot.length;
            set_is_null(bind, slot);
            set_error(bind, slot);

            switch (storage_[i]) {
                case Storage::integer:
                    bind.buffer        = &slot.integer;
                    bind.buffer_length = sizeof(slot.integer);
                    // Taken from the column's own flag rather than assumed.
                    // Fetching a BIGINT UNSIGNED into a buffer declared
                    // signed makes the client clamp anything above 2^63 to
                    // the signed maximum -- silently, and with the original
                    // value gone.
                    bind.is_unsigned = unsigned_[i] ? 1 : 0;
                    break;
                case Storage::real:
                    bind.buffer        = &slot.real;
                    bind.buffer_length = sizeof(slot.real);
                    break;
                case Storage::text:
                case Storage::bits:
                    bind.buffer        = nullptr;
                    bind.buffer_length = 0;
                    // A buffer kept across runs grows to the longest value
                    // the statement ever read. Past the cap it is given back
                    // here, so a cached statement that once read a large
                    // LONGBLOB does not hold that much on every connection
                    // for as long as it is kept.
                    if (slot.buffer.capacity() > kKeptBufferCap) {
                        std::vector<char>().swap(slot.buffer);
                    }
                    break;
            }
        }

        if (mysql_stmt_bind_result(stmt_, result_binds_.data()) != 0) {
            raise_stmt(stmt_, dialect_, "binding results");
        }

        // Buffer the whole result client-side. Without this the connection
        // stays busy until the result is drained, and any other statement on
        // it fails with "commands out of sync".
        if (mysql_stmt_store_result(stmt_) != 0) {
            raise_failure("storing result");
        }
        finished();
    }

    /// Bind the parameters and execute. False where the execute failed, with
    /// the error left on the statement.
    [[nodiscard]] bool send() {
        if (!param_binds_.empty() && mysql_stmt_bind_param(stmt_, param_binds_.data()) != 0) {
            raise_stmt(stmt_, dialect_, "binding parameters");
        }
        return mysql_stmt_execute(stmt_) == 0;
    }

    /// Close the statement and prepare its text on a new one.
    ///
    /// Closing reads the refused result off the connection, which is busy
    /// until it goes. Should the prepare fail, the statement is left with
    /// none, and refuses to run; the error raised says what the server did
    /// before the refusal -- `ran`, "the server ran it" or "... twice" --
    /// with `refused`'s message, and then `advice`, which for a statement
    /// that may have written says not to run it again.
    void prepare_again(const Failure& refused, std::string_view ran, std::string_view advice) {
        mysql_stmt_close(std::exchange(stmt_, nullptr));
        MYSQL_STMT* fresh = mysql_stmt_init(handle_);
        if (fresh == nullptr) {
            raise_conn(handle_, dialect_, "allocating statement");
        }
        if (mysql_stmt_prepare(fresh, sql_.data(), static_cast<unsigned long>(sql_.size())) !=
            0) {
            const auto failure = Failure::of(fresh);
            mysql_stmt_close(fresh);
            raise_failure(failure,
                          detail::format("preparing '{}' again, after {} and its result was "
                                         "refused for a changed shape ({}){}",
                                         sql_, ran, refused.message, advice));
        }
        stmt_ = fresh;
    }

    /// The statement ran to its last packet, so the status flags are the
    /// server's word -- including on whether this statement ended the
    /// transaction, which DDL's implicit commit shows right here.
    void finished() {
        status_->note_success();
        after_statement(*owner_, sql_);
    }

    /// Read the columns of the result set the statement has now, and size
    /// the result buffers to match; none, where it has none.
    ///
    /// Called at prepare, where an ordinary SELECT is already described, and
    /// again after every execute, which may have described it anew. Where
    /// every column's type and signedness are as they were, the buffers are
    /// kept, and with them the room the last run's rows grew, up to
    /// `kKeptBufferCap`; only a column's name is taken afresh.
    ///
    /// Afresh as the client describes it, which for a name is as it was
    /// prepared: while the number of columns holds, both clients take a
    /// column's new type from the execute but keep its old name, so a column
    /// renamed since the statement was prepared is named as it was.
    void read_metadata() {
        MYSQL_RES* meta = mysql_stmt_result_metadata(stmt_);
        if (meta == nullptr) {
            column_names_.clear();
            storage_.clear();
            unsigned_.clear();
            shape_.clear();
            result_slots_.clear();
            result_binds_.clear();
            return;
        }
        const unsigned count  = mysql_num_fields(meta);
        MYSQL_FIELD*   fields = mysql_fetch_fields(meta);

        bool same = shape_.size() == count;
        for (unsigned i = 0; same && i < count; ++i) {
            same = shape_[i] == FieldShape::of(fields[i]);
        }
        if (same) {
            for (unsigned i = 0; i < count; ++i) {
                const std::string_view name(fields[i].name, fields[i].name_length);
                if (column_names_[i] != name) {
                    column_names_[i].assign(name);
                }
            }
            mysql_free_result(meta);
            return;
        }

        column_names_.clear();
        storage_.clear();
        unsigned_.clear();
        shape_.clear();
        column_names_.reserve(count);
        storage_.reserve(count);
        unsigned_.reserve(count);
        shape_.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            column_names_.emplace_back(fields[i].name, fields[i].name_length);
            storage_.push_back(storage_for(fields[i].type));
            unsigned_.push_back((fields[i].flags & UNSIGNED_FLAG) != 0);
            shape_.push_back(FieldShape::of(fields[i]));
        }
        mysql_free_result(meta);

        result_slots_.clear();
        result_binds_.clear();
        result_slots_.resize(count);
        result_binds_.resize(count);
        std::memset(result_binds_.data(), 0, result_binds_.size() * sizeof(MYSQL_BIND));
    }

    /// Read the result an execute left unread off the connection, and the
    /// rest of a procedure's after it, as a failed execute leaves it: the
    /// connection free for its next statement, and this one ready to run
    /// again.
    void abandon_result() noexcept {
        // Freed first: a procedure's flag for more results arrives only with
        // the end of the result before it.
        mysql_stmt_free_result(stmt_);
        drain_results();
        executed_ = false;
    }

    /// Read past whatever the statement has still to send.
    ///
    /// A procedure sends one result set per SELECT it runs and then a final
    /// packet of its own. A Statement is one result set, so only the first is
    /// exposed -- but the rest have to be read off the wire regardless, or the
    /// next statement on this connection fails with "commands out of sync".
    ///
    /// Never throws: the destructor calls it too, and a connection that cannot
    /// be drained is reported by whatever asks it for something next.
    ///
    /// \returns whether there was anything to drain.
    bool drain_results() noexcept {
        if (!executed_) {
            return false;
        }
        bool drained = false;
        while (mysql_more_results(handle_) != 0) {
            drained = true;
            if (mysql_stmt_next_result(stmt_) != 0) {
                break;
            }
            mysql_stmt_free_result(stmt_);
        }
        return drained;
    }

    /// Drain, and where there was something to drain, check the transaction.
    ///
    /// The status flags that came with the first result set were the ones the
    /// procedure had partway through itself; the ones worth reading arrive
    /// with its last packet.
    void report_drained() {
        if (drain_results()) {
            status_->note_success();
            after_statement(*owner_, sql_);
        }
    }

    [[nodiscard]] bool fetch_row() {
        const int rc = mysql_stmt_fetch(stmt_);

        if (rc == MYSQL_NO_DATA) {
            return false;
        }
        // Truncation is expected here rather than exceptional: every
        // variable-length column was deliberately bound with no buffer so
        // that this first fetch would report its real length.
        if (rc != 0 && rc != MYSQL_DATA_TRUNCATED) {
            raise_stmt(stmt_, dialect_, "fetching row");
        }
        ++row_serial_;

        for (std::size_t i = 0; i < result_slots_.size(); ++i) {
            if (storage_[i] != Storage::text && storage_[i] != Storage::bits) {
                continue;
            }
            auto& slot = result_slots_[i];
            auto& bind = result_binds_[i];

            if (slot.is_null != 0 || slot.length == 0) {
                slot.buffer.clear();
                continue;
            }

            slot.buffer.resize(slot.length);
            bind.buffer        = slot.buffer.data();
            bind.buffer_length = slot.length;

            if (mysql_stmt_fetch_column(stmt_, &bind, static_cast<unsigned>(i), 0) != 0) {
                raise_stmt(stmt_, dialect_, detail::format("fetching column {}", i));
            }

            // Restore the no-buffer state so the next row re-reports its
            // own length rather than reusing this row's.
            bind.buffer        = nullptr;
            bind.buffer_length = 0;
        }

        return true;
    }

    /// The connection's handle, for the questions only it can answer -- which
    /// is whether more result sets are waiting.
    MYSQL*        handle_;
    MYSQL_STMT*   stmt_;
    Dialect       dialect_;
    RowCounts*    counts_;

    /// The connection this was prepared on, and how far its status flags can
    /// be trusted. Both outlive every statement prepared on the connection.
    driver::Connection* owner_  = nullptr;
    StatusFreshness*    status_ = nullptr;

    /// The statement text, so one that ends the transaction can be named.
    std::string sql_;

    bool executed_ = false;

    std::vector<Slot>        param_slots_;
    std::vector<MYSQL_BIND>  param_binds_;

    /// What the storage of one result column depends on: its type, and
    /// whether it is unsigned. A declared length is not among them -- a text
    /// column's buffer is sized by each row, not by its declaration.
    struct FieldShape {
        enum_field_types type        = MYSQL_TYPE_NULL;
        bool             is_unsigned = false;

        /// Bytes rather than text (`holds_bytes()`), which is all
        /// `cell_kind()` asks of the character set.
        bool bytes = false;

        [[nodiscard]] static FieldShape of(const MYSQL_FIELD& field) noexcept {
            return {field.type, (field.flags & UNSIGNED_FLAG) != 0, holds_bytes(field)};
        }
        [[nodiscard]] bool operator==(const FieldShape&) const noexcept = default;
    };

    /// The most room a result column's buffer keeps from one run to the
    /// next. 64 KiB holds any TEXT, and any VARCHAR a row has room for; a
    /// statement that reads longer values allocates for them afresh each run.
    static constexpr std::size_t kKeptBufferCap = std::size_t{64} * 1024;

    /// Whether each result column is an unsigned type, from its field flags.
    std::vector<bool>        unsigned_;
    std::vector<FieldShape>  shape_;
    std::vector<Slot>        result_slots_;
    std::vector<MYSQL_BIND>  result_binds_;
    std::vector<Storage>     storage_;
    std::vector<std::string> column_names_;

    /// A number column's text, for `get_text_view()`, and the row it was
    /// formatted for.
    struct Formatted {
        std::string   text;
        std::uint64_t row = 0;
    };

    /// One per column, sized the first time one is asked for.
    mutable std::vector<Formatted> formatted_;

    /// Counts the rows fetched, from 1, so a column formatted for one row is
    /// told from the same column of the next; 0 is no row at all.
    std::uint64_t row_serial_ = 0;
};

// ---------------------------------------------------------------------------
// Connection
// ---------------------------------------------------------------------------

class MySqlConnection final : public driver::Connection {
public:
    MySqlConnection(MYSQL* handle, std::string charset, std::vector<std::string> init_statements)
        : handle_(handle),
          dialect_(detect_dialect(handle)),
          charset_(std::move(charset)),
          init_statements_(std::move(init_statements)) {}

    /// Run the options' session statements, in order.
    ///
    /// A failure is a connection failure: the session is not the one the
    /// caller asked for, and handing it out anyway would have every later
    /// statement run under settings nobody chose.
    void initialise_session() {
        for (const auto& sql : init_statements_) {
            try {
                execute(sql);
            } catch (const database_error& e) {
                throw connection_error(
                    detail::format("schemata: the session statement '{}' failed, so the "
                                   "connection is not the one asked for: {}",
                                   sql, e.what()),
                    dialect_, e.native_code(), e.sqlstate());
            }
        }
    }

    ~MySqlConnection() override {
        clear_statement_cache();  // each closes through the handle
        mysql_close(handle_);
    }

    [[nodiscard]] Dialect dialect() const noexcept override { return dialect_; }

    [[nodiscard]] std::string server_version() const override {
        const char* info = mysql_get_server_info(handle_);
        return info ? info : "";
    }

    [[nodiscard]] std::unique_ptr<driver::Statement> prepare(std::string_view sql) override {
        MYSQL_STMT* stmt = mysql_stmt_init(handle_);
        if (stmt == nullptr) {
            raise_conn(handle_, dialect_, "allocating statement");
        }
        if (mysql_stmt_prepare(stmt, sql.data(), static_cast<unsigned long>(sql.size())) != 0) {
            // Capture the error before closing, which clears it.
            const auto code    = mysql_stmt_errno(stmt);
            const auto state   = std::string(mysql_stmt_sqlstate(stmt));
            const auto message = std::string(mysql_stmt_error(stmt));
            mysql_stmt_close(stmt);
            raise(dialect_, code, state, message, detail::format("preparing '{}'", sql));
        }
        return std::make_unique<MySqlStatement>(handle_, stmt, dialect_, &counts_, *this,
                                                &status_, std::string(sql));
    }

    /// The protocol's own bound: COM_STMT_PREPARE's reply counts parameters
    /// in two bytes, and both servers refuse a statement past it (1390).
    [[nodiscard]] std::size_t max_parameters() const override { return 65535; }

    void execute(std::string_view sql) override {
        before_statement();

        if (mysql_real_query(handle_, sql.data(), static_cast<unsigned long>(sql.size())) != 0) {
            // Captured first: finding out what became of the transaction may
            // cost a round trip, which would overwrite them.
            const auto        code    = mysql_errno(handle_);
            const std::string state   = mysql_sqlstate(handle_);
            const std::string message = mysql_error(handle_);

            status_.note_error();
            const auto note = after_failed_statement(failure_ending(code, sql));
            raise(dialect_, code, state, message, detail::format("executing '{}'", sql), note);
        }

        // Even a statement expected to return nothing must have its results
        // drained, or the connection stays busy and the *next* statement
        // fails with "commands out of sync" -- an error attributed to the
        // wrong statement entirely.
        //
        // A null result is ambiguous: it means either "this statement
        // returns no rows" or "the transfer failed". mysql_errno tells them
        // apart, and treating a failure as success would leave counts_
        // read from a connection in an undefined state.
        if (MYSQL_RES* result = mysql_store_result(handle_)) {
            mysql_free_result(result);
        } else if (mysql_errno(handle_) != 0) {
            status_.note_error();
            raise_conn(handle_, dialect_, detail::format("reading the result of '{}'", sql));
        }

        // Read the count before draining any further: mysql_next_result
        // moves on to the next statement's result and the count moves with
        // it, so asking afterwards reports the wrong statement's rows.
        note_counts(counts_, handle_, mysql_affected_rows(handle_), sql);

        while (mysql_more_results(handle_) != 0) {
            if (mysql_next_result(handle_) > 0) {
                status_.note_error();
                raise_conn(handle_, dialect_,
                           detail::format("reading the next result of '{}'", sql));
            }
            if (MYSQL_RES* result = mysql_store_result(handle_)) {
                mysql_free_result(result);
            } else if (mysql_errno(handle_) != 0) {
                status_.note_error();
                raise_conn(handle_, dialect_,
                           detail::format("reading the result of '{}'", sql));
            }
        }

        status_.note_success();
        after_statement(sql);
    }

    [[nodiscard]] std::int64_t affected_rows() const override { return counts_.affected; }

    [[nodiscard]] std::int64_t matched_rows() const override { return counts_.matched; }

    [[nodiscard]] std::optional<std::int64_t> warning_count() const override {
        return counts_.warnings;
    }

    [[nodiscard]] std::int64_t last_insert_id() const override {
        return static_cast<std::int64_t>(mysql_insert_id(handle_));
    }

    // -- transactions ----------------------------------------------------

    void do_begin() override { execute("START TRANSACTION"); }
    void do_commit() override { execute("COMMIT"); }
    void do_rollback() override { execute("ROLLBACK"); }

    /// Hand the session back as this driver opened it.
    ///
    /// `mysql_reset_connection` is the server's own "as if you had just
    /// connected": temporary tables, user variables, prepared statements,
    /// table locks and session variables -- `autocommit` among them -- all go,
    /// in one round trip, with no privilege required and without
    /// re-authenticating. What it does not restore is the character set, which
    /// is negotiated during the handshake rather than set by a statement, so
    /// that is applied again here; without it a connection that had been
    /// through the pool came back speaking the server's default.
    void do_reset_session() override {
        if (mysql_reset_connection(handle_) != 0) {
            status_.note_error();
            raise_conn(handle_, dialect_, "resetting the session");
        }
        if (!charset_.empty() && mysql_set_character_set(handle_, charset_.c_str()) != 0) {
            status_.note_error();
            raise_conn(handle_, dialect_, "restoring the character set");
        }
        // The reset's own OK packet is the last word on the status flags, and
        // what it says is that no transaction is open.
        status_.note_success();

        // Every session variable is back at the server's default, so the
        // settings the options asked for go on again. One failing leaves the
        // others it already ran in place, so the session is reset once more
        // before the error goes on: plainly the server's, rather than some of
        // what was asked for.
        try {
            initialise_session();
        } catch (...) {
            (void)mysql_reset_connection(handle_);
            throw;
        }
    }

    /// Read straight from the status flags the server sends with every OK
    /// and EOF packet.
    ///
    /// Both client libraries expose them, in different ways, and this file
    /// is compiled once for each: libmysqlclient keeps them in
    /// `MYSQL::server_status`, and MariaDB Connector/C hands them out through
    /// `mariadb_get_infov(MARIADB_CONNECTION_SERVER_STATUS)`. Nothing is
    /// inferred from error codes -- that is how a lock-wait timeout, which
    /// leaves the transaction open under the default configuration, came to
    /// be treated as having ended it -- and nothing is missed that the codes
    /// could not show, such as the implicit commit DDL performs, which comes
    /// back on the DDL's own OK packet.
    ///
    /// An error packet carries no flags, so after an error they still
    /// describe the statement before it. The first question after one costs
    /// a `DO 0` to get an OK packet that is current; a connection that cannot
    /// manage even that has lost its transaction along with everything else,
    /// and says it cannot tell.
    [[nodiscard]] std::optional<bool> server_in_transaction() const override {
        if (status_.stale) {
            status_.stale      = false;
            status_.unreadable = mysql_real_query(handle_, "DO 0", 4) != 0;
            if (!status_.unreadable) {
                if (MYSQL_RES* result = mysql_store_result(handle_)) {
                    mysql_free_result(result);
                }
            }
        }
        if (status_.unreadable) {
            return std::nullopt;
        }
        const auto status = server_status();
        if (!status) {
            return std::nullopt;
        }
        return (*status & SERVER_STATUS_IN_TRANS) != 0;
    }

    void savepoint(std::string_view name) override {
        detail::require_quotable(name, "the savepoint name");
        execute(detail::format("SAVEPOINT {}", quote_identifier(name, dialect_)));
    }

    void release_savepoint(std::string_view name) override {
        detail::require_quotable(name, "the savepoint name");
        execute(detail::format("RELEASE SAVEPOINT {}", quote_identifier(name, dialect_)));
    }

    void rollback_to(std::string_view name) override {
        detail::require_quotable(name, "the savepoint name");
        execute(detail::format("ROLLBACK TO SAVEPOINT {}", quote_identifier(name, dialect_)));
    }

    [[nodiscard]] bool is_alive() override {
        // This is what makes pooling correct rather than merely convenient:
        // the server closes idle connections after wait_timeout, eight hours
        // by default, and a pool that hands out a dead one is worse than no
        // pool at all.
        const bool alive = mysql_ping(handle_) == 0;
        if (alive) {
            status_.note_success();
        } else {
            status_.note_error();
        }
        return alive;
    }

private:
    [[nodiscard]] std::optional<unsigned int> server_status() const noexcept {
#if defined(SCHEMATA_FLAVOUR_MARIADB)
        unsigned int status = 0;
        if (mariadb_get_infov(handle_, MARIADB_CONNECTION_SERVER_STATUS, &status) != 0) {
            return std::nullopt;
        }
        return status;
#else
        return handle_->server_status;
#endif
    }

    MYSQL* handle_;

    /// How far the server's status flags can be trusted. Mutable because
    /// asking about the transaction after an error is what refreshes them.
    mutable StatusFreshness status_;

    Dialect   dialect_;
    RowCounts counts_;

    /// The character set the options asked for. Negotiated in the handshake
    /// rather than set by a statement, so a session reset loses it and it has
    /// to be applied again.
    std::string charset_;

    /// `MySqlOptions::init_statements`, run on every new session.
    std::vector<std::string> init_statements_;
};

/// What to report on a failure that happens before the server has spoken.
///
/// The dialect normally follows the server version (D5), but at connect time
/// there is no version to read. The archive's own flavour is the closest
/// honest answer, and it is right whenever the connection was pointed at the
/// matching server.
constexpr Dialect connect_time_dialect =
#if defined(SCHEMATA_FLAVOUR_MARIADB)
    Dialect::mariadb;
#else
    Dialect::mysql;
#endif

/// Refuse options this archive cannot honour, before anything is opened.
/// Whether a statement sets `completion_type`, in any case and however it is
/// spelled around the name.
///
/// Not a transaction statement by its keyword -- it is a SET like any other --
/// but it changes what every COMMIT does: CHAIN opens the next transaction
/// behind the connection's back, and RELEASE disconnects.
[[nodiscard]] bool sets_completion_type(std::string_view sql) {
    std::string folded(sql);
    for (char& ch : folded) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return driver::statement_kind(sql) == driver::StatementKind::other &&
           folded.find("COMPLETION_TYPE") != std::string::npos;
}

void guard_options(const MySqlOptions& options) {
    for (const auto& sql : options.init_statements) {
        if (driver::statement_kind(sql) == driver::StatementKind::transaction_control ||
            sets_completion_type(sql)) {
            throw connection_error(
                detail::format("schemata: the session statement '{}' opens, ends or changes "
                               "the handling of a transaction. The connection keeps count of "
                               "its transactions and would stop being right about them; begin "
                               "and end transactions through the connection instead.",
                               sql),
                connect_time_dialect, 0);
        }
    }
    if (options.ssl_cert.empty() != options.ssl_key.empty()) {
        throw connection_error(
            "schemata: MySqlOptions::ssl_cert and ssl_key go together; one without the "
            "other is not a client certificate",
            connect_time_dialect, 0);
    }
}

void set_timeout(MYSQL* handle, mysql_option option, unsigned int seconds) {
    if (seconds > 0) {
        mysql_options(handle, option, &seconds);
    }
}

/// Encryption, as far as each client library can be told it.
///
/// Oracle's client takes MySQL's modes directly. Connector/C has two switches
/// -- encrypt or fail, and check the certificate -- and since 3.4 checks the
/// certificate unless told not to, so `required` says so explicitly. It
/// encrypts only when asked to, and being given a CA or a certificate counts
/// as asking, so `disabled` gives it neither.
void set_ssl(MYSQL* handle, const MySqlOptions& options) {
#if defined(SCHEMATA_FLAVOUR_MARIADB)
    if (options.ssl_mode == SslMode::disabled) {
        return;
    }
#endif
    if (!options.ssl_ca.empty()) {
        mysql_options(handle, MYSQL_OPT_SSL_CA, options.ssl_ca.c_str());
    }
    if (!options.ssl_cert.empty()) {
        mysql_options(handle, MYSQL_OPT_SSL_CERT, options.ssl_cert.c_str());
        mysql_options(handle, MYSQL_OPT_SSL_KEY, options.ssl_key.c_str());
    }
    if (options.ssl_mode == SslMode::preferred) {
        return;  // the library's own default, whatever this version makes it
    }

#if defined(SCHEMATA_FLAVOUR_MARIADB)
    my_bool enforce = 1;
    my_bool verify  = options.ssl_mode == SslMode::required ? 0 : 1;
    mysql_options(handle, MYSQL_OPT_SSL_ENFORCE, &enforce);
    mysql_options(handle, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &verify);
#else
    unsigned int mode = SSL_MODE_PREFERRED;
    switch (options.ssl_mode) {
        case SslMode::preferred:       mode = SSL_MODE_PREFERRED; break;
        case SslMode::disabled:        mode = SSL_MODE_DISABLED; break;
        case SslMode::required:        mode = SSL_MODE_REQUIRED; break;
        case SslMode::verify_ca:       mode = SSL_MODE_VERIFY_CA; break;
        case SslMode::verify_identity: mode = SSL_MODE_VERIFY_IDENTITY; break;
    }
    mysql_options(handle, MYSQL_OPT_SSL_MODE, &mode);
#endif
}

[[nodiscard]] std::unique_ptr<driver::Connection> connect(MySqlOptions options) {
    guard_options(options);

    MYSQL* handle = mysql_init(nullptr);
    if (handle == nullptr) {
        throw connection_error("schemata: mysql_init failed (out of memory)",
                               connect_time_dialect, 0);
    }

    // Set before connecting: the character set is negotiated as part of the
    // handshake, so applying it afterwards would leave the first statements
    // running under the server default.
    if (!options.charset.empty()) {
        mysql_options(handle, MYSQL_SET_CHARSET_NAME, options.charset.c_str());
    }
    set_timeout(handle, MYSQL_OPT_CONNECT_TIMEOUT, options.connect_timeout_seconds);
    set_timeout(handle, MYSQL_OPT_READ_TIMEOUT, options.read_timeout_seconds);
    set_timeout(handle, MYSQL_OPT_WRITE_TIMEOUT, options.write_timeout_seconds);
    set_ssl(handle, options);

    const bool  use_socket = !options.socket.empty();
    const char* socket     = use_socket ? options.socket.c_str() : nullptr;
    const char* host       = use_socket ? nullptr : options.host.c_str();

    if (mysql_real_connect(handle,
                           host,
                           options.user.c_str(),
                           options.password.c_str(),
                           options.database.empty() ? nullptr : options.database.c_str(),
                           use_socket ? 0 : options.port,
                           socket,
                           options.found_rows ? CLIENT_FOUND_ROWS : 0UL) == nullptr) {
        const auto code    = mysql_errno(handle);
        const auto state   = std::string(mysql_sqlstate(handle));
        const auto message = std::string(mysql_error(handle));
        mysql_close(handle);
        // Name whichever endpoint was actually used, or the message points
        // at a host and port that were never contacted.
        const auto endpoint = options.socket.empty()
                                  ? detail::format("{}:{}", options.host, options.port)
                                  : detail::format("socket '{}'", options.socket);
        // Whatever the code, a connection that was never made is a
        // connection_error. raise() maps by code and would have called a
        // failed TLS handshake (2026) or an unknown auth plugin (2059) a
        // query_error, though no query was ever sent.
        throw connection_error(
            detail::format("schemata: connecting to {} as '{}': {} ({} {})", endpoint,
                           options.user, message, to_string(connect_time_dialect), code),
            connect_time_dialect, static_cast<int>(code), state);
    }

    auto connection = std::make_unique<MySqlConnection>(handle, options.charset,
                                                        std::move(options.init_statements));
    connection->initialise_session();
    return connection;
}

} // namespace

} // namespace schemata

// One MySQL-family archive per binary, enforced by the linker.
//
// Both flavours define this one symbol, so linking sch_mysql and sch_mariadb
// into the same executable is a duplicate-definition error that names the
// problem, rather than a build that succeeds and quietly binds every mysql_*
// call to whichever client library the linker happened to read first. CMake
// refuses the combination before it gets here (src/CMakeLists.txt); this is
// for a build that does not go through CMake.
//
// It lives in this file because this object is the one a program linking
// the archive always pulls in: it holds the factory.
extern "C" {
extern const char schemata_link_error_sch_mysql_and_sch_mariadb_cannot_share_a_binary;
const char schemata_link_error_sch_mysql_and_sch_mariadb_cannot_share_a_binary = 0;
}

namespace schemata {

#if defined(SCHEMATA_FLAVOUR_MARIADB)
std::unique_ptr<driver::Connection> mariadb(MariaDbOptions options) {
    return connect(std::move(options));
}
#else
std::unique_ptr<driver::Connection> mysql(MySqlOptions options) {
    return connect(std::move(options));
}
#endif

} // namespace schemata
