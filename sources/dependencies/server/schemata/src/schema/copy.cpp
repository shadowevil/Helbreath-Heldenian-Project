#include "copy.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>
#include <schemata/query/bulk.h>
#include <schemata/query/query.h>
#include <schemata/query/rows.h>

#include "core/format.h"
#include "query/named_table.h"

namespace schemata {
namespace {

/// Rows read from a table at a time, and written in one bulk call: what the
/// copy holds in memory at once, per table with a key it can page by.
constexpr std::size_t kPageRows = 2000;

/// The copy's sql_mode, and the same without STRICT_ALL_TABLES for the one
/// statement that writes a row holding an ENUM's error value.
constexpr std::string_view kStrictMode =
    "STRICT_ALL_TABLES,ALLOW_INVALID_DATES,NO_AUTO_VALUE_ON_ZERO,NO_ENGINE_SUBSTITUTION";
constexpr std::string_view kLaxMode =
    "ALLOW_INVALID_DATES,NO_AUTO_VALUE_ON_ZERO,NO_ENGINE_SUBSTITUTION";

/// One key column, as a page's keyset compares it.
struct KeyColumn {
    std::string name;

    /// Where the column is among those read.
    std::size_t at = 0;

    /// `CAST(? AS DECIMAL(p, s))` for a DECIMAL: a DECIMAL compared with a
    /// string is compared as a double, and two keys a double cannot tell apart
    /// would leave the second behind. Empty for every other type, bound as it
    /// was read.
    std::string placeholder = "?";
};

/// An ENUM column the copy writes, which may hold the ENUM's error value.
///
/// A non-strict insert of a value an ENUM does not list stores the error
/// value: '', index 0, no member of the list. A strict insert -- the copy's
/// own -- refuses '' for it, as 0 and every other spelling of it, on both
/// servers, so a row holding it is written on its own, non-strict for that
/// statement, and let through only where it draws one warning for each error
/// value in it and no more. A SET's '' is its empty set, which a strict insert
/// takes as it is.
struct EnumColumn {
    std::string name;
    std::size_t at = 0;  ///< Its place among the columns written.
};

/// One table to copy, as the catalog describes it.
struct TablePlan {
    std::string name;

    /// Whether InnoDB keeps it, and so reads it from the snapshot.
    bool innodb = false;

    /// The columns written: every column but a generated one, in order.
    std::vector<std::string> written;

    /// The columns read: `written`, then any key column that is generated.
    std::vector<std::string> read;

    /// The primary key, where every column of it is a type the keyset can
    /// compare as the index orders it, whole rather than a prefix; empty to
    /// read the table in one go.
    std::vector<KeyColumn> keys;

    /// The ENUM columns written. Each is read a second time, after the
    /// columns in `read`, as whether its index is 0: the error value's. As
    /// `e + 0 = 0`, which both servers answer as an integer, where MySQL
    /// answers `e + 0` itself as a double.
    std::vector<EnumColumn> enums;
};

/// The column types a page's keyset compares exactly as the primary key
/// orders them. An ENUM or SET orders by its index and compares as text, and
/// a TEXT or BLOB key is a prefix; a table keyed on one is read in one go.
/// MariaDB's UUID, INET4 and INET6 order by their own rules -- a UUID not as
/// its text sorts -- and a string bound against one is converted to the type
/// and compared by the same rules, so the keyset and the index agree.
[[nodiscard]] bool pages_by(std::string_view type) {
    static constexpr std::string_view types[] = {
        "tinyint", "smallint", "mediumint", "int",       "bigint", "decimal", "float",
        "double",  "bit",      "char",      "varchar",   "binary", "varbinary", "date",
        "datetime", "timestamp", "time",    "year",      "uuid",   "inet4",   "inet6"};
    return std::find(std::begin(types), std::end(types), type) != std::end(types);
}

/// Whether the copy takes a table this engine keeps. Each is one whose
/// `CREATE TABLE ... LIKE` is a table of its own that holds what is inserted
/// into it, and every engine not listed is refused -- RocksDB, TokuDB, S3 and
/// ColumnStore as well, and an engine the catalog does not name. Not MERGE,
/// whose copy keeps the union of the source's own tables and would write the
/// copy's rows into them; not FEDERATED, CONNECT or SPIDER, which keep their
/// rows elsewhere; not BLACKHOLE, which keeps none.
[[nodiscard]] bool copies_engine(std::string_view engine) {
    static constexpr std::string_view engines[] = {"innodb", "myisam", "aria", "memory",
                                                   "archive"};
    return std::find(std::begin(engines), std::end(engines), engine) != std::end(engines);
}

[[nodiscard]] std::string lowered(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

/// Every base table of `from`, with what the copy needs of each. Refuses a
/// MariaDB system-versioned table, whose history no insert can write.
[[nodiscard]] std::vector<TablePlan> plan_tables(driver::Connection& connection,
                                                 std::string_view    from) {
    std::vector<TablePlan> plans;
    {
        auto stmt = connection.prepare(
            "SELECT TABLE_NAME, TABLE_TYPE, IFNULL(ENGINE, '') FROM information_schema.TABLES "
            "WHERE TABLE_SCHEMA = ? ORDER BY TABLE_NAME");
        stmt->bind(0, from);
        while (stmt->step()) {
            const auto type = stmt->get_string(1);
            if (type == "SYSTEM VERSIONED") {
                throw schema_error(detail::format(
                    "schemata: '{}.{}' is system-versioned, and a copy made by inserting its "
                    "rows cannot carry its history: the server writes the row start and end "
                    "itself. Copy it with the server's own tools.",
                    from, stmt->get_string(0)));
            }
            if (type != "BASE TABLE") {
                continue;  // a view, or a MariaDB sequence: no rows of its own to copy
            }
            const auto engine = stmt->get_string(2);
            if (!copies_engine(lowered(engine))) {
                throw schema_error(detail::format(
                    "schemata: '{}.{}' is kept by {}, and the copy takes InnoDB, MyISAM, "
                    "Aria, MEMORY and ARCHIVE tables only, refusing every other engine: "
                    "each of those five is one whose CREATE TABLE ... LIKE is a table of "
                    "its own that holds what is inserted into it. A MERGE table's copy "
                    "writes into the source's own tables, a FEDERATED, CONNECT or SPIDER "
                    "one into storage elsewhere, and a BLACKHOLE one keeps nothing. "
                    "Nothing was created.",
                    from, stmt->get_string(0),
                    engine.empty() ? std::string("an unknown engine")
                                   : detail::format("the {} engine", engine)));
            }
            TablePlan plan;
            plan.name   = stmt->get_string(0);
            plan.innodb = lowered(engine) == "innodb";
            plans.push_back(std::move(plan));
        }
    }

    for (auto& plan : plans) {
        struct Column {
            std::string name;
            std::string type;
            bool        generated = false;
            int         precision = 0;
            int         scale     = 0;
        };
        std::vector<Column> columns;
        {
            // A generated column has an expression: the server fills it, and
            // refuses a value for it. MySQL reports '' where there is none,
            // MariaDB NULL. EXTRA is not asked: MySQL says DEFAULT_GENERATED
            // there of a column whose default is an expression, which is a
            // column like any other.
            auto stmt = connection.prepare(
                "SELECT COLUMN_NAME, DATA_TYPE, "
                "IFNULL(GENERATION_EXPRESSION, '') <> '', "
                "IFNULL(NUMERIC_PRECISION, 0), IFNULL(NUMERIC_SCALE, 0) "
                "FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = ? AND TABLE_NAME = ? "
                "ORDER BY ORDINAL_POSITION");
            stmt->bind(0, from);
            stmt->bind(1, std::string_view{plan.name});
            while (stmt->step()) {
                Column column;
                column.name      = stmt->get_string(0);
                column.type      = lowered(stmt->get_string(1));
                column.generated = stmt->get_int64(2) != 0;
                column.precision = static_cast<int>(stmt->get_int64(3));
                column.scale     = static_cast<int>(stmt->get_int64(4));
                columns.push_back(std::move(column));
            }
        }
        for (const auto& column : columns) {
            if (!column.generated) {
                if (column.type == "enum") {
                    plan.enums.push_back(EnumColumn{column.name, plan.written.size()});
                }
                plan.written.push_back(column.name);
            }
        }
        plan.read = plan.written;

        // A key over a prefix of a column is no order of the column itself:
        // paged by the whole column, each page would sort what is left rather
        // than read the index. Such a table is read in one go.
        std::vector<std::string> key;
        {
            auto stmt = connection.prepare(
                "SELECT COLUMN_NAME, SUB_PART IS NOT NULL FROM information_schema.STATISTICS "
                "WHERE TABLE_SCHEMA = ? AND TABLE_NAME = ? AND INDEX_NAME = 'PRIMARY' "
                "ORDER BY SEQ_IN_INDEX");
            stmt->bind(0, from);
            stmt->bind(1, std::string_view{plan.name});
            bool prefix = false;
            while (stmt->step()) {
                key.push_back(stmt->get_string(0));
                prefix = prefix || stmt->get_int64(1) != 0;
            }
            if (prefix) {
                key.clear();
            }
        }
        std::vector<KeyColumn> keys;
        for (const auto& name : key) {
            const auto wanted = lowered(name);
            const auto same   = [&](const Column& c) { return lowered(c.name) == wanted; };
            const auto found  = std::find_if(columns.begin(), columns.end(), same);
            if (found == columns.end() || !pages_by(found->type)) {
                keys.clear();
                break;
            }
            KeyColumn column;
            column.name = found->name;
            if (found->type == "decimal") {
                column.placeholder = detail::format("CAST(? AS DECIMAL({}, {}))",
                                                    found->precision, found->scale);
            }
            const auto read = std::find(plan.read.begin(), plan.read.end(), found->name);
            if (read == plan.read.end()) {
                plan.read.push_back(found->name);
                column.at = plan.read.size() - 1;
            } else {
                column.at = static_cast<std::size_t>(read - plan.read.begin());
            }
            keys.push_back(std::move(column));
        }
        // A generated key column read for the keyset only is no use without
        // the key; read what is written, and nothing besides.
        if (keys.empty()) {
            plan.read = plan.written;
        }
        plan.keys = std::move(keys);
    }
    return plans;
}

/// `SELECT` of the columns read, from `from`, and for a keyed table ordered
/// by the key and paged -- `after` adds the keyset, the rows past the last one
/// read.
[[nodiscard]] std::string page_sql(const TablePlan& plan, std::string_view from, bool after) {
    const auto dialect = Dialect::mysql;  // backticks: the same on MariaDB
    std::string sql    = "SELECT ";
    for (std::size_t i = 0; i < plan.read.size(); ++i) {
        sql += i == 0 ? "" : ", ";
        sql += quote_identifier(plan.read[i], dialect);
    }
    for (const auto& column : plan.enums) {
        sql += detail::format(", {} + 0 = 0", quote_identifier(column.name, dialect));
    }
    sql += " FROM ";
    sql += detail::qualified_table(from, plan.name, dialect);
    if (plan.keys.empty()) {
        return sql;
    }
    if (after) {
        // (k1 > ?) OR (k1 = ? AND k2 > ?) OR ...: a range of the primary key
        // on both servers, where a row constructor is one only on MySQL.
        sql += " WHERE ";
        for (std::size_t i = 0; i < plan.keys.size(); ++i) {
            sql += i == 0 ? "(" : " OR (";
            for (std::size_t j = 0; j < i; ++j) {
                sql += detail::format("{} = {} AND ",
                                      quote_identifier(plan.keys[j].name, dialect),
                                      plan.keys[j].placeholder);
            }
            sql += detail::format("{} > {})", quote_identifier(plan.keys[i].name, dialect),
                                  plan.keys[i].placeholder);
        }
    }
    for (std::size_t i = 0; i < plan.keys.size(); ++i) {
        sql += i == 0 ? " ORDER BY " : ", ";
        sql += quote_identifier(plan.keys[i].name, dialect);
    }
    sql += detail::format(" LIMIT {}", kPageRows);
    return sql;
}

/// The values `page_sql(..., true)` binds, from the last row read.
[[nodiscard]] std::vector<Value> keyset(const TablePlan&         plan,
                                        const std::vector<Value>& last) {
    std::vector<Value> params;
    for (std::size_t i = 0; i < plan.keys.size(); ++i) {
        for (std::size_t j = 0; j <= i; ++j) {
            params.push_back(last.at(plan.keys[j].at));
        }
    }
    return params;
}

/// The ENUM columns of `row`, as read, that hold the error value.
[[nodiscard]] std::vector<const EnumColumn*> error_values(const TablePlan&         plan,
                                                        const std::vector<Value>& row) {
    std::vector<const EnumColumn*> out;
    for (std::size_t i = 0; i < plan.enums.size(); ++i) {
        const auto& storage = row.at(plan.read.size() + i).storage();
        const auto* sign    = std::get_if<std::int64_t>(&storage);
        const auto* bare    = std::get_if<std::uint64_t>(&storage);
        if ((sign != nullptr && *sign != 0) || (bare != nullptr && *bare != 0)) {
            out.push_back(&plan.enums[i]);
        }
    }
    return out;
}

/// Write one row holding an ENUM's error value in each of `columns`: one
/// statement, non-strict for itself alone -- MySQL's SET_VAR hint, MariaDB's
/// SET STATEMENT -- and then the number of warnings it drew. Each of those
/// columns is bound as the integer 0, the error value's index, and draws one
/// warning, 1265: as '' it would be a member where the ENUM lists one --
/// `ENUM('', 'q')` stores '' as index 1, with no warning. One warning more is
/// a value the strict copy would have refused, and fails the copy as the
/// strict insert would have. The count is `Connection::warning_count()`,
/// whole past `max_error_count`, which bounds only what SHOW WARNINGS lists.
void write_error_values(driver::Connection& connection, const TablePlan& plan,
                        std::string_view from, std::string_view to,
                        const std::vector<Value>&             row,
                        const std::vector<const EnumColumn*>& columns) {
    const Dialect dialect = connection.dialect();
    std::string   insert =
        dialect == Dialect::mariadb
            ? detail::format("SET STATEMENT sql_mode = '{}' FOR INSERT INTO ", kLaxMode)
            : detail::format("INSERT /*+ SET_VAR(sql_mode = '{}') */ INTO ", kLaxMode);
    insert += detail::qualified_table(to, plan.name, dialect);
    for (std::size_t i = 0; i < plan.written.size(); ++i) {
        insert += i == 0 ? " (" : ", ";
        insert += quote_identifier(plan.written[i], dialect);
    }
    insert += ") VALUES (";
    for (std::size_t i = 0; i < plan.written.size(); ++i) {
        insert += i == 0 ? "?" : ", ?";
    }
    insert += ")";

    std::vector<Value> values(row.begin(),
                              row.begin() + static_cast<std::ptrdiff_t>(plan.written.size()));
    for (const auto* column : columns) {
        values.at(column->at) = Value(std::int64_t{0});
    }
    auto stmt = connection.prepare_cached(insert);
    bind_params(*stmt, values);
    (void)stmt->step();
    const auto warnings = connection.warning_count();
    if (!warnings) {
        throw schema_error(detail::format(
            "schemata: a row of '{}.{}' holds an ENUM's error value, which only a statement "
            "without strict mode writes, and the copy counts that statement's warnings to "
            "know nothing else in the row was changed -- but the driver reports no warning "
            "count (Connection::warning_count()). Nothing was kept.",
            from, plan.name));
    }
    const auto drew     = *warnings;
    const auto expected = static_cast<std::int64_t>(columns.size());
    if (drew != expected) {
        throw schema_error(detail::format(
            "schemata: a row of '{}.{}' holds an ENUM's error value -- '', index 0, which a "
            "non-strict insert of a value the ENUM does not list stores -- in {}. No strict "
            "insert takes that value, and the statement that wrote the row without strict "
            "mode drew {} warning(s) where the error values account for {}: something "
            "else in the row was not taken as it was. Nothing was kept.",
            from, plan.name,
            columns.size() == 1 ? detail::format("'{}'", columns.front()->name)
                                : detail::format("{} columns", columns.size()),
            drew, expected));
    }
}

/// Copy one table's rows. \returns the rows written.
std::int64_t copy_rows(driver::Connection& connection, const TablePlan& plan,
                       std::string_view from, std::string_view to) {
    BulkOptions into;
    into.schema = std::string(to);

    const auto width   = plan.written.size();
    const auto columns = plan.read.size() + plan.enums.size();
    const auto read_of = [&](const driver::Statement& stmt) {
        std::vector<Value> row;
        row.reserve(columns);
        for (std::size_t i = 0; i < columns; ++i) {
            row.push_back(detail::natural_value(stmt, static_cast<int>(i)));
        }
        return row;
    };
    const auto write = [&](std::vector<std::vector<Value>>& rows) {
        if (rows.empty()) {
            return;
        }
        if (columns != width) {
            for (auto& row : rows) {
                row.resize(width);
            }
        }
        (void)insert_rows(connection, plan.name, plan.written, rows, into);
        rows.clear();
    };
    const auto flush = [&](std::vector<std::vector<Value>>& rows) {
        const auto written = static_cast<std::int64_t>(rows.size());
        if (plan.enums.empty()) {
            write(rows);
            return written;
        }
        // In order: the rows before one holding an error value in one strict
        // statement, as every other table's are written, then that row alone.
        std::vector<std::vector<Value>> run;
        for (auto& row : rows) {
            const auto errors = error_values(plan, row);
            if (errors.empty()) {
                run.push_back(std::move(row));
                continue;
            }
            write(run);
            write_error_values(connection, plan, from, to, row, errors);
        }
        write(run);
        rows.clear();
        return written;
    };

    std::int64_t                    total = 0;
    std::vector<std::vector<Value>> rows;
    rows.reserve(kPageRows);

    if (plan.keys.empty()) {
        // No key to page by: one read, the rows written a page at a time as
        // they are stepped through. The MySQL family has the whole result in
        // the client by the first step, so the writes can go between.
        auto stmt = connection.prepare_cached(page_sql(plan, from, false));
        while (stmt->step()) {
            rows.push_back(read_of(*stmt));
            if (rows.size() == kPageRows) {
                total += flush(rows);
            }
        }
        return total + flush(rows);
    }

    const auto         first = page_sql(plan, from, false);
    const auto         next  = page_sql(plan, from, true);
    std::vector<Value> last;
    for (bool paging = false;; paging = true) {
        {
            auto stmt = connection.prepare_cached(paging ? next : first);
            if (paging) {
                bind_params(*stmt, keyset(plan, last));
            }
            while (stmt->step()) {
                rows.push_back(read_of(*stmt));
            }
        }
        const bool full = rows.size() == kPageRows;
        if (const auto& hook = detail::copy_page_hook()) {
            hook(plan.name, rows.size());
        }
        if (rows.empty()) {
            break;
        }
        last = rows.back();
        total += flush(rows);
        if (!full) {
            break;
        }
    }
    return total;
}

/// Set session variables for the length of the copy, and put back what they
/// were on every way out.
class SessionSettings {
public:
    explicit SessionSettings(driver::Connection& connection) : connection_(connection) {
        auto stmt = connection.prepare("SELECT @@SESSION.sql_mode, @@SESSION.time_zone");
        if (stmt->step()) {
            sql_mode_  = stmt->get_string(0);
            time_zone_ = stmt->get_string(1);
        }
        // STRICT_ALL_TABLES: a value the copy cannot hold as it was -- text
        // the connection's character set cannot carry, say -- fails the copy
        // rather than be truncated into it, on every engine, not only a
        // transactional one. An ENUM's error value, which no strict insert
        // takes, is written by write_error_values(), and only it. Without
        // NO_ZERO_DATE and NO_ZERO_IN_DATE, and with ALLOW_INVALID_DATES, a
        // date an older mode let in -- a zero date, a zero month or day,
        // February 31st -- is copied as it is, strict or not.
        // NO_AUTO_VALUE_ON_ZERO: a key of 0 is copied as 0, not given a new
        // value. UTC: a TIMESTAMP is read and written as UTC text, so the hour
        // a clock change repeats is not written back as the other one.
        connection.execute(
            detail::format("SET SESSION sql_mode = '{}', time_zone = '+00:00'", kStrictMode));
        set_ = true;
    }

    ~SessionSettings() {
        if (!set_) {
            return;
        }
        try {
            auto stmt = connection_.prepare("SET SESSION sql_mode = ?, time_zone = ?");
            stmt->bind(0, std::string_view{sql_mode_});
            stmt->bind(1, std::string_view{time_zone_});
            (void)stmt->step();
            // Nothing prepared under the copy's settings is kept after it.
            connection_.clear_statement_cache();
        } catch (...) {
            // The copy's own failure, if there is one, is what matters.
        }
    }

    SessionSettings(const SessionSettings&)            = delete;
    SessionSettings& operator=(const SessionSettings&) = delete;

private:
    driver::Connection& connection_;
    std::string         sql_mode_;
    std::string         time_zone_;
    bool                set_ = false;
};

} // namespace

namespace detail {

std::function<void(std::string_view table)>& copy_schema_hook() {
    static std::function<void(std::string_view)> hook;
    return hook;
}

std::function<void(std::string_view table, std::size_t rows)>& copy_page_hook() {
    static std::function<void(std::string_view, std::size_t)> hook;
    return hook;
}

CopySchemaResult copy_schema_rows(driver::Connection& connection, std::string_view from,
                                  std::string_view to) {
    const auto plans = plan_tables(connection, from);

    std::string charset   = "utf8mb4";
    std::string collation = "";
    {
        auto stmt = connection.prepare(
            "SELECT DEFAULT_CHARACTER_SET_NAME, DEFAULT_COLLATION_NAME "
            "FROM information_schema.SCHEMATA WHERE SCHEMA_NAME = ?");
        stmt->bind(0, from);
        if (stmt->step()) {
            charset   = stmt->get_string(0);
            collation = stmt->get_string(1);
        }
    }

    const Dialect dialect = connection.dialect();
    const auto    target  = quote_identifier(to, dialect);
    // Not IF NOT EXISTS: a schema of this name made since the caller looked
    // is somebody else's, and is neither written into nor dropped below.
    connection.execute(detail::format(
        "CREATE DATABASE {} CHARACTER SET {}{}", target, charset,
        collation.empty() ? std::string{} : detail::format(" COLLATE {}", collation)));

    CopySchemaResult result;
    try {
        // The shells first: CREATE TABLE commits implicitly, and would end
        // the snapshot's transaction.
        for (const auto& plan : plans) {
            connection.execute(detail::format("CREATE TABLE {} LIKE {}",
                                              qualified_table(to, plan.name, dialect),
                                              qualified_table(from, plan.name, dialect)));
        }

        const SessionSettings settings(connection);

        // REPEATABLE READ whatever the session's own level, for the next
        // transaction only: under READ COMMITTED each read would take a
        // snapshot of its own, and under SERIALIZABLE a plain SELECT is a
        // locking one.
        connection.execute("SET TRANSACTION ISOLATION LEVEL REPEATABLE READ");
        connection.begin();
        try {
            // A consistent read opens the transaction's snapshot, and every
            // table is read from it. Taken now rather than at the first
            // table's first page, so that every table's rows are as they were
            // at this moment. A plain SELECT under REPEATABLE READ takes no
            // lock: writers on the live tables go on, and their rows are not
            // in the copy.
            const auto innodb = std::find_if(plans.begin(), plans.end(),
                                             [](const TablePlan& p) { return p.innodb; });
            if (innodb != plans.end()) {
                auto stmt = connection.prepare(detail::format(
                    "SELECT 1 FROM {} LIMIT 1", qualified_table(from, innodb->name, dialect)));
                while (stmt->step()) {
                }
            }
            for (const auto& plan : plans) {
                result.rows += copy_rows(connection, plan, from, to);
                ++result.tables;
                if (const auto& hook = copy_schema_hook()) {
                    hook(plan.name);
                }
            }
            connection.commit();
        } catch (...) {
            try {
                connection.rollback();
            } catch (...) {
                // The failure that brought us here is the one worth reporting.
            }
            throw;
        }
    } catch (...) {
        try {
            connection.execute(detail::format("DROP DATABASE {}", target));
        } catch (...) {
            // Likewise.
        }
        throw;
    }
    return result;
}

} // namespace detail

namespace {

/// The name as the server keeps it -- lowered where it folds names -- or
/// nothing where it has no schema by that name.
[[nodiscard]] std::optional<std::string> stored_schema_name(driver::Connection& connection,
                                                            std::string_view    name) {
    auto stmt = connection.prepare(
        "SELECT SCHEMA_NAME, @@lower_case_table_names FROM information_schema.SCHEMATA "
        "WHERE SCHEMA_NAME = ?");
    stmt->bind(0, name);
    while (stmt->step()) {
        auto       stored = stmt->get_string(0);
        const bool folds  = stmt->is_null(1) || stmt->get_int64(1) != 0;
        if (folds ? lowered(stored) == lowered(std::string(name)) : stored == name) {
            return stored;
        }
    }
    return std::nullopt;
}

} // namespace

CopySchemaResult copy_schema(driver::Connection& connection, std::string_view from,
                             std::string_view to) {
    const auto dialect = connection.dialect();
    if (!is_mysql_family(dialect)) {
        throw schema_error(
            "schemata: copy_schema() is for MySQL and MariaDB. A SQLite database is one file: "
            "copy it whole with SQLite's online backup API (sqlite3_backup_init()), or with "
            "VACUUM INTO 'file', each a consistent copy made while the database stays open.");
    }
    if (connection.in_transaction()) {
        throw schema_error(
            "schemata: copy_schema() cannot run inside a transaction you opened. It creates "
            "the new schema and its tables, and on MySQL and MariaDB that DDL commits "
            "implicitly, ending your transaction without saying so. Finish the transaction "
            "first.");
    }
    for (const auto name : {from, to}) {
        if (const auto bad = identifier_problem(name, dialect)) {
            throw schema_error(detail::format("schemata: copy_schema(): schema '{}': {}",
                                              detail::before_nul(name), *bad));
        }
    }
    const auto source = stored_schema_name(connection, from);
    if (!source) {
        throw schema_error(detail::format(
            "schemata: copy_schema(): the server has no schema '{}' to copy", from));
    }
    if (stored_schema_name(connection, to)) {
        throw schema_error(detail::format(
            "schemata: copy_schema(): a schema '{}' is already there. The copy makes a new "
            "schema and writes into nothing that exists: drop it, or name another.",
            to));
    }
    return detail::copy_schema_rows(connection, *source, to);
}

} // namespace schemata
