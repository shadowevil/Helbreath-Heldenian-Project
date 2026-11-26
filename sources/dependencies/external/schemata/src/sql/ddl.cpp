#include <schemata/sql/ddl.h>

#include <format>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>

#include "core/format.h"
#include "sql/tokens.h"

namespace schemata {
namespace {

[[nodiscard]] std::string quote(std::string_view name, Dialect d) {
    return quote_identifier(name, d);
}

/// Comma-joined, quoted identifier list.
[[nodiscard]] std::string quote_list(const std::vector<std::string>& names, Dialect d) {
    std::string out;
    for (const auto& n : names) {
        if (!out.empty()) {
            out += ", ";
        }
        out += quote(n, d);
    }
    return out;
}

/// The table a foreign key references, qualified by its schema when it has one.
///
/// Each part quoted on its own. Quoted whole, `world.items` is one identifier
/// with a dot in it -- a table nobody has.
///
/// The schema is whatever the key carries. `diff_schema` binds a model's alias
/// to the server's name for it before any of this is built, so what reaches
/// here there is the name.
[[nodiscard]] std::string referenced_table_sql(const ForeignKey& fk, Dialect d) {
    if (fk.referenced_schema.empty()) {
        return quote(fk.referenced_table, d);
    }
    return detail::format("{}.{}", quote(fk.referenced_schema, d),
                          quote(fk.referenced_table, d));
}

/// Every index a table declares: first the unique ones a column marked
/// `unique()` implies, then the ones declared on the table.
[[nodiscard]] std::vector<Index> declared_indexes(const Table& table) {
    std::vector<Index> indexes;
    for (const auto& column : table.columns) {
        if (column.unique) {
            indexes.push_back(Index{implicit_unique_index_name(table.name, column.name),
                                    {column.name},
                                    true});
        }
    }
    indexes.insert(indexes.end(), table.indexes.begin(), table.indexes.end());
    return indexes;
}

} // namespace

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------

/// The current-time default, recognised whichever way it was written.
///
/// Defaults are otherwise emitted verbatim, because a default is schema and
/// the library has no business rewriting SQL it was handed. This one is the
/// exception, and it earns it: "now" is the default that nearly every real
/// schema uses, and the three engines spell it three ways. MariaDB reports
/// `current_timestamp()`, MySQL reports `CURRENT_TIMESTAMP`, SQLite accepts
/// only the bare keyword and fails on the parentheses -- so a model
/// scaffolded from one engine would not apply to another over punctuation.
///
/// Returns the fractional-second digits when the spelling carried any, so
/// `current_timestamp(3)` keeps its 3 where an engine can use it.
struct CurrentTimeDefault {
    bool               recognised = false;
    std::optional<int> digits;
};

[[nodiscard]] CurrentTimeDefault current_time_default(std::string_view sql) {
    // Trim, then upper-case the ASCII letters. Not std::toupper, for the
    // locale reason given in the reader: a library cannot control the global
    // C locale its caller set.
    while (!sql.empty() && (sql.front() == ' ' || sql.front() == '\t')) {
        sql.remove_prefix(1);
    }
    while (!sql.empty() && (sql.back() == ' ' || sql.back() == '\t')) {
        sql.remove_suffix(1);
    }

    std::string upper;
    upper.reserve(sql.size());
    for (const char c : sql) {
        upper += (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    }

    for (const std::string_view name : {"CURRENT_TIMESTAMP", "NOW", "LOCALTIME",
                                        "LOCALTIMESTAMP"}) {
        if (!upper.starts_with(name)) {
            continue;
        }

        auto rest = std::string_view{upper}.substr(name.size());
        if (rest.empty()) {
            return {true, std::nullopt};
        }
        if (rest.front() != '(' || rest.back() != ')') {
            continue;  // something else that merely starts the same way
        }

        rest.remove_prefix(1);
        rest.remove_suffix(1);
        if (rest.empty()) {
            return {true, std::nullopt};
        }

        int digits = 0;
        for (const char c : rest) {
            if (c < '0' || c > '9') {
                return {false, std::nullopt};
            }
            digits = digits * 10 + (c - '0');
        }
        return {true, digits};
    }

    return {false, std::nullopt};
}

/// A column default, in the spelling this dialect accepts.
[[nodiscard]] std::string default_value_sql(const Column& column, Dialect dialect) {
    const auto now = current_time_default(*column.default_sql);
    if (!now.recognised) {
        return *column.default_sql;
    }

    if (!is_mysql_family(dialect)) {
        // SQLite's CURRENT_TIMESTAMP is UTC to the second, in exactly the
        // format the value layer reads back. No parentheses: it is a keyword
        // there, not a function, and the parenthesised form is a syntax
        // error.
        return "CURRENT_TIMESTAMP";
    }

    // The digits have to match the column's own, or the server reports the
    // default back differently from the way it was written.
    const auto digits = now.digits ? now.digits : column.precision;
    return digits ? detail::format("CURRENT_TIMESTAMP({})", *digits)
                  : "CURRENT_TIMESTAMP";
}

/// One value of an enumeration, as a SQL string literal.
///
/// `Model::validate` has already refused a value carrying a quote or a
/// backslash, which is what keeps this from needing to know how each engine
/// escapes -- and they do not agree: MySQL treats a backslash as an escape
/// character by default and SQLite does not, so the same literal would mean
/// two different things.
[[nodiscard]] std::string enum_literal(std::string_view value) {
    return detail::format("'{}'", value);
}

/// The comma-separated literals inside an `ENUM(...)` or an `IN (...)`.
[[nodiscard]] std::string enum_values_sql(const std::vector<std::string>& values) {
    std::string out;
    for (const auto& value : values) {
        if (!out.empty()) {
            out += ',';
        }
        out += enum_literal(value);
    }
    return out;
}

/// The longest of a set of values, which is what a SQLite enumeration needs
/// to declare as its length.
[[nodiscard]] int longest_value(const std::vector<std::string>& values) {
    std::size_t longest = 1;
    for (const auto& value : values) {
        longest = std::max(longest, value.size());
    }
    return static_cast<int>(longest);
}

/// The narrowest MySQL text type that holds `max_length` characters.
///
/// A declared length is a promise about content, not a choice of type: the
/// caller says how long a value can be and the engine picks somewhere to put
/// it. Above `max_varchar_length` a VARCHAR is simply not available, so the
/// TEXT family takes over -- which is also what makes a scaffolded LONGTEXT
/// render back as LONGTEXT instead of truncating to 64KB.
[[nodiscard]] std::string mysql_text_sql(const Column& column) {
    if (!column.max_length) {
        return "TEXT";
    }

    // CHAR(n) stops at `max_fixed_length`. validate() refuses a longer fixed
    // length; a diff reached without it gets the varying type rather than a
    // statement the server refuses, and compares it as one.
    const int length = *column.max_length;
    if (length <= max_varchar_length) {
        return detail::format("{}({})",
                              column.fixed_length && length <= max_fixed_length ? "CHAR"
                                                                             : "VARCHAR",
                              length);
    }
    if (length <= max_text_length) {
        return "TEXT";
    }
    if (length <= max_mediumtext_length) {
        return "MEDIUMTEXT";
    }
    return "LONGTEXT";
    // TINYTEXT is deliberately never emitted. Anything short enough for it is
    // short enough for a VARCHAR, which is cheaper to index and can carry a
    // default; the reader still recognises one, because a scaffolded schema
    // may well contain some.
}

/// The same, for binary data.
///
/// The cut-over is at the same place and for the same reason -- a row is
/// 65535 bytes whatever is in it -- but a byte is a byte, so the limit is the
/// length itself rather than a quarter of it: `max_varbinary_length` is
/// `max_varchar_length` times utf8mb4's four.
///
/// Getting that wrong was a blocked schema rather than a cosmetic one. The
/// ceiling used to be `max_text_length`, so `max_length(65535)` on a blob --
/// the natural thing to write, since that constant is the library's own --
/// rendered as `VARBINARY(65535)`, which MariaDB refuses outright (1074) and
/// MySQL refuses as a row too large (1118). There was no length at which the
/// column became a BLOB and no message saying so.
[[nodiscard]] std::string mysql_blob_sql(const Column& column) {
    if (!column.max_length) {
        return "BLOB";
    }

    // BINARY(n) stops at `max_fixed_length`, as CHAR(n) does.
    const int length = *column.max_length;
    if (length <= max_varbinary_length) {
        return detail::format("{}({})",
                              column.fixed_length && length <= max_fixed_length ? "BINARY"
                                                                             : "VARBINARY",
                              length);
    }
    if (length <= max_text_length) {
        return "BLOB";
    }
    if (length <= max_mediumtext_length) {
        return "MEDIUMBLOB";
    }
    return "LONGBLOB";
}

std::string column_type_sql(const Column& column, Dialect dialect, bool strict) {
    if (is_mysql_family(dialect)) {
        switch (column.type) {
            case ColumnType::boolean:
                // TINYINT(1) rather than plain TINYINT: the display width is
                // how information_schema distinguishes a boolean from a
                // genuine small integer, so the differ depends on it.
                return "TINYINT(1)";
            case ColumnType::int8:   return "TINYINT";
            case ColumnType::int16:  return "SMALLINT";
            case ColumnType::int32:  return "INT";
            case ColumnType::int64:  return "BIGINT";
            case ColumnType::uint8:  return "TINYINT UNSIGNED";
            case ColumnType::uint16: return "SMALLINT UNSIGNED";
            case ColumnType::uint32: return "INT UNSIGNED";
            case ColumnType::uint64: return "BIGINT UNSIGNED";
            case ColumnType::real32: return "FLOAT";
            case ColumnType::real:   return "DOUBLE";
            case ColumnType::decimal:
                // Both parts always spelled out: a bare DECIMAL means (10,0),
                // which is a different column from one whose scale was simply
                // left unsaid, and the difference is every digit after the
                // point.
                return detail::format(
                    "DECIMAL({},{})",
                    column.precision.value_or(default_decimal_precision),
                    column.scale.value_or(0));
            case ColumnType::date:  return "DATE";
            case ColumnType::timestamp:
                // The precision is load-bearing. Without it MySQL truncates
                // to whole seconds silently, and a round-trip test passes by
                // accident. DATETIME rather than TIMESTAMP, which converts to
                // the session time zone and so is not reproducible.
                return detail::format(
                    "DATETIME({})",
                    column.precision.value_or(default_timestamp_precision));
            case ColumnType::text:
                if (!column.allowed.empty()) {
                    return detail::format("ENUM({})", enum_values_sql(column.allowed));
                }
                return mysql_text_sql(column);
            case ColumnType::blob:
                return mysql_blob_sql(column);
        }
        return "TEXT";
    }

    // A STRICT table takes six type names and nothing else, not even
    // VARCHAR(n). Each is the storage class the value is bound as: a decimal
    // is a double by the time it reaches the driver, and `validate()` has
    // held its precision to what a double carries, so REAL loses nothing. A
    // date and a timestamp are text in SQLite's own format.
    if (strict) {
        if (is_integer(column.type) || column.type == ColumnType::boolean) {
            return "INTEGER";
        }
        switch (column.type) {
            case ColumnType::real32:
            case ColumnType::real:
            case ColumnType::decimal:
                return "REAL";
            case ColumnType::blob:
                return "BLOB";
            default:
                return "TEXT";
        }
    }

    // SQLite has affinities rather than types. These spellings are chosen so
    // that the affinity SQLite derives from them is the intended one, and so
    // that the declared text survives into scaffolding legibly.
    switch (column.type) {
        case ColumnType::boolean: return "INTEGER";
        case ColumnType::int8:
        case ColumnType::int16:
        case ColumnType::int32:
        case ColumnType::int64:
        case ColumnType::uint8:
        case ColumnType::uint16:
        case ColumnType::uint32:
        case ColumnType::uint64:
            // One spelling for all of them. SQLite has a single 64-bit signed
            // INTEGER and derives affinity from the declared text, so writing
            // SMALLINT or "INT UNSIGNED" here would change nothing about what
            // is stored while inviting the reader to believe otherwise. What
            // an unsigned column does get is a CHECK, added by the emitter.
            return "INTEGER";
        case ColumnType::real32:  return "REAL";
        case ColumnType::real:    return "REAL";
        case ColumnType::decimal:
            // NUMERIC affinity, and the same spelling the MySQL family uses,
            // so a schema read back by another tool says what it means.
            // SQLite does not enforce it -- it stores an integer where the
            // value is one and a real otherwise -- but it does keep the text.
            return detail::format("DECIMAL({},{})",
                                  column.precision.value_or(default_decimal_precision),
                                  column.scale.value_or(0));
        case ColumnType::blob:
            // One blob type, and no declared length to give it: SQLite stores
            // what it is handed. A length on the model still means something
            // on the MySQL family, so it is kept there rather than dropped
            // from the model -- it simply has nowhere to go here.
            return "BLOB";
        case ColumnType::date:    return "TEXT";
        case ColumnType::timestamp: return "TEXT";
        case ColumnType::text:
            // VARCHAR(n) and TEXT both carry TEXT affinity in SQLite, so the
            // length is documentation rather than a constraint. It is emitted
            // anyway because it is what the model says and it survives into a
            // later scaffold.
            if (!column.allowed.empty()) {
                // Long enough for the longest value it will ever hold. The
                // CHECK beside it is what does the actual restricting; this
                // is so the declared type says something true.
                return detail::format("VARCHAR({})", longest_value(column.allowed));
            }
            if (!column.max_length) {
                return "TEXT";
            }
            if (*column.max_length > max_varchar_length) {
                return "TEXT";  // the variant names mean nothing here
            }
            // The same CHAR bound as the MySQL family, so the one model
            // declares one column on both.
            return detail::format("{}({})",
                                  column.fixed_length && *column.max_length <= max_fixed_length
                                   ? "CHAR"
                                   : "VARCHAR",
                                  *column.max_length);
    }
    return "TEXT";
}

bool uses_inline_identity_key(const Table& table, Dialect dialect) {
    if (dialect != Dialect::sqlite) {
        return false;
    }
    const auto keys = table.key_columns();
    if (keys.size() != 1) {
        return false;
    }
    const Column* key = keys.front();
    // Any integer width, signed or not. SQLite has one integer type, so an
    // unsigned key is the same rowid as a signed one -- and without this it
    // would miss the inline spelling, come out as an ordinary PRIMARY KEY
    // clause with no AUTOINCREMENT, and then read back as not generated. The
    // differ would propose a rebuild on every run for a table that is exactly
    // right.
    return key->identity && is_integer(key->type);
}

void ColumnCollations::set(std::string_view column, std::string_view collation) {
    for (auto& entry : entries_) {
        if (entry.first == column) {
            entry.second = std::string{collation};
            return;
        }
    }
    entries_.emplace_back(std::string{column}, std::string{collation});
}

std::string_view ColumnCollations::get(std::string_view column) const noexcept {
    for (const auto& entry : entries_) {
        if (entry.first == column) {
            return entry.second;
        }
    }
    return {};
}

void ColumnTypes::set(std::string_view column, std::string_view declared_type) {
    for (auto& entry : entries_) {
        if (entry.first == column) {
            entry.second = std::string{declared_type};
            return;
        }
    }
    entries_.emplace_back(std::string{column}, std::string{declared_type});
}

std::string_view ColumnTypes::get(std::string_view column) const noexcept {
    for (const auto& entry : entries_) {
        if (entry.first == column) {
            return entry.second;
        }
    }
    return {};
}

namespace {

/// Whether a SQLite `STRICT` table accepts this declared type.
[[nodiscard]] bool strict_type_name(std::string_view declared) {
    const auto name = detail::upper(declared);
    return name == "INT" || name == "INTEGER" || name == "REAL" || name == "TEXT" ||
           name == "BLOB" || name == "ANY";
}

} // namespace

std::string column_definition_sql(const Column& column, Dialect dialect,
                                  bool inline_primary_key, std::string_view collation,
                                  std::string_view declared_type, bool strict) {
    strict = strict && dialect == Dialect::sqlite;
    if (strict && !strict_type_name(declared_type)) {
        declared_type = {};
    }

    std::string sql = quote(column.name, dialect);

    if (inline_primary_key) {
        // SQLite accepts AUTOINCREMENT only on a column spelled exactly
        // INTEGER PRIMARY KEY -- not BIGINT, not INT, and nothing may follow
        // it. An unsigned key therefore goes without the CHECK an unsigned
        // column would otherwise carry, which costs nothing: the value is a
        // rowid the engine allocates, and it allocates positive ones.
        //
        // The keyword only where the model asked for it. A plain rowid alias
        // is what SQLite itself recommends and what a hand-written schema
        // almost always says, so emitting AUTOINCREMENT for every identity
        // key left a model-built table spelled differently from the one a
        // migration had built beside it -- and carrying a sqlite_sequence
        // row, and a ceiling, that nobody had asked for.
        sql += column.autoincrement ? " INTEGER PRIMARY KEY AUTOINCREMENT"
                                    : " INTEGER PRIMARY KEY";
        // A CHECK is a column constraint of its own and may follow: what may
        // not come between PRIMARY KEY and AUTOINCREMENT is anything else.
        if (column.check) {
            sql += detail::format(" CHECK ({})", *column.check);
        }
        return sql;
    }

    sql += " ";
    // The database's own spelling where the caller kept one, and it is only
    // ever kept where it means what the model means.
    sql += declared_type.empty() ? column_type_sql(column, dialect, strict)
                                 : std::string{declared_type};

    if (!collation.empty()) {
        // Checked here as well as where it was declared, because this one is
        // reachable with a name that came off a live server rather than out
        // of a model -- a rewrite carries the database's own collation
        // forward, and nothing downstream of here can quote it.
        if (const auto bad = collation_problem(collation)) {
            throw schema_error(detail::format("schemata: column '{}': {}", column.name, *bad));
        }
        // The one clause all three engines spell the same way.
        sql += detail::format(" COLLATE {}", collation);
    }

    if (!column.nullable) {
        sql += " NOT NULL";
    }

    if (column.default_sql) {
        sql += detail::format(" DEFAULT {}", default_value_sql(column, dialect));
    }

    if (column.on_update_now && is_mysql_family(dialect)) {
        // The precision has to match the column's own, or the server reports
        // the clause back differently from the way it was written and the
        // differ sees a change that is not one.
        sql += detail::format(" ON UPDATE CURRENT_TIMESTAMP({})",
                              column.precision.value_or(default_timestamp_precision));
    }

    if (column.identity && is_mysql_family(dialect)) {
        sql += " AUTO_INCREMENT";
    }

    // SQLite has no enumeration, so the restriction that makes the type mean
    // something is written out beside it. The same values, a different name.
    if (!is_mysql_family(dialect) && !column.allowed.empty()) {
        sql += detail::format(" CHECK ({} IN ({}))", quote_identifier(column.name, dialect),
                              enum_values_sql(column.allowed));
    }

    // SQLite has no unsigned integer, so the constraint that makes the type
    // mean something has to be written out. Without it an unsigned column is
    // just an INTEGER and a negative value stores happily -- including the
    // one a uint64 above 2^63 would wrap to, which is exactly the value the
    // driver refuses to send.
    if (!is_mysql_family(dialect) && is_unsigned(column.type)) {
        sql += detail::format(" CHECK ({} >= 0)", quote_identifier(column.name, dialect));
    }

    // The model's own, last, so that it reads after the clauses this library
    // derived. Verbatim: it is SQL the model wrote, and there is no dialect to
    // translate it into -- see `Column::check`.
    if (column.check) {
        sql += detail::format(" CHECK ({})", *column.check);
    }

    return sql;
}

// ---------------------------------------------------------------------------
// Tables
// ---------------------------------------------------------------------------

std::string on_update_trigger_name(std::string_view table, std::string_view column) {
    return detail::format("trg_{}_{}_on_update", table, column);
}

std::string drop_trigger_sql(std::string_view name, Dialect dialect) {
    return detail::format("DROP TRIGGER {}", quote(name, dialect));
}

std::vector<std::string> table_trigger_statements(const Table& table, Dialect dialect) {
    std::vector<std::string> statements;
    if (is_mysql_family(dialect)) {
        return statements;  // said in the column definition instead
    }

    // The row to stamp, found by primary key. Keyed on rowid instead, this
    // trigger failed outright on a table that has none -- adding the clause to
    // a WITHOUT ROWID table was additive, and from then on every UPDATE of it
    // failed for every client with "no such column: rowid" -- and stamped the
    // wrong rows on a table with a column of its own called `rowid`, which
    // hides SQLite's.
    //
    // The key columns are the ones this table carries, so a caller generating
    // the statement for one column has to hand over the rest of the key with
    // it. The order is the order they are declared in, on both sides, because
    // the reader recognises the trigger by regenerating its text.
    std::string keyed;
    for (const Column* key : table.key_columns()) {
        const auto k = quote_identifier(key->name, dialect);
        keyed += keyed.empty() ? "" : " AND ";
        keyed += detail::format("{} = NEW.{}", k, k);
    }
    if (keyed.empty()) {
        // A rowid table with no declared key: SQLite's own is all there is.
        keyed = "rowid = NEW.rowid";
    }

    for (const auto& column : table.columns) {
        if (!column.on_update_now) {
            continue;
        }

        const auto name  = quote_identifier(on_update_trigger_name(table.name, column.name),
                                            dialect);
        const auto tbl   = quote_identifier(table.name, dialect);
        const auto col   = quote_identifier(column.name, dialect);

        // The WHEN clause does two jobs. It leaves the column alone when the
        // statement set it explicitly, which is what the MySQL clause does;
        // and it terminates the trigger, because the UPDATE inside fires it
        // again under PRAGMA recursive_triggers and the second time round the
        // old and new values differ, so the condition is false.
        //
        // `IS` rather than `=`, because `=` is NULL rather than true when the
        // column holds NULL -- so a maintained timestamp that began empty was
        // never stamped by anything, and stayed empty for the life of the row.
        statements.push_back(detail::format(
            "CREATE TRIGGER {} AFTER UPDATE ON {} FOR EACH ROW "
            "WHEN NEW.{} IS OLD.{} "
            "BEGIN UPDATE {} SET {} = strftime('%Y-%m-%d %H:%M:%f', 'now') "
            "WHERE {}; END",
            name, tbl, col, col, tbl, col, keyed));
    }

    return statements;
}

std::string create_table_sql(const Table& table, Dialect dialect,
                             const ColumnCollations& collations, const ColumnTypes& types,
                             bool with_indexes) {
    const bool inline_key = uses_inline_identity_key(table, dialect);

    std::string sql = detail::format("CREATE TABLE {} (\n", quote(table.name, dialect));

    // On the MySQL family a column's own CHECK is written as a named table
    // constraint, under the name the differ gives one it adds later. Beside
    // the column it took the server's name -- `<table>_chk_<n>` on MySQL, the
    // column's on MariaDB -- so the same model built in one run and grown over
    // two read back under different names. SQLite keeps it on the column,
    // where its reader recognises an unsigned one.
    const bool named_checks = is_mysql_family(dialect);

    bool first = true;
    for (const auto& column : table.columns) {
        if (!first) {
            sql += ",\n";
        }
        first = false;
        const bool is_the_inline_key = inline_key && column.primary_key;
        if (named_checks && column.check) {
            Column bare = column;
            bare.check.reset();
            sql += "  " + column_definition_sql(bare, dialect, is_the_inline_key,
                                                collations.get(column.name),
                                                types.get(column.name), table.strict);
            continue;
        }
        sql += "  " + column_definition_sql(column, dialect, is_the_inline_key,
                                            collations.get(column.name),
                                            types.get(column.name), table.strict);
    }

    if (!inline_key) {
        const auto keys = table.key_columns();
        if (!keys.empty()) {
            std::vector<std::string> names;
            names.reserve(keys.size());
            for (const Column* k : keys) {
                names.push_back(k->name);
            }
            sql += detail::format(",\n  PRIMARY KEY ({})", quote_list(names, dialect));
        }
    }

    // Before the foreign keys, so that InnoDB finds a declared index already
    // covering a key's columns and makes none of its own -- the state the
    // separate CREATE INDEX left behind too, once it had displaced InnoDB's.
    if (with_indexes && is_mysql_family(dialect)) {
        for (const auto& index : declared_indexes(table)) {
            sql +=
                detail::format(",\n  {}KEY {} ({})", index.unique ? "UNIQUE " : "",
                               quote(index.name, dialect), quote_list(index.columns, dialect));
        }
    }

    // Named, so that a server reports the constraint back under a name
    // somebody chose. The name is not what the differ recognises it by; the
    // expression is.
    if (named_checks) {
        for (const auto& column : table.columns) {
            if (column.check) {
                sql += detail::format(
                    ",\n  CONSTRAINT {} CHECK ({})",
                    quote(column_check_name(table.name, column.name), dialect), *column.check);
            }
        }
    }
    for (const auto& check : table.checks) {
        sql += detail::format(",\n  CONSTRAINT {} CHECK ({})", quote(check.name, dialect),
                              check.expression);
    }

    for (const auto& fk : table.foreign_keys) {
        if (fk.referenced_table.empty()) {
            continue;  // unresolved; validate() reports it
        }
        sql += detail::format(",\n  CONSTRAINT {} FOREIGN KEY ({}) REFERENCES {} ({})",
                              quote(fk.name, dialect),
                              quote_list(fk.columns, dialect),
                              referenced_table_sql(fk, dialect),
                              quote_list(fk.referenced_columns, dialect));
        if (fk.on_delete != ReferentialAction::no_action) {
            sql += detail::format(" ON DELETE {}", to_sql(fk.on_delete));
        }
        if (fk.on_update != ReferentialAction::no_action) {
            sql += detail::format(" ON UPDATE {}", to_sql(fk.on_update));
        }
    }

    sql += "\n)";

    if (is_mysql_family(dialect)) {
        // InnoDB for foreign keys and transactions; utf8mb4 because MySQL's
        // "utf8" cannot represent anything outside the basic multilingual
        // plane.
        sql += " ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";
        if (const auto collation = collations.table_default(); !collation.empty()) {
            if (const auto bad = collation_problem(collation)) {
                throw schema_error(
                    detail::format("schemata: table '{}' default collation: {}", table.name, *bad));
            }
            sql += detail::format(" COLLATE={}", collation);
        }
    } else if (table.strict) {
        sql += " STRICT";
    }

    return sql;
}

std::string drop_table_sql(std::string_view table, Dialect dialect) {
    return detail::format("DROP TABLE {}", quote(table, dialect));
}

std::string rename_table_sql(std::string_view from, std::string_view to, Dialect dialect) {
    return detail::format("ALTER TABLE {} RENAME TO {}", quote(from, dialect),
                          quote(to, dialect));
}

std::string rename_column_sql(std::string_view table, std::string_view from,
                              std::string_view to, Dialect dialect) {
    return detail::format("ALTER TABLE {} RENAME COLUMN {} TO {}", quote(table, dialect),
                          quote(from, dialect), quote(to, dialect));
}

// ---------------------------------------------------------------------------
// Indexes
// ---------------------------------------------------------------------------

std::string implicit_unique_index_name(std::string_view table, std::string_view column) {
    return generated_identifier(detail::format("UX_{}_{}", table, column), Dialect::mysql);
}

std::string column_check_name(std::string_view table, std::string_view column) {
    return generated_identifier(detail::format("CK_{}_{}", table, column), Dialect::mysql);
}

std::string create_index_sql(std::string_view table, const Index& index, Dialect dialect) {
    return detail::format("CREATE {}INDEX {} ON {} ({})",
                          index.unique ? "UNIQUE " : "",
                          quote(index.name, dialect),
                          quote(table, dialect),
                          quote_list(index.columns, dialect));
}

std::string drop_index_sql(std::string_view table, std::string_view index, Dialect dialect) {
    // Index names are scoped per table in MySQL and per database in SQLite,
    // so only one of them can name the table when dropping.
    if (is_mysql_family(dialect)) {
        return detail::format("DROP INDEX {} ON {}", quote(index, dialect),
                              quote(table, dialect));
    }
    return detail::format("DROP INDEX {}", quote(index, dialect));
}

std::vector<std::string> table_index_statements(const Table& table, Dialect dialect) {
    std::vector<std::string> statements;

    // A column marked unique() becomes a unique index rather than a column
    // constraint, because that is how both engines report it when read back.
    for (const auto& index : declared_indexes(table)) {
        statements.push_back(create_index_sql(table.name, index, dialect));
    }

    return statements;
}

// ---------------------------------------------------------------------------
// Columns
// ---------------------------------------------------------------------------

namespace {

/// ` AFTER <column>`, or ` FIRST` for an empty name.
[[nodiscard]] std::string place_sql(std::string_view after, Dialect dialect) {
    return after.empty() ? std::string(" FIRST")
                         : detail::format(" AFTER {}", quote(after, dialect));
}

} // namespace

std::string add_column_sql(std::string_view table, const Column& column, Dialect dialect,
                           std::string_view collation, bool strict,
                           const std::optional<std::string>& after) {
    return detail::format(
        "ALTER TABLE {} ADD COLUMN {}{}", quote(table, dialect),
        column_definition_sql(column, dialect, false, collation, {}, strict),
        after && is_mysql_family(dialect) ? place_sql(*after, dialect) : std::string{});
}

std::string reorder_columns_sql(std::string_view table, const std::vector<ColumnMove>& moves,
                                Dialect dialect, bool instant) {
    if (!is_mysql_family(dialect)) {
        throw schema_error(detail::format(
            "schemata: SQLite cannot move a column of '{}' in place; the table has to be "
            "rebuilt",
            table));
    }
    std::string sql = detail::format("ALTER TABLE {} ", quote(table, dialect));
    for (std::size_t i = 0; i < moves.size(); ++i) {
        sql += detail::format(
            "{}MODIFY COLUMN {}{}", i == 0 ? "" : ", ",
            moves[i].definition.empty()
                ? column_definition_sql(moves[i].column, dialect, false, moves[i].collation)
                : moves[i].definition,
            place_sql(moves[i].after, dialect));
    }
    if (instant) {
        sql += ", ALGORITHM=INSTANT";
    }
    return sql;
}

std::string drop_column_sql(std::string_view table, std::string_view column,
                            Dialect dialect) {
    return detail::format("ALTER TABLE {} DROP COLUMN {}", quote(table, dialect),
                          quote(column, dialect));
}

std::string modify_column_sql(std::string_view table, const Column& column,
                              Dialect dialect, std::string_view collation) {
    if (!is_mysql_family(dialect)) {
        throw schema_error(detail::format(
            "schemata: SQLite cannot alter column '{}' on '{}' in place; "
            "the change requires a table rebuild",
            column.name, table));
    }
    // The collation is load-bearing even when nothing about it changed: a
    // MODIFY that does not name one resets the column to the table default,
    // which is how a hand-set utf8mb4_bin quietly becomes case-insensitive
    // because a neighbouring column was lengthened.
    return detail::format("ALTER TABLE {} MODIFY COLUMN {}", quote(table, dialect),
                          column_definition_sql(column, dialect, false, collation));
}

// ---------------------------------------------------------------------------
// Foreign keys
// ---------------------------------------------------------------------------

namespace {

/// `ADD CONSTRAINT <name> FOREIGN KEY (...) REFERENCES ... <actions>`.
[[nodiscard]] std::string add_foreign_key_clause(const ForeignKey& fk, Dialect dialect) {
    std::string sql = detail::format(
        "ADD CONSTRAINT {} FOREIGN KEY ({}) REFERENCES {} ({})", quote(fk.name, dialect),
        quote_list(fk.columns, dialect), referenced_table_sql(fk, dialect),
        quote_list(fk.referenced_columns, dialect));

    if (fk.on_delete != ReferentialAction::no_action) {
        sql += detail::format(" ON DELETE {}", to_sql(fk.on_delete));
    }
    if (fk.on_update != ReferentialAction::no_action) {
        sql += detail::format(" ON UPDATE {}", to_sql(fk.on_update));
    }
    return sql;
}

} // namespace

std::string add_foreign_key_sql(std::string_view table, const ForeignKey& fk,
                                Dialect dialect) {
    return detail::format("ALTER TABLE {} {}", quote(table, dialect),
                          add_foreign_key_clause(fk, dialect));
}

std::string rename_foreign_key_sql(std::string_view table, std::string_view from,
                                   const ForeignKey& fk, Dialect dialect,
                                   std::string_view index_from) {
    if (!is_mysql_family(dialect)) {
        throw schema_error(detail::format(
            "schemata: SQLite cannot rename foreign key '{}' on '{}'; it names none", from,
            table));
    }
    std::string sql =
        detail::format("ALTER TABLE {} DROP FOREIGN KEY {}, {}", quote(table, dialect),
                       quote(from, dialect), add_foreign_key_clause(fk, dialect));
    if (!index_from.empty()) {
        sql += detail::format(", RENAME INDEX {} TO {}", quote(index_from, dialect),
                              quote(fk.name, dialect));
    }
    return sql;
}

std::string add_check_sql(std::string_view table, std::string_view name,
                          std::string_view expression, Dialect dialect) {
    if (!is_mysql_family(dialect)) {
        throw schema_error(detail::format(
            "schemata: SQLite cannot add CHECK '{}' to '{}'; "
            "the change requires a table rebuild",
            name, table));
    }
    return detail::format("ALTER TABLE {} ADD CONSTRAINT {} CHECK ({})", quote(table, dialect),
                          quote(name, dialect), expression);
}

std::string drop_check_sql(std::string_view table, std::string_view name, Dialect dialect) {
    if (!is_mysql_family(dialect)) {
        throw schema_error(detail::format(
            "schemata: SQLite cannot drop CHECK '{}' on '{}'; "
            "the change requires a table rebuild",
            name, table));
    }
    // Two spellings for one statement. MySQL 8.0.16 introduced CHECK with
    // `DROP CHECK`, and only later accepted the standard `DROP CONSTRAINT`;
    // MariaDB has had `DROP CONSTRAINT` since 10.2 and does not take
    // `DROP CHECK` for one declared on a column. Each is given the one it has
    // always had rather than the one it grew into.
    return detail::format("ALTER TABLE {} DROP {} {}", quote(table, dialect),
                          dialect == Dialect::mysql ? "CHECK" : "CONSTRAINT",
                          quote(name, dialect));
}

std::string replace_check_sql(std::string_view table, std::string_view from,
                              std::string_view name, std::string_view expression,
                              Dialect dialect) {
    return detail::format("{}, ADD CONSTRAINT {} CHECK ({})",
                          drop_check_sql(table, from, dialect), quote(name, dialect),
                          expression);
}

std::string drop_foreign_key_sql(std::string_view table, std::string_view name,
                                 Dialect dialect) {
    if (!is_mysql_family(dialect)) {
        throw schema_error(detail::format(
            "schemata: SQLite cannot drop foreign key '{}' on '{}'; "
            "the change requires a table rebuild",
            name, table));
    }
    return detail::format("ALTER TABLE {} DROP FOREIGN KEY {}", quote(table, dialect),
                          quote(name, dialect));
}

} // namespace schemata
