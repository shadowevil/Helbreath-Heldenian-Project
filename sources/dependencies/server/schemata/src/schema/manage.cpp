#include <schemata/schema/manage.h>

#include "bookkeeping.h"
#include "copy.h"
#include "differ_detail.h"
#include "model/collation_detail.h"
#include "schema_lock.h"
#include "target_schema.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>
#include <schemata/schema/snapshot.h>
#include <schemata/sql/ddl.h>

#include "core/format.h"
#include "sql/tokens.h"

namespace schemata {

namespace detail {

std::string binding_record(const Model& model, const SchemaBindings& bindings,
                           bool folds_names) {
    std::map<std::string, std::string> used;
    for (const auto& table : model.tables()) {
        for (const auto& fk : table.foreign_keys) {
            if (fk.referenced_schema.empty()) {
                continue;
            }
            const auto it = bindings.find(fk.referenced_schema);
            auto name = it == bindings.end() ? std::string{} : it->second.name;
            if (folds_names) {
                // ASCII only, as the server folds a name and as
                // SchemaSnapshot::same_table_name matches one.
                for (char& ch : name) {
                    if (ch >= 'A' && ch <= 'Z') {
                        ch = static_cast<char>(ch - 'A' + 'a');
                    }
                }
            }
            used[fk.referenced_schema] = std::move(name);
        }
    }
    std::string out;
    for (const auto& [alias, name] : used) {
        out += detail::format("{}={}\n", alias, name);
    }
    return out;
}

} // namespace detail

namespace {

constexpr std::string_view fingerprint_key = "model_fingerprint";

/// Beside the fingerprint, for a model whose keys reach into other schemas:
/// which schema each alias was bound to when the database was last aligned.
///
/// Kept out of the fingerprint itself, which has to be the same for one model
/// in every environment. But a database aligned with `world` bound to one
/// schema is not aligned with it bound to another -- its keys point at the
/// first -- so the fast path needs both to match before it trusts either.
constexpr std::string_view bindings_key = "schema_bindings";

/// The value read under one key of the meta table, or empty when absent.
[[nodiscard]] std::string recorded_value(driver::Connection& c, std::string_view key);

void create_meta_table(driver::Connection& c) {
    const auto table = quote_identifier(meta_table, c.dialect());

    const auto key   = quote_identifier("key", c.dialect());
    const auto value = quote_identifier("value", c.dialect());

    if (is_mysql_family(c.dialect())) {
        c.execute(detail::format(
            "CREATE TABLE IF NOT EXISTS {} ("
            "{} VARCHAR(64) NOT NULL, {} TEXT NOT NULL, PRIMARY KEY ({})"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            table, key, value, key));
    } else {
        c.execute(detail::format(
            "CREATE TABLE IF NOT EXISTS {} ({} TEXT NOT NULL PRIMARY KEY, {} TEXT NOT NULL){}",
            table, key, value, detail::sqlite_strict_suffix(c)));
    }
}

void record_value(driver::Connection& c, std::string_view name, const std::string& text) {
    const auto table = quote_identifier(meta_table, c.dialect());

    // Both engines support an upsert, but they spell it differently. Neither
    // spelling interpolates a value: the key and the fingerprint are bound.
    const auto key   = quote_identifier("key", c.dialect());
    const auto value = quote_identifier("value", c.dialect());

    const auto sql =
        is_mysql_family(c.dialect())
            ? detail::format("INSERT INTO {} ({}, {}) VALUES (?, ?) "
                             "ON DUPLICATE KEY UPDATE {} = VALUES({})",
                             table, key, value, value, value)
            : detail::format("INSERT INTO {} ({}, {}) VALUES (?, ?) "
                             "ON CONFLICT({}) DO UPDATE SET {} = excluded.{}",
                             table, key, value, key, value, value);

    auto stmt = c.prepare(sql);
    stmt->bind(0, name);
    stmt->bind(1, std::string_view{text});
    (void)stmt->step();
}

/// Record the fingerprint, unless it is already the one recorded.
///
/// A run with nothing to do -- asked to ignore the fingerprint, or pointed at
/// a database already aligned under another name for the same model -- still
/// rewrote the row, so a call that reported nothing applied had modified the
/// database all the same. A deploy gate that runs `ensure_schema` against a
/// read-mostly file noticed.
void settle_value(driver::Connection& c, std::string_view name, const std::string& wanted) {
    if (recorded_value(c, name) == wanted) {
        return;
    }
    create_meta_table(c);
    record_value(c, name, wanted);
}

/// What a run records once the database is in line: the model's fingerprint,
/// and for a model with keys into other schemas, where those schemas were.
struct Alignment {
    std::string fingerprint;
    std::string bindings;  // empty for a model whose keys stay in this schema
};

/// Forget what the database was last aligned with, for a run that leaves it
/// short of the model -- one that deferred a key (SCH-0039). Without this the
/// fingerprint of the model before stayed recorded, and that model's binary,
/// rolled back to, took the fast path over a database it no longer describes.
/// Empty reads as nothing recorded, so no model's fingerprint matches it.
void unsettle_alignment(driver::Connection& c) {
    for (const auto key : {fingerprint_key, bindings_key}) {
        if (!recorded_value(c, key).empty()) {
            record_value(c, key, std::string{});
        }
    }
}

void settle_alignment(driver::Connection& c, const Alignment& wanted) {
    settle_value(c, fingerprint_key, wanted.fingerprint);
    if (!wanted.bindings.empty()) {
        settle_value(c, bindings_key, wanted.bindings);
    }
}

/// Whether any foreign key in the model names another schema.
[[nodiscard]] bool reaches_other_schemas(const Model& model) {
    return std::any_of(model.tables().begin(), model.tables().end(), [](const Table& table) {
        return std::any_of(table.foreign_keys.begin(), table.foreign_keys.end(),
                           [](const ForeignKey& fk) { return !fk.referenced_schema.empty(); });
    });
}

/// Whether this server folds schema and table names to lower case.
///
/// Asked only for a model with keys into other schemas, whose binding record
/// is the one thing written before the snapshot, which knows it too, is read.
[[nodiscard]] bool server_folds_names(driver::Connection& c) {
    if (!is_mysql_family(c.dialect())) {
        return true;  // SQLite folds ASCII case, and has no other schema anyway
    }
    auto stmt = c.prepare("SELECT @@lower_case_table_names");
    return stmt->step() && !stmt->is_null(0) && stmt->get_int64(0) != 0;
}

/// A value a probe read back, as a description quotes it: in quotes, cut
/// short, and a byte that is not printable ASCII written as `\xNN`. It is the
/// table's data, shown as data and never sent anywhere.
[[nodiscard]] std::string shown_value(driver::Statement& stmt, int index) {
    if (stmt.is_null(index)) {
        return "NULL";
    }
    constexpr std::size_t shown_bytes = 64;
    const auto            value       = stmt.get_string(index);
    std::string           out         = "'";
    for (std::size_t i = 0; i < value.size() && i < shown_bytes; ++i) {
        const auto byte = static_cast<unsigned char>(value[i]);
        if (byte == '\'') {
            out += "''";
        } else if (byte < 0x20 || byte >= 0x7F) {
            out += detail::format("\\x{:02X}", byte);
        } else {
            out += value[i];
        }
    }
    out += value.size() > shown_bytes ? "'..." : "'";
    return out;
}

/// The clause of CHECK `name` in a `SHOW CREATE TABLE`, between the
/// parentheses after its `CONSTRAINT <name> CHECK`, or nothing.
[[nodiscard]] std::optional<std::string> printed_check(std::string_view create,
                                                       std::string_view name) {
    const auto tokens = detail::tokenize(create, true);
    for (std::size_t i = 0; i + 3 < tokens.size(); ++i) {
        if (!detail::is_keyword(tokens[i], "CONSTRAINT") ||
            tokens[i + 1].kind != detail::SqlToken::Kind::identifier ||
            tokens[i + 1].text != name || !detail::is_keyword(tokens[i + 2], "CHECK") ||
            !detail::is_symbol(tokens[i + 3], "(")) {
            continue;
        }
        int depth = 0;
        for (std::size_t j = i + 3; j < tokens.size(); ++j) {
            depth += detail::is_symbol(tokens[j], "(") ? 1 : 0;
            depth -= detail::is_symbol(tokens[j], ")") ? 1 : 0;
            if (depth == 0) {
                const std::size_t from = tokens[i + 3].end;
                return std::string(create.substr(from, tokens[j].begin - from));
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

/// The key column of the temporary table `print_checks` builds for `table`:
/// `__schemata_k`, or `__schemata_k<n>` with the first `n` from 1 up where a
/// model column takes that name, compared without regard to case as the
/// servers compare column names (1060).
[[nodiscard]] std::string print_key_name(const Table& table) {
    const auto fold = [](std::string_view name) {
        std::string out(name);
        for (auto& ch : out) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        return out;
    };
    const auto taken = [&](const std::string& name) {
        return std::any_of(table.columns.begin(), table.columns.end(),
                           [&](const Column& c) { return fold(c.name) == name; });
    };
    const auto  base = detail::format("{}k", internal_table_prefix);
    std::string name = base;
    for (std::size_t n = 1; taken(name); ++n) {
        name = detail::format("{}{}", base, n);
    }
    return name;
}

/// Ask the server how it prints each model CHECK the differ would otherwise
/// take for a redefinition (`detail::checks_to_print`), and keep the print in
/// the snapshot (`SnapshotTable::canonical_checks`) for the differ to compare.
///
/// The rule is built on a temporary table holding the model's columns --
/// bare, without key, identity, default or CHECK of their own, each under the
/// collation the live column has -- read back with `SHOW CREATE TABLE`, and
/// the table dropped. A temporary table is the session's alone: no other
/// session sees it, it commits nothing, it is not in the catalog, and both
/// servers keep a CHECK on one under any name. It leads with a key column of
/// its own, under a name no model column on the table has (`print_key_name`)
/// and which the rule therefore cannot name, for MySQL's
/// `sql_require_primary_key` (3750), and is InnoDB whatever
/// `default_tmp_storage_engine` says: MEMORY takes no TEXT column (1163).
/// Where the server refuses `ENGINE=InnoDB` -- MariaDB's
/// `enforce_storage_engine` set to another engine (1290) -- the table is made
/// once more without it, in the engine the server picks.
///
/// Only a CHECK that reads as redefined pays for it, four statements each, on
/// every full diff. Where the server cannot be asked -- a session without
/// CREATE TEMPORARY TABLES, a transaction started READ ONLY (1792) on either
/// server, a rule the server refuses there -- the CHECK is compared as the
/// model writes it, and the server's reason is kept for the differ to give.
void print_checks(driver::Connection& connection, const Model& model,
                  SchemaSnapshot& snapshot) {
    const auto dialect = connection.dialect();
    const auto asks    = detail::checks_to_print(model, snapshot, dialect);
    if (asks.empty()) {
        return;
    }
    const auto table = quote_identifier(
        detail::format("{}check_print", internal_table_prefix), dialect);
    const auto rule  = detail::format("{}rule", internal_table_prefix);
    const auto drop  = detail::format("DROP TEMPORARY TABLE IF EXISTS {}", table);
    for (const auto& ask : asks) {
        auto live = std::find_if(
            snapshot.tables.begin(), snapshot.tables.end(),
            [&](const SnapshotTable& t) { return t.name == ask.live_table; });
        if (live == snapshot.tables.end()) {
            continue;
        }
        const auto  key     = quote_identifier(print_key_name(*ask.table), dialect);
        std::string columns = detail::format("{} INT NOT NULL PRIMARY KEY", key);
        for (const auto& column : ask.table->columns) {
            Column bare        = column;
            bare.primary_key   = false;
            bare.identity      = false;
            bare.autoincrement = false;
            bare.unique        = false;
            bare.on_update_now = false;
            bare.check.reset();
            bare.default_sql.reset();
            bare.collation.clear();
            const SnapshotColumn* now = live->find_column(column.name);
            columns += ", ";
            columns += column_definition_sql(bare, dialect, false,
                                             now != nullptr ? now->collation : std::string{});
        }
        const auto plain_sql =
            detail::format("CREATE TEMPORARY TABLE {} ({}, CONSTRAINT {} CHECK ({}))", table,
                           columns, quote_identifier(rule, dialect), ask.expression);
        const auto create_sql = detail::format("{} ENGINE=InnoDB", plain_sql);
        const auto show_sql   = detail::format("SHOW CREATE TABLE {}", table);

        // The server's own words, without the statement the driver quotes.
        std::string_view sent;
        const auto       why = [&](const database_error& e) {
            std::string said = e.what();
            for (const auto* doing : {"executing", "preparing"}) {
                const auto prefix = detail::format("schemata: {} '{}': ", doing, sent);
                if (said.starts_with(prefix)) {
                    return said.substr(prefix.size());
                }
            }
            return said;
        };
        SnapshotCheckPrint print{ask.expression, {}, {}};
        try {
            sent = drop;
            connection.execute(drop);
            sent = create_sql;
            try {
                connection.execute(create_sql);
            } catch (const connection_error&) {
                throw;
            } catch (const database_error&) {
                // Refused InnoDB, perhaps (MariaDB's enforce_storage_engine,
                // 1290): once more in the engine the server picks. Refused
                // again, the second refusal is the one given.
                sent = plain_sql;
                connection.execute(plain_sql);
            }
            sent = show_sql;
            std::string create;
            {
                auto stmt = connection.prepare(show_sql);
                create    = stmt->step() ? stmt->get_string(1) : std::string{};
            }
            sent = drop;
            connection.execute(drop);
            if (auto printed = printed_check(create, rule)) {
                print.printed = std::move(*printed);
            } else {
                print.unprinted = "SHOW CREATE TABLE did not show it";
            }
        } catch (const connection_error&) {
            throw;
        } catch (const database_error& e) {
            print.unprinted = why(e);
            try {
                connection.execute(drop);
            } catch (const connection_error&) {
                throw;
            } catch (const database_error&) {
                // Nothing was made, or the session cannot drop it either.
            }
        }
        live->canonical_checks.push_back(std::move(print));
    }
}

/// Put each operation's questions about its rows to the table: the empty
/// table a new NOT NULL column with no default needs, and the probes of a
/// CHECK, a foreign key or a collation move that only rows already there
/// could break. Read-only; one scan a question, however many operations ask
/// it -- a key lifted around a column is dropped and added back, and both ask.
///
/// Before the destructive guard, since the answer decides the severity: on an
/// empty table a new NOT NULL column costs nothing, and the MySQL family's
/// ADD COLUMN is additive there; with no row breaking it, an operation costs
/// what `severity_when_clean` says. When `refuse`, a NOT NULL column for a
/// table with rows is refused here, naming the ways through -- unless the
/// MySQL family was told `allow_destructive`, where the server's zero-filling
/// is what was asked for. SQLite has no such fallback: its rebuild would copy
/// the rows into a column that refuses them, so it is refused with rows
/// whatever the options. `verify_schema()` asks the same and refuses nothing.
///
/// Rows that break a probe leave the operation destructive, and its
/// description says how many and names the first, for the guard's refusal and
/// for a drift report alike. A question the server will not answer -- one
/// that runs past MySQL's `max_execution_time` or MariaDB's
/// `max_statement_time` (1969), or a table this user may not SELECT from --
/// leaves the operation as it was, destructive, its description saying why:
/// `(the table could not be asked: <the server's message>)`.
void settle_rows(driver::Connection& connection, SchemaDiff& diff, const DiffOptions& options,
                 bool refuse) {
    const auto  dialect = connection.dialect();
    std::string refused;
    std::map<std::string, std::int64_t> asked;
    std::map<std::string, std::string>  unanswered;

    const auto count = [&](const std::string& sql) -> std::optional<std::int64_t> {
        if (const auto it = asked.find(sql); it != asked.end()) {
            return it->second;
        }
        if (unanswered.contains(sql)) {
            return std::nullopt;
        }
        try {
            auto               stmt = connection.prepare(sql);
            const std::int64_t n    = stmt->step() ? stmt->get_int64(0) : 0;
            asked.emplace(sql, n);
            return n;
        } catch (const query_error& e) {
            unanswered.emplace(sql, e.what());
            return std::nullopt;
        }
    };
    const auto not_asked = [](SchemaOperation& op, const std::string& why) {
        op.description += detail::format(" (the table could not be asked: {})", why);
    };

    for (auto& op : diff.operations) {
        if (op.needs_empty_table) {
            bool rows = false;
            try {
                auto stmt = connection.prepare(detail::format(
                    "SELECT 1 FROM {} LIMIT 1", quote_identifier(op.table, dialect)));
                rows = stmt->step();
            } catch (const query_error& e) {
                not_asked(op, e.what());
                continue;
            }
            if (!rows) {
                op.severity = op.severity_when_empty;
                continue;
            }
            if (!refuse || (is_mysql_family(dialect) && options.allow_destructive)) {
                continue;
            }
            refused += detail::format("  - {}\n", op.description);
            continue;
        }

        if (op.probes.empty() || op.severity != Severity::destructive ||
            op.severity_when_clean == Severity::destructive) {
            continue;
        }
        bool        answered = true;
        std::string breaking;
        for (const auto& probe : op.probes) {
            const auto n = count(probe.count_sql);
            if (!n) {
                answered = false;
                not_asked(op, unanswered[probe.count_sql]);
                break;
            }
            if (*n == 0) {
                continue;
            }
            breaking += detail::format(" -- {} row(s) {}", *n, probe.breaks);
            if (probe.example_sql.empty()) {
                continue;
            }
            try {
                auto stmt = connection.prepare(probe.example_sql);
                if (stmt->step()) {
                    std::string values;
                    for (int i = 0; i < stmt->column_count(); ++i) {
                        values += values.empty() ? "" : ", ";
                        values += shown_value(*stmt, i);
                    }
                    breaking += detail::format(", {} = ({})", probe.example_is, values);
                }
            } catch (const query_error&) {
                // The count is what matters; the example only helps.
            }
        }
        if (!answered) {
            continue;
        }
        if (breaking.empty()) {
            op.severity = op.severity_when_clean;
        } else {
            op.description += breaking;
        }
    }
    if (refused.empty()) {
        return;
    }
    throw schema_error(detail::format(
        "schemata: the model adds a NOT NULL column with no default to a table that has rows, "
        "and there is nothing to fill them with:\n{}"
        "Give the column a DEFAULT, or carry the rows across in a before_schema migration -- "
        "add the column nullable, backfill it, then make it NOT NULL -- and run this again.{}",
        refused,
        is_mysql_family(dialect)
            ? " DiffOptions::allow_destructive has the server fill every row with the type's "
              "zero value instead."
            : ""));
}

/// Refuse a diff that would destroy something without an explicit opt-in.
void guard_destructive(const SchemaDiff& diff, const DiffOptions& options) {
    if (options.allow_destructive) {
        return;
    }
    const auto risky = diff.destructive();
    if (risky.empty()) {
        return;
    }

    std::string message = detail::format(
        "schemata: refusing to apply {} destructive operation(s); "
        "set DiffOptions::allow_destructive for this call if that is intended:\n",
        risky.size());
    for (const SchemaOperation* op : risky) {
        message += detail::format("  - {}\n", op->description);
    }
    throw schema_error(message);
}

/// Refuse what this particular server cannot store, as opposed to what the
/// dialect cannot express.
///
/// Separate from `Model::validate`, which takes a dialect and has no
/// connection to ask. Two rules so far, so they are written out rather than
/// put in a table: a table of `(dialect, version) -> feature` is the right
/// shape once there is a third, and this is where it goes.
///
/// The first: a string column with no declared length renders as `TEXT`, and
/// a `TEXT` column could not carry a default before MySQL 8.0.13 or MariaDB
/// 10.2.1. On an older server the CREATE fails with a message about the
/// column; saying it here names the model instead.
///
/// The second: MySQL before 8.0.16 *accepts* a CHECK constraint and enforces
/// nothing. Not an error, not a warning -- the clause is parsed and dropped.
/// Which makes it the worst kind of unsupported: `ensure_schema` would report
/// the table created, the constraint would not exist, the rows it was meant
/// to refuse would go in, and the next run would read the table back, find
/// the CHECK missing and propose adding it again, for ever. MariaDB has
/// enforced them since 10.2.1, well under this library's own floor, so only
/// MySQL is asked.
void guard_server(driver::Connection& c, const Model& model,
                  const std::vector<SchemaOperation>& operations) {
    if (!is_mysql_family(c.dialect())) {
        return;
    }

    const auto version = parse_server_version(c.server_version());
    if (!version.known()) {
        return;  // it would not say; do not guess
    }

    // MariaDB only. The same restriction on MySQL is absolute rather than
    // versioned, so `Model::validate` carries it and this never sees it.
    const bool defaults_on_lobs =
        c.dialect() == Dialect::mariadb && version < ServerVersion{10, 2, 1};
    const bool checks_enforced =
        c.dialect() != Dialect::mysql || version >= ServerVersion{8, 0, 16};

    if (!defaults_on_lobs && checks_enforced) {
        return;
    }

    // Only the tables this run would actually touch. Gating the whole model
    // would have an old server refuse every call, including ones that emit no
    // DDL at all and ones about entirely unrelated tables.
    std::set<std::string> touched;
    for (const auto& operation : operations) {
        touched.insert(operation.table);
    }

    std::vector<std::string> problems;
    for (const auto& table : model.tables()) {
        if (!touched.contains(table.name)) {
            continue;
        }

        if (!checks_enforced) {
            for (const auto& column : table.columns) {
                if (column.check) {
                    problems.push_back(detail::format(
                        "{}.{} declares a CHECK; MySQL parsed and ignored CHECK "
                        "constraints before 8.0.16 and this server reports {}, so the "
                        "rule would be reported as applied and enforce nothing",
                        table.name, column.name, c.server_version()));
                }
            }
            for (const auto& check : table.checks) {
                problems.push_back(detail::format(
                    "'{}' on {} declares a CHECK; MySQL parsed and ignored CHECK "
                    "constraints before 8.0.16 and this server reports {}, so the "
                    "rule would be reported as applied and enforce nothing",
                    check.name, table.name, c.server_version()));
            }
        }

        if (!defaults_on_lobs) {
            continue;
        }
        for (const auto& column : table.columns) {
            const bool lob =
                column.allowed.empty() &&
                ((column.type == ColumnType::text &&
                  (!column.max_length || *column.max_length > max_varchar_length)) ||
                 (column.type == ColumnType::blob &&
                  (!column.max_length || *column.max_length > max_varbinary_length)));

            const bool null_default =
                column.default_sql &&
                (*column.default_sql == "NULL" || *column.default_sql == "null");

            if (column.default_sql && !null_default && lob) {
                problems.push_back(detail::format(
                    "{}.{} declares a default and renders as {}; MariaDB could not "
                    "give one a default before 10.2.1 and this server reports {}. "
                    "Give the column a max_length so it renders as VARCHAR, or drop "
                    "the default",
                    table.name, column.name,
                    column.type == ColumnType::blob ? "BLOB" : "TEXT",
                    c.server_version()));
            }
        }
    }

    if (problems.empty()) {
        return;
    }

    std::string message = detail::format("schemata: the model asks for {} thing(s) this "
                                         "server cannot store:\n",
                                         problems.size());
    for (const auto& p : problems) {
        message += detail::format("  - {}\n", p);
    }
    throw schema_error(message);
}

/// Refuse a STRICT table the SQLite in use cannot create.
///
/// STRICT arrived in 3.37; before it, `) STRICT` is a syntax error, and a
/// model asking for one could only ever drift. Every table is named, whether
/// or not this run touches it, because on such a SQLite none of them can be
/// what the model says. Needs the snapshot, which carries the version, so it
/// runs after the read -- in `verify_schema()` as well.
void guard_strict_tables(driver::Connection& c, const SchemaSnapshot& snapshot,
                         const Model& model) {
    if (is_mysql_family(c.dialect()) || snapshot.strict_tables) {
        return;
    }
    std::string names;
    for (const auto& table : model.tables()) {
        if (table.strict) {
            names += detail::format("{}'{}'", names.empty() ? "" : ", ", table.name);
        }
    }
    if (names.empty()) {
        return;
    }
    throw schema_error(detail::format(
        "schemata: the model declares {} STRICT, which SQLite added in 3.37.0; this "
        "connection reports SQLite {}",
        names, c.server_version()));
}

/// Refuse a model foreign key on or to a table whose storage engine does not
/// enforce foreign keys.
///
/// Schemata creates every table on InnoDB, because that is the engine that
/// has them. A table moved to MyISAM, Aria or MEMORY out of band still takes
/// `ADD CONSTRAINT ... FOREIGN KEY` without complaint and keeps nothing but an
/// index, so the key the model asked for was reported applied, never existed,
/// let orphan rows in, and drifted on every verify after -- with every heal
/// dropping the index and "adding" the key again.
///
/// Refused whatever the options, because no option makes the key exist, and
/// on both ends: InnoDB will not reference a table on another engine either.
/// A table on another engine that no model key touches is its own business.
/// Needs the snapshot, so it runs after the read, in `verify_schema()` as well
/// as `ensure_schema()`: an attestation that passed what the deploy refuses
/// would be worse than none.
void guard_storage_engines(const SchemaSnapshot& snapshot, const Model& model) {
    if (!is_mysql_family(snapshot.dialect)) {
        return;
    }

    // Empty is a snapshot that did not say, which is not a reason to refuse.
    const auto enforces = [](std::string_view engine) {
        static constexpr std::string_view innodb = "innodb";
        if (engine.empty()) {
            return true;
        }
        if (engine.size() != innodb.size()) {
            return false;
        }
        for (std::size_t i = 0; i < engine.size(); ++i) {
            const char c = engine[i] >= 'A' && engine[i] <= 'Z'
                               ? static_cast<char>(engine[i] - 'A' + 'a')
                               : engine[i];
            if (c != innodb[i]) {
                return false;
            }
        }
        return true;
    };

    std::vector<std::string> problems;
    for (const auto& table : model.tables()) {
        for (const auto& fk : table.foreign_keys) {
            if (fk.referenced_table.empty()) {
                continue;  // unresolved; Model::validate reports it
            }

            std::vector<const SnapshotTable*> ends;
            if (const auto* holder = snapshot.find(table.name)) {
                ends.push_back(holder);
            }
            // A key into another schema has its target checked where the key
            // is made, by guard_referenced_tables; a table of this schema that
            // happens to share the name is not it.
            const auto* target =
                fk.referenced_schema.empty() ? snapshot.find(fk.referenced_table) : nullptr;
            if (target != nullptr) {
                if (std::find(ends.begin(), ends.end(), target) == ends.end()) {
                    ends.push_back(target);
                }
            }

            for (const SnapshotTable* live : ends) {
                if (enforces(live->engine)) {
                    continue;
                }
                problems.push_back(detail::format(
                    "foreign key '{}' on '{}' needs table '{}' to enforce it, and that table is "
                    "on the {} storage engine, which accepts a foreign key and keeps only an "
                    "index. Move the table to InnoDB (ALTER TABLE {} ENGINE=InnoDB), or take the "
                    "key out of the model",
                    fk.name, table.name, live->name, live->engine,
                    quote_identifier(live->name, snapshot.dialect)));
            }
        }
    }

    if (problems.empty()) {
        return;
    }

    std::string message = detail::format("schemata: the model declares {} foreign key(s) this "
                                         "database cannot enforce:\n",
                                         problems.size());
    for (const auto& p : problems) {
        message += detail::format("  - {}\n", p);
    }
    throw schema_error(message);
}

/// Two names compared the way every engine compares a column or an index name.
[[nodiscard]] bool same_ascii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    const auto fold = [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    };
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (fold(a[i]) != fold(b[i])) {
            return false;
        }
    }
    return true;
}

/// Refuse the changes MariaDB will not make to a system-versioned table.
///
/// Such a table keeps its own history, and the server will not add, change or
/// drop a column on it, move its primary key, or create a unique index over it
/// while `@@system_versioning_alter_history` leaves the fate of the history
/// unsaid -- it raises 4119 instead. Now that the reader reports these tables at
/// all, the differ proposes exactly those ALTERs, and `ensure_schema()` ran them
/// for the server to refuse partway through a plan, with a message about a
/// variable and no mention of the model.
///
/// Only what the server actually refuses, tried against MariaDB 12.3 rather
/// than reasoned from the manual: a plain `CREATE INDEX`, `DROP INDEX`, adding
/// and dropping a foreign key, a rename and a drop all go through on a
/// versioned table, and refusing those would block a heal the server allows.
///
/// Refused here rather than handled, because the way through is a decision
/// about the rows already in the history -- whether they should read back under
/// the new definition -- which belongs to whoever owns that data. The message
/// says which session variable says so; setting it is theirs to do.
void guard_versioned_tables(const SchemaSnapshot& snapshot, const Model& model,
                            const std::vector<SchemaOperation>& operations) {
    if (snapshot.dialect != Dialect::mariadb) {
        return;  // MySQL has no such table
    }

    // A unique index is refused where a plain one is not, so which it is
    // decides. The model says, since the index is one it declares -- by name on
    // the table, or implied by a column marked unique().
    const auto is_unique_index = [&](std::string_view table, std::string_view index) {
        const Table* declared = model.find_table(table);
        if (declared == nullptr) {
            return false;
        }
        for (const auto& column : declared->columns) {
            if (column.unique &&
                same_ascii(implicit_unique_index_name(declared->name, column.name), index)) {
                return true;
            }
        }
        for (const auto& declared_index : declared->indexes) {
            if (same_ascii(declared_index.name, index)) {
                return declared_index.unique;
            }
        }
        return false;
    };

    const auto refused = [&](const SchemaOperation& op) {
        switch (op.kind) {
            case OperationKind::add_column:
            case OperationKind::alter_column:
            case OperationKind::drop_column:
            case OperationKind::alter_primary_key:
            case OperationKind::reorder_columns:  // the differ proposes none there
                return true;
            case OperationKind::create_index:
                return is_unique_index(op.table, op.object);
            case OperationKind::drop_check:
            case OperationKind::add_check:
                // A CHECK MariaDB holds as a column's goes by redefining the
                // column, which is a column change like any other -- on its
                // own, or in the statement that adds the model's in its place.
                return std::any_of(op.statements.begin(), op.statements.end(),
                                   [](const std::string& sql) {
                                       return sql.find(" MODIFY COLUMN ") != std::string::npos;
                                   });
            default:
                return false;
        }
    };

    // Live name to what this run would do to it, so the message reads in the
    // order the tables come back rather than the order the diff was built in.
    std::map<std::string, std::vector<std::string>> blocked;
    for (const auto& op : operations) {
        const SnapshotTable* live = snapshot.find(op.table);
        if (live != nullptr && live->system_versioned && refused(op)) {
            blocked[live->name].push_back(op.description);
        }
    }

    if (blocked.empty()) {
        return;
    }

    std::string message = "schemata: the model asks for changes MariaDB will not make to a "
                          "system-versioned table:\n";
    for (const auto& [table, changes] : blocked) {
        message += detail::format(
            "  - table '{}' is system-versioned, and the server refuses to add, change or "
            "drop a column on it, to move its primary key, or to create a unique index over "
            "it (4119). {} operation(s) in this run do that:\n",
            table, changes.size());
        for (const auto& change : changes) {
            message += detail::format("      {}\n", change);
        }
    }
    message +=
        "MariaDB makes such a change only while @@system_versioning_alter_history is KEEP, "
        "which decides whether the rows already in the history read back under the new "
        "definition -- a decision about that data, so Schemata does not make it. Run "
        "SET SESSION system_versioning_alter_history = KEEP on the connection making the "
        "change and call again, or leave the table out of the model.\n";
    throw schema_error(message);
}

/// Refuse a table name this server would store under a name the library could
/// not find again.
///
/// A server with `lower_case_table_names` set lower-cases a table's name on
/// the way in, and the snapshot folds A-Z to match. That is all it can do,
/// because the server's fold is not ASCII: it lower-cases by its own
/// character set, so `Ärger` is stored as `ärger`. The table the call had just
/// built then read as missing -- drift on the first verify, and a CREATE TABLE
/// refused as "already exists" on every run after.
///
/// The server is the only authority on its own fold, so the name is put to
/// it: `LOWER` under the utf8mb3 general collation, which is how both servers
/// fold a file name. Only a name holding a byte outside ASCII is asked about,
/// because that is the only kind the ASCII fold can get wrong, and a model
/// without one costs nothing. Refused rather than followed, naming the table:
/// converging on the server's spelling would put every lookup through the
/// server, for a spelling the model can simply declare.
void guard_folded_table_names(driver::Connection& c, const Model& model) {
    if (!is_mysql_family(c.dialect())) {
        return;  // SQLite folds ASCII case and nothing more
    }

    std::vector<const Table*> suspect;
    for (const auto& table : model.tables()) {
        if (std::any_of(table.name.begin(), table.name.end(),
                        [](unsigned char byte) { return byte >= 0x80; })) {
            suspect.push_back(&table);
        }
    }
    if (suspect.empty()) {
        return;
    }

    std::int64_t folds = 0;
    {
        auto stmt = c.prepare("SELECT @@lower_case_table_names");
        if (stmt->step() && !stmt->is_null(0)) {
            folds = stmt->get_int64(0);
        }
    }
    if (folds == 0) {
        return;  // stored as written and compared as written
    }

    std::vector<std::string> problems;
    for (const Table* table : suspect) {
        std::string stored;
        {
            auto stmt =
                c.prepare("SELECT LOWER(CONVERT(? USING utf8mb3) COLLATE utf8mb3_general_ci)");
            stmt->bind(0, std::string_view{table->name});
            if (stmt->step() && !stmt->is_null(0)) {
                stored = stmt->get_string(0);
            }
        }

        std::string ascii = table->name;
        for (char& ch : ascii) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        if (stored == ascii) {
            continue;
        }

        problems.push_back(detail::format(
            "table '{}' would be stored as '{}'. This server folds table names "
            "(lower_case_table_names = {}) by its own character set, which lower-cases "
            "more than the ASCII letters Schemata can follow, so the table could never be "
            "found again under the name the model gives it. Declare the name the way the "
            "server stores it",
            table->name, stored, folds));
    }

    if (problems.empty()) {
        return;
    }

    std::string message = detail::format("schemata: the model names {} table(s) this server "
                                         "cannot keep under that name:\n",
                                         problems.size());
    for (const auto& p : problems) {
        message += detail::format("  - {}\n", p);
    }
    throw schema_error(message);
}

/// Whether `columns` begins with `key`, column for column and in order.
///
/// The order is the server's: InnoDB finds the index a key rests on by its
/// leading columns, so a unique index over `(account_id, id)` does nothing for a
/// key onto `(id, account_id)` -- MySQL 8.4 refuses that key (6125).
[[nodiscard]] bool leads_with(const std::vector<std::string>& columns,
                              const std::vector<std::string>& key) {
    if (key.empty() || key.size() > columns.size()) {
        return false;
    }
    return std::equal(key.begin(), key.end(), columns.begin(),
                      [](const std::string& a, const std::string& b) { return same_ascii(a, b); });
}

/// The same columns in the same order.
[[nodiscard]] bool same_column_list(const std::vector<std::string>& a,
                                    const std::vector<std::string>& b) {
    return a.size() == b.size() && leads_with(a, b);
}

[[nodiscard]] std::string column_list(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& name : names) {
        out += out.empty() ? "" : ", ";
        out += name;
    }
    return out;
}

/// Refuse a key into a schema this run has not been told where to find, and
/// check each key against the model of the schema it references, where the
/// caller passed one.
///
/// Before the fingerprint, so that a model naming an alias nobody bound is
/// refused on every run rather than only on the ones that read the schema --
/// and before the server is asked anything, so the message is about the model.
/// Only what the other model can settle: that the table and the columns exist,
/// that the columns are its primary key or a unique index over exactly them,
/// and that each integer column has the width and signedness of the one
/// referencing it, which MySQL requires of the two sides of a key (3780). The
/// live table is checked once the diff says the key is to be made.
void guard_bindings(const Model& model, const SchemaBindings& bindings, Dialect dialect) {
    std::vector<std::string> problems;
    std::set<std::string>    unbound;
    std::set<std::string>    misnamed;

    for (const auto& table : model.tables()) {
        for (const auto& fk : table.foreign_keys) {
            if (fk.referenced_schema.empty()) {
                continue;
            }
            const auto target = detail::format("{}.{}", fk.referenced_schema, fk.referenced_table);

            const auto it = bindings.find(fk.referenced_schema);
            if (it == bindings.end() || it->second.name.empty()) {
                if (unbound.insert(fk.referenced_schema).second) {
                    problems.push_back(detail::format(
                        "foreign key '{}' on '{}' references {}, and this run binds no schema "
                        "to '{}'. Say where it is in DiffOptions::schema_bindings -- "
                        "{{\"{}\", \"<the schema's name on this server>\"}} -- or pass the same "
                        "bindings to verify_schema()",
                        fk.name, table.name, target, fk.referenced_schema,
                        fk.referenced_schema));
                }
                continue;
            }
            // The name goes into the key's REFERENCES as an identifier, so it
            // is held to what one can be before anything is sent.
            if (const auto bad = identifier_problem(it->second.name, dialect)) {
                if (misnamed.insert(fk.referenced_schema).second) {
                    const auto& name = it->second.name;
                    problems.push_back(detail::format(
                        "the schema alias '{}' is bound to '{}', which cannot be a schema's "
                        "name: {}",
                        fk.referenced_schema, detail::before_nul(name), *bad));
                }
                continue;
            }
            if (it->second.model == nullptr) {
                continue;
            }

            const Model& other  = *it->second.model;
            const Table* parent = other.find_table(fk.referenced_table);
            if (parent == nullptr) {
                problems.push_back(detail::format(
                    "foreign key '{}' on '{}' references {}, and the model bound to '{}' has no "
                    "table '{}'",
                    fk.name, table.name, target, fk.referenced_schema, fk.referenced_table));
                continue;
            }

            bool complete = true;
            for (std::size_t i = 0; i < fk.referenced_columns.size(); ++i) {
                const Column* remote = parent->find_column(fk.referenced_columns[i]);
                if (remote == nullptr) {
                    complete = false;
                    problems.push_back(detail::format(
                        "foreign key '{}' on '{}' references column '{}' of {}, which the model "
                        "bound to '{}' does not map",
                        fk.name, table.name, fk.referenced_columns[i], target,
                        fk.referenced_schema));
                    continue;
                }
                const Column* local =
                    i < fk.columns.size() ? table.find_column(fk.columns[i]) : nullptr;
                if (local != nullptr && local->type == ColumnType::text &&
                    remote->type == ColumnType::text) {
                    // Each end as its own model collates it: its own
                    // collation, or its model's default where it names none.
                    const auto mine =
                        detail::modelled_collation(*local, model.collations(), dialect);
                    const auto theirs =
                        detail::modelled_collation(*remote, other.collations(), dialect);
                    if (!mine.empty() && !theirs.empty() &&
                        !detail::same_collation(mine, theirs)) {
                        problems.push_back(detail::format(
                            "foreign key '{}' pairs {}.{}, collated {}, with {}.{}, collated "
                            "{} by the model bound to '{}'; MySQL refuses a key whose two "
                            "sides compare text differently (3780). Give both columns the "
                            "same collation",
                            fk.name, table.name, local->name, mine, target, remote->name,
                            theirs, fk.referenced_schema));
                    }
                }
                if (local != nullptr && (is_integer(local->type) || is_integer(remote->type)) &&
                    local->type != remote->type) {
                    problems.push_back(detail::format(
                        "foreign key '{}' pairs {}.{}, a {}, with {}.{}, a {}; MySQL refuses a "
                        "key whose two sides are integers of different widths or signedness "
                        "(3780)",
                        fk.name, table.name, local->name, to_string(local->type), target,
                        remote->name, to_string(remote->type)));
                }
            }
            if (!complete) {
                continue;
            }

            std::vector<std::string> primary;
            for (const Column* key : parent->key_columns()) {
                primary.push_back(key->name);
            }
            bool unique = same_column_list(primary, fk.referenced_columns);
            for (const auto& index : parent->indexes) {
                unique = unique ||
                         (index.unique && same_column_list(index.columns, fk.referenced_columns));
            }
            for (const auto& column : parent->columns) {
                unique = unique || (column.unique && fk.referenced_columns.size() == 1 &&
                                    same_ascii(column.name, fk.referenced_columns.front()));
            }
            if (!unique) {
                problems.push_back(detail::format(
                    "foreign key '{}' on '{}' references ({}) of {}, which the model bound to "
                    "'{}' makes neither the primary key nor a unique index. MySQL 8.4 refuses a "
                    "key onto anything else; declare a unique index over exactly those columns "
                    "there",
                    fk.name, table.name, column_list(fk.referenced_columns), target,
                    fk.referenced_schema));
            }
        }
    }

    if (problems.empty()) {
        return;
    }
    std::string message = detail::format("schemata: the model has {} foreign key problem(s) "
                                         "across schemas:\n",
                                         problems.size());
    for (const auto& p : problems) {
        message += detail::format("  - {}\n", p);
    }
    throw schema_error(message);
}

/// Refuse a key this run would make into another schema that the server could
/// not make, saying so in the terms of the model.
///
/// MySQL's own refusals name neither schema: 1824 "Failed to open the
/// referenced table 'items'", 6125 for a key onto columns no unique index
/// covers, 3780 for a pair of columns that do not match. Here the schema is
/// named by its alias and by the name it is bound to, and a missing table says
/// which schema has to be ensured first -- the order the caller controls.
///
/// Only for keys this diff creates. A key already standing references a table
/// that exists, and asking about one each run would cost a round trip per key
/// for nothing.
void guard_referenced_tables(driver::Connection& c, const SchemaSnapshot& snapshot,
                             const Model& model, const SchemaBindings& bindings,
                             const SchemaDiff& diff) {
    if (c.dialect() != Dialect::mysql) {
        return;
    }

    struct Remote {
        bool                                              schema = false;
        bool                                              table  = false;
        std::string                                       engine;
        struct Column {
            std::string data_type;    // DATA_TYPE, lower-cased
            std::string column_type;  // COLUMN_TYPE, lower-cased
            std::string collation;    // COLLATION_NAME, or empty for none
        };
        std::map<std::string, Column> columns;  // by folded name
        std::vector<std::pair<bool, std::vector<std::string>>> indexes;  // (unique, columns)
    };
    std::map<std::pair<std::string, std::string>, Remote> seen;

    const auto lower = [](std::string text) {
        for (char& ch : text) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        return text;
    };

    const auto remote = [&](const std::string& schema, const std::string& table) -> const Remote& {
        const auto key = std::make_pair(schema, table);
        if (const auto it = seen.find(key); it != seen.end()) {
            return it->second;
        }
        Remote r;
        {
            auto stmt = c.prepare(
                "SELECT 1 FROM information_schema.SCHEMATA WHERE SCHEMA_NAME = ?");
            stmt->bind(0, std::string_view{schema});
            r.schema = stmt->step();
        }
        if (r.schema) {
            auto stmt = c.prepare("SELECT ENGINE FROM information_schema.TABLES "
                                  "WHERE TABLE_SCHEMA = ? AND TABLE_NAME = ? "
                                  "AND TABLE_TYPE IN ('BASE TABLE', 'SYSTEM VERSIONED')");
            stmt->bind(0, std::string_view{schema});
            stmt->bind(1, std::string_view{table});
            if (stmt->step()) {
                r.table  = true;
                r.engine = stmt->is_null(0) ? std::string{} : stmt->get_string(0);
            }
        }
        if (r.table) {
            auto stmt = c.prepare("SELECT COLUMN_NAME, DATA_TYPE, COLUMN_TYPE, COLLATION_NAME "
                                  "FROM information_schema.COLUMNS "
                                  "WHERE TABLE_SCHEMA = ? AND TABLE_NAME = ?");
            stmt->bind(0, std::string_view{schema});
            stmt->bind(1, std::string_view{table});
            while (stmt->step()) {
                r.columns[lower(stmt->get_string(0))] = {
                    lower(stmt->get_string(1)), lower(stmt->get_string(2)),
                    stmt->is_null(3) ? std::string{} : stmt->get_string(3)};
            }
        }
        if (r.table) {
            auto stmt = c.prepare("SELECT INDEX_NAME, NON_UNIQUE, COLUMN_NAME "
                                  "FROM information_schema.STATISTICS "
                                  "WHERE TABLE_SCHEMA = ? AND TABLE_NAME = ? "
                                  "ORDER BY INDEX_NAME, SEQ_IN_INDEX");
            stmt->bind(0, std::string_view{schema});
            stmt->bind(1, std::string_view{table});
            std::string current;
            while (stmt->step()) {
                auto index = stmt->get_string(0);
                if (r.indexes.empty() || index != current) {
                    r.indexes.emplace_back(stmt->get_int64(1) == 0, std::vector<std::string>{});
                    current = index;
                }
                if (!stmt->is_null(2)) {
                    r.indexes.back().second.push_back(stmt->get_string(2));
                }
            }
        }
        return seen.emplace(key, std::move(r)).first->second;
    };

    // MySQL 8.4 takes a key only onto a primary key or a unique index over
    // exactly its columns; 8.0 took one onto any index leading with them, and
    // 8.4 still does with this switched off. Asked, since it is the server's.
    bool standard_keys_only = false;
    try {
        auto stmt = c.prepare("SELECT @@restrict_fk_on_non_standard_key");
        standard_keys_only = stmt->step() && !stmt->is_null(0) && stmt->get_int64(0) != 0;
    } catch (const database_error&) {
        // No such variable before 8.4: the looser rule.
    }

    // What MySQL calls each integer type, and whether it is unsigned. A
    // boolean is a TINYINT there.
    const auto integer_name = [](ColumnType type) -> std::string_view {
        switch (type) {
            case ColumnType::boolean:
            case ColumnType::int8:
            case ColumnType::uint8: return "tinyint";
            case ColumnType::int16:
            case ColumnType::uint16: return "smallint";
            case ColumnType::int32:
            case ColumnType::uint32: return "int";
            case ColumnType::int64:
            case ColumnType::uint64: return "bigint";
            default: return {};
        }
    };

    const auto made_here = [&](const Table& table, const ForeignKey& fk) {
        return std::any_of(diff.operations.begin(), diff.operations.end(),
                           [&](const SchemaOperation& op) {
                               if (!snapshot.same_table_name(op.table, table.name)) {
                                   return false;
                               }
                               return op.kind == OperationKind::create_table ||
                                      (op.kind == OperationKind::add_foreign_key &&
                                       snapshot.same_table_name(op.object, fk.name));
                           });
    };

    // A table of this schema as a statement run from anywhere names it, as the
    // recipe guard_inbound_keys gives names the other schema's table.
    const auto here_qualified = [&](const std::string& table) {
        const auto quoted = quote_identifier(table, c.dialect());
        return snapshot.schema.empty()
                   ? quoted
                   : detail::format("{}.{}", quote_identifier(snapshot.schema, c.dialect()),
                                    quoted);
    };

    std::vector<std::string> problems;
    for (const auto& table : model.tables()) {
        for (const auto& fk : table.foreign_keys) {
            if (fk.referenced_schema.empty()) {
                continue;
            }
            const auto binding = bindings.find(fk.referenced_schema);
            if (binding == bindings.end()) {
                continue;  // guard_bindings has refused it already
            }
            const auto& name = binding->second.name;
            if (!snapshot.schema.empty() && snapshot.same_table_name(name, snapshot.schema)) {
                continue;  // bound to this very schema; the server checks it like any key
            }
            if (!made_here(table, fk)) {
                continue;
            }

            const auto where =
                detail::format("'{}' (bound to '{}')", name, fk.referenced_schema);
            const auto what  = detail::format("foreign key '{}' on '{}' references {}.{}", fk.name,
                                          table.name, fk.referenced_schema, fk.referenced_table);
            const Remote& r = remote(name, fk.referenced_table);
            if (!r.schema) {
                problems.push_back(detail::format(
                    "{}, and this server has no schema {}. Ensure '{}' first: a key can only be "
                    "made once the table it references exists",
                    what, where, fk.referenced_schema));
                continue;
            }
            if (!r.table) {
                problems.push_back(detail::format(
                    "{}, and schema {} has no table '{}'. Ensure '{}' first: a key can only be "
                    "made once the table it references exists",
                    what, where, fk.referenced_table, fk.referenced_schema));
                continue;
            }
            if (!r.engine.empty() && lower(r.engine) != "innodb") {
                problems.push_back(detail::format(
                    "{}, and {}.{} is on the {} storage engine, which keeps no foreign key; "
                    "move it to InnoDB",
                    what, name, fk.referenced_table, r.engine));
                continue;
            }

            bool complete = true;
            for (std::size_t i = 0; i < fk.referenced_columns.size(); ++i) {
                const auto found = r.columns.find(lower(fk.referenced_columns[i]));
                if (found == r.columns.end()) {
                    complete = false;
                    problems.push_back(detail::format("{}, and {}.{} has no column '{}'", what, name,
                                                      fk.referenced_table,
                                                      fk.referenced_columns[i]));
                    continue;
                }
                const Column* local =
                    i < fk.columns.size() ? table.find_column(fk.columns[i]) : nullptr;
                if (local == nullptr) {
                    continue;
                }
                const auto& data_type   = found->second.data_type;
                const auto& column_type = found->second.column_type;

                // Text: the collation this column has once the run is done --
                // the model's, or the one it has now where the model says
                // nothing -- against the other end's as it stands. A key the
                // run lifts off a column it moves is re-added here too, and
                // MySQL refuses it (3780) with the key already dropped.
                if (const auto& theirs = found->second.collation;
                    local->type == ColumnType::text && !theirs.empty()) {
                    const SnapshotTable*  held = snapshot.find(table.name);
                    const SnapshotColumn* now =
                        held != nullptr ? held->find_column(local->name) : nullptr;
                    auto mine =
                        detail::modelled_collation(*local, model.collations(), c.dialect());
                    if (mine.empty() && now != nullptr) {
                        mine = now->collation;
                    }
                    const bool moving = now != nullptr && !mine.empty() &&
                                        !detail::same_collation(mine, now->collation);
                    if (!mine.empty() && !detail::same_collation(mine, theirs)) {
                        problems.push_back(
                            moving
                                ? detail::format(
                                      "{}, and this run moves {}.{} from {} to {} while "
                                      "{}.{}.{} is collated {}. MySQL cannot add the key back "
                                      "across the two (3780), and would leave it dropped; a "
                                      "run moves the columns of its own schema only. The "
                                      "order that works: take the key off by hand -- ALTER "
                                      "TABLE {} DROP FOREIGN KEY {} -- ensure '{}' from a "
                                      "model giving {}.{} {}, then run this again, which "
                                      "moves {}.{} and adds the key back",
                                      what, table.name, local->name, now->collation, mine,
                                      name,
                                      fk.referenced_table, fk.referenced_columns[i], theirs,
                                      here_qualified(table.name),
                                      quote_identifier(fk.name, c.dialect()),
                                      fk.referenced_schema, fk.referenced_table,
                                      fk.referenced_columns[i], mine, table.name, local->name)
                                : detail::format(
                                      "{}, and pairs {}.{}, collated {}, with {}.{}.{}, "
                                      "collated {}; MySQL refuses a key whose two sides "
                                      "compare text differently (3780)",
                                      what, table.name, local->name, mine, name,
                                      fk.referenced_table, fk.referenced_columns[i], theirs));
                    }
                    continue;
                }

                const auto wanted = integer_name(local->type);
                const bool  remote_integer =
                    data_type == "tinyint" || data_type == "smallint" ||
                    data_type == "mediumint" || data_type == "int" || data_type == "bigint";
                if (wanted.empty() && !remote_integer) {
                    continue;  // not an integer on either side; the server judges the rest
                }
                const bool remote_unsigned = column_type.find("unsigned") != std::string::npos;
                if (wanted != data_type || is_unsigned(local->type) != remote_unsigned) {
                    problems.push_back(detail::format(
                        "{}, and pairs {}.{}, a {}, with {}.{}.{}, which is {}; MySQL refuses a "
                        "key whose two sides are integers of different widths or signedness "
                        "(3780)",
                        what, table.name, local->name, to_string(local->type), name,
                        fk.referenced_table, fk.referenced_columns[i], column_type));
                }
            }
            if (!complete) {
                continue;
            }

            const bool covered =
                std::any_of(r.indexes.begin(), r.indexes.end(), [&](const auto& index) {
                    return standard_keys_only
                               ? index.first && same_column_list(index.second, fk.referenced_columns)
                               : leads_with(index.second, fk.referenced_columns);
                });
            if (!covered && standard_keys_only) {
                problems.push_back(detail::format(
                    "{}, and ({}), in that order, are neither the primary key of {}.{} nor a "
                    "unique index over exactly those columns. This server refuses a key onto "
                    "anything else (restrict_fk_on_non_standard_key, 6125); give the table such "
                    "an index in '{}' first",
                    what, column_list(fk.referenced_columns), name, fk.referenced_table,
                    fk.referenced_schema));
            } else if (!covered) {
                problems.push_back(detail::format(
                    "{}, and no index of {}.{} begins with ({}) in that order, which MySQL needs "
                    "in order to enforce the key (1822); give the table one in '{}' first",
                    what, name, fk.referenced_table, column_list(fk.referenced_columns),
                    fk.referenced_schema));
            }
        }
    }

    if (problems.empty()) {
        return;
    }
    std::string message = detail::format("schemata: {} foreign key(s) into another schema could not "
                                         "be made:\n",
                                         problems.size());
    for (const auto& p : problems) {
        message += detail::format("  - {}\n", p);
    }
    throw schema_error(message);
}

/// Refuse to take away or change what a key in another schema stands on.
///
/// Such a key is not this schema's to drop, and while it stands MySQL refuses
/// to drop the table it references (3730), to drop or retype a column it
/// names (3780, 1828), or to drop the index it rests on (1553) -- partway
/// through a plan, with the earlier statements already committed. Refused
/// before anything runs instead, naming the key and the schema holding it.
///
/// `allow_destructive` does not lift it: it says yes to losing rows here, not
/// to changing another schema. The way through is to change that schema first.
///
/// A collation move is the one of these a run in each schema can make, so it
/// is refused with the order that makes it. MySQL cannot move either end of a
/// text key alone, and a run moves the columns of its own schema only: the
/// key has to come off by hand first. The message names both columns, both
/// collations and the statement. Asking the other end's collation costs a
/// query, on the refusal alone.
void guard_inbound_keys(driver::Connection& c, const SchemaSnapshot& snapshot,
                        const Model& model, const SchemaBindings& bindings,
                        const SchemaDiff& diff) {
    if (!is_mysql_family(snapshot.dialect)) {
        return;
    }

    // Which alias, if any, this run knows another schema by.
    const auto alias_of = [&](const std::string& schema) -> std::string {
        for (const auto& [alias, binding] : bindings) {
            if (snapshot.same_table_name(binding.name, schema)) {
                return detail::format(" (bound here as '{}')", alias);
            }
        }
        return {};
    };

    const auto holds = [](const std::vector<std::string>& names, std::string_view name) {
        return std::any_of(names.begin(), names.end(),
                           [&](const std::string& n) { return same_ascii(n, name); });
    };

    // The alias this run knows another schema by, or its name where it has none.
    const auto called = [&](const std::string& schema) -> std::string {
        for (const auto& [alias, binding] : bindings) {
            if (snapshot.same_table_name(binding.name, schema)) {
                return alias;
            }
        }
        return schema;
    };

    // The model's column and the live one, for a column of `table`.
    const auto both_ends = [&](std::string_view table, std::string_view column)
        -> std::pair<const Column*, const SnapshotColumn*> {
        const Column* wanted = nullptr;
        for (const auto& t : model.tables()) {
            if (!snapshot.same_table_name(t.name, table)) {
                continue;
            }
            for (const auto& declared : t.columns) {
                if (same_ascii(declared.name, column)) {
                    wanted = &declared;
                }
            }
        }
        const SnapshotTable* live = snapshot.find(table);
        return {wanted, live != nullptr ? live->find_column(column) : nullptr};
    };

    // Whether MySQL refuses this change to a column a key references: the
    // type, the signedness, AUTO_INCREMENT (1833), the collation -- everything
    // the two sides of a key have to agree on. Tried against MySQL 8.4 rather
    // than reasoned: nullability it takes, and a string's length too, until the
    // length stops fitting the one byte that counted it (VARCHAR(20) to 40 goes
    // through, to 300 is 1833).
    const auto refused_under_a_key = [&](const Column& wanted, const SnapshotColumn& current) {
        if (!detail::retypes_column(wanted, current, model.collations(), snapshot.dialect)) {
            return false;
        }
        if (!wanted.max_length || !current.max_length) {
            return true;
        }
        Column same_length     = wanted;
        same_length.max_length = current.max_length;
        if (detail::retypes_column(same_length, current, model.collations(), snapshot.dialect)) {
            return true;  // something besides the length changes
        }
        const int  per_char  = wanted.type == ColumnType::blob ? 1 : 4;  // utf8mb4
        const auto one_byte  = [&](int length) { return length * per_char <= 255; };
        return one_byte(*wanted.max_length) != one_byte(*current.max_length);
    };

    std::vector<std::string> blocked;
    for (const auto& op : diff.operations) {
        const SnapshotTable* live = snapshot.find(op.table);
        if (live == nullptr || live->referenced_from.empty()) {
            continue;
        }

        // Every index this diff takes off the table, which cannot be what
        // goes on covering a key.
        std::set<std::string> dropping;
        for (const auto& other : diff.operations) {
            if (other.kind == OperationKind::drop_index &&
                snapshot.same_table_name(other.table, op.table)) {
                dropping.insert(other.object);
            }
        }
        const auto still_covered = [&](const std::vector<std::string>& key,
                                       std::string_view except) {
            return std::any_of(live->indexes.begin(), live->indexes.end(),
                               [&](const SnapshotIndex& index) {
                                   return !same_ascii(index.name, except) &&
                                          !std::any_of(dropping.begin(), dropping.end(),
                                                       [&](const std::string& d) {
                                                           return same_ascii(d, index.name);
                                                       }) &&
                                          leads_with(index.columns, key);
                               });
        };

        for (const auto& key : live->referenced_from) {
            bool hit = false;
            switch (op.kind) {
                case OperationKind::drop_table:
                    hit = true;
                    break;
                case OperationKind::drop_column:
                    hit = holds(key.referenced_columns, op.object);
                    break;
                case OperationKind::alter_column: {
                    if (!holds(key.referenced_columns, op.object)) {
                        break;
                    }
                    const auto [wanted, current] = both_ends(op.table, op.object);
                    hit = wanted == nullptr || current == nullptr ||
                          refused_under_a_key(*wanted, *current);
                    break;
                }
                case OperationKind::alter_primary_key:
                    // The old key comes off first, so the new one does not
                    // count as covering (1553 on 8.4, even where it leads with
                    // the same column). And the statement carries the MODIFY
                    // of a column gaining or losing AUTO_INCREMENT with it.
                    hit = !still_covered(key.referenced_columns, "PRIMARY");
                    for (const auto& column : key.referenced_columns) {
                        const auto [wanted, current] = both_ends(op.table, column);
                        hit = hit || (wanted != nullptr && current != nullptr &&
                                      refused_under_a_key(*wanted, *current));
                    }
                    break;
                case OperationKind::drop_index: {
                    const SnapshotIndex* index = live->find_index(op.object);
                    hit = index != nullptr && leads_with(index->columns, key.referenced_columns) &&
                          !still_covered(key.referenced_columns, index->name);
                    break;
                }
                default:
                    break;
            }
            if (!hit) {
                continue;
            }
            blocked.push_back(detail::format(
                "{}: foreign key '{}' on {}.{}{} references {} ({})", op.description, key.name,
                key.schema, key.table, alias_of(key.schema), live->name,
                column_list(key.referenced_columns)));

            // A collation move: said with the other end's collation and the
            // order that makes it.
            if (op.kind != OperationKind::alter_column) {
                continue;
            }
            const auto [wanted, current] = both_ends(op.table, op.object);
            if (wanted == nullptr || current == nullptr) {
                continue;
            }
            const auto moving = detail::modelled_collation(*wanted, model.collations(),
                                                           snapshot.dialect);
            if (moving.empty() || detail::same_collation(moving, current->collation)) {
                continue;
            }
            std::string holder;
            std::string theirs;
            for (std::size_t i = 0; i < key.referenced_columns.size(); ++i) {
                if (!same_ascii(key.referenced_columns[i], op.object) ||
                    i >= key.columns.size()) {
                    continue;
                }
                holder = key.columns[i];
                auto stmt = c.prepare("SELECT COLLATION_NAME FROM information_schema.COLUMNS "
                                      "WHERE TABLE_SCHEMA = ? AND TABLE_NAME = ? "
                                      "AND COLUMN_NAME = ?");
                stmt->bind(0, std::string_view{key.schema});
                stmt->bind(1, std::string_view{key.table});
                stmt->bind(2, std::string_view{holder});
                if (stmt->step() && !stmt->is_null(0)) {
                    theirs = stmt->get_string(0);
                }
            }
            if (holder.empty()) {
                continue;
            }
            blocked.back() += detail::format(
                ". {}.{}.{} is collated {}, and MySQL moves neither end of a text key "
                "alone (3780); a run moves the columns of its own schema only. The order "
                "that works: take the key off by hand -- ALTER TABLE {}.{} DROP FOREIGN KEY "
                "{} -- run this again, which moves {}.{} from {} to {}, then ensure '{}' "
                "from a model giving {}.{} {} too, which moves it and adds the key back",
                key.schema, key.table, holder, theirs.empty() ? "(unknown)" : theirs,
                quote_identifier(key.schema, snapshot.dialect),
                quote_identifier(key.table, snapshot.dialect),
                quote_identifier(key.name, snapshot.dialect), live->name, op.object,
                current->collation, moving, called(key.schema), key.table, holder, moving);
        }
    }

    if (blocked.empty()) {
        return;
    }
    std::string message = "schemata: the model asks for changes a foreign key in another schema "
                          "stands on, and MySQL refuses them while that key is there:\n";
    for (const auto& b : blocked) {
        message += detail::format("  - {}\n", b);
    }
    message += "Change or drop that key in its own schema first -- ensure that schema from a model "
               "that no longer needs it -- then run this again. allow_destructive does not cover "
               "it: the key is not this schema's to drop.\n";
    throw schema_error(message);
}

void guard_model(const Model& model, Dialect dialect, const ValidateOptions& validation) {
    const auto problems = model.validate(dialect, validation);
    if (problems.empty()) {
        return;
    }
    std::string message = detail::format("schemata: the model has {} problem(s):\n",
                                         problems.size());
    for (const auto& p : problems) {
        message += detail::format("  - {}\n", p);
    }
    throw schema_error(message);
}

/// Run `statements` with the session's `foreign_key_checks` at 0, MySQL
/// family only, and put back what it was -- after a failure as well, which
/// is still the failure reported. See `SchemaOperation::suspends_foreign_keys`.
void run_unchecked(driver::Connection& c, const std::vector<std::string>& statements,
                   std::size_t& applied) {
    std::int64_t was = 1;
    {
        auto stmt = c.prepare("SELECT @@SESSION.foreign_key_checks");
        if (stmt->step()) {
            was = stmt->get_int64(0);
        }
    }
    const auto restore = [&] {
        c.execute(detail::format("SET SESSION foreign_key_checks = {}", was != 0 ? 1 : 0));
    };

    c.execute("SET SESSION foreign_key_checks = 0");
    try {
        for (const auto& statement : statements) {
            c.execute(statement);
            ++applied;
        }
    } catch (...) {
        try {
            restore();
        } catch (...) {
            // The statement's own failure is the one worth reporting.
        }
        throw;
    }
    restore();
}

/// `text` with ASCII letters lowered, as the servers fold column names.
[[nodiscard]] std::string ascii_lower(std::string_view text) {
    std::string out(text);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return out;
}

/// Each column clause of a `SHOW CREATE TABLE`, by the column's name: the line
/// as the server prints it, without its indent or its trailing comma.
///
/// A column's clause is one line -- the server escapes a newline in a COMMENT
/// or a default -- and the only lines that open with a quoted name: in
/// backticks, or under ANSI_QUOTES in double quotes, the quote doubled inside
/// the name either way. A line whose name does not close is skipped, and its
/// column is then not found.
[[nodiscard]] std::map<std::string, std::string> column_clauses(std::string_view create) {
    std::map<std::string, std::string> out;
    while (!create.empty()) {
        const auto end  = create.find('\n');
        auto       line = create.substr(0, end);
        create          = end == std::string_view::npos ? std::string_view{}
                                                        : create.substr(end + 1);
        const auto start = line.find_first_not_of(' ');
        if (start == std::string_view::npos || (line[start] != '`' && line[start] != '"')) {
            continue;
        }
        line             = line.substr(start);
        const char  mark = line.front();
        std::string name;
        std::size_t i      = 1;
        bool        closed = false;
        while (i < line.size()) {
            if (line[i] == mark) {
                if (i + 1 < line.size() && line[i + 1] == mark) {
                    name += mark;
                    i += 2;
                    continue;
                }
                closed = true;
                break;
            }
            name += line[i++];
        }
        if (!closed || i + 1 >= line.size() || line[i + 1] != ' ') {
            continue;
        }
        if (line.ends_with(',')) {
            line.remove_suffix(1);
        }
        out[ascii_lower(name)] = std::string(line);
    }
    return out;
}

/// Write each column a `reorder_columns` operation moves from the live table's
/// own clause, so the move changes its place and nothing else: a default,
/// a COMMENT, INVISIBLE, an ON UPDATE -- what the differ does not compare and
/// the model may not say -- are kept as they are.
///
/// Not for a column something else in the run redefines -- added, altered, or
/// redefined to take a CHECK off -- whose clause the table has not got yet:
/// it is moved as that redefinition leaves it, the model's. A column whose
/// clause cannot be read is left where it is, and a notice says so. Only the
/// tables with a move are asked.
///
/// `SHOW CREATE TABLE` writes every string with backslash escapes, whatever
/// the session's `sql_mode`, so `apply` runs a statement carrying one with
/// them read (`run_reading_escapes`). Where the session reads none, a column
/// moved from the model's definition beside them would be read under the
/// other rule: one whose definition holds a backslash is left where it is,
/// with a notice. `session_escapes` is `SchemaSnapshot::backslash_escapes`.
void carry_live_definitions(driver::Connection& c, SchemaDiff& diff, bool session_escapes) {
    for (auto it = diff.operations.begin(); it != diff.operations.end();) {
        auto& op = *it;
        if (op.kind != OperationKind::reorder_columns) {
            ++it;
            continue;
        }
        // Deliberately conservative: any other operation on the table that
        // names the column, or holds `MODIFY COLUMN <it>` anywhere in its
        // statements, counts as redefining it. A false match only means the
        // column is moved from the model's definition, as before this read.
        const auto redefined = [&](std::string_view column) {
            const auto modify =
                detail::format("MODIFY COLUMN {} ", quote_identifier(column, c.dialect()));
            return std::any_of(
                diff.operations.begin(), diff.operations.end(), [&](const SchemaOperation& o) {
                    if (&o == &op || !same_ascii(o.table, op.table)) {
                        return false;
                    }
                    if ((o.kind == OperationKind::add_column ||
                         o.kind == OperationKind::alter_column) &&
                        same_ascii(o.object, column)) {
                        return true;
                    }
                    return std::any_of(o.statements.begin(), o.statements.end(),
                                       [&](const std::string& sql) {
                                           return sql.find(modify) != std::string::npos;
                                       });
                });
        };

        std::vector<std::string> order;
        for (const auto& move : op.column_moves) {
            order.push_back(move.column.name);
        }

        std::map<std::string, std::string> clauses;
        std::string                        unread;
        try {
            auto stmt = c.prepare(detail::format("SHOW CREATE TABLE {}",
                                                 quote_identifier(op.table, c.dialect())));
            if (stmt->step()) {
                clauses = column_clauses(stmt->get_string(1));
            }
        } catch (const database_error& e) {
            unread = e.what();
        }

        std::vector<ColumnMove> kept;
        std::vector<ColumnMove> modelled;
        for (auto& move : op.column_moves) {
            if (redefined(move.column.name)) {
                modelled.push_back(std::move(move));
                continue;
            }
            const auto found = clauses.find(ascii_lower(move.column.name));
            if (found == clauses.end()) {
                diff.notices.push_back(detail::format(
                    "column '{}.{}' left where it is: its definition could not be read from "
                    "SHOW CREATE TABLE{}, and a move must keep it as it is",
                    op.table, move.column.name,
                    unread.empty() ? std::string{} : detail::format(" ({})", unread)));
                continue;
            }
            move.definition = found->second;
            kept.push_back(std::move(move));
        }
        for (auto& move : modelled) {
            const bool escaped =
                column_definition_sql(move.column, c.dialect(), false, move.collation)
                    .find('\\') != std::string::npos;
            if (!session_escapes && !kept.empty() && escaped) {
                diff.notices.push_back(detail::format(
                    "column '{}.{}' left where it is: its definition holds a backslash, "
                    "which this session reads literally and the live columns moved beside "
                    "it are written to escape",
                    op.table, move.column.name));
                continue;
            }
            kept.push_back(std::move(move));
        }
        // Back in the model's order, which the AFTERs were planned in.
        const auto at = [&](const ColumnMove& m) {
            const auto named = [&](const std::string& n) {
                return same_ascii(n, m.column.name);
            };
            return std::find_if(order.begin(), order.end(), named) - order.begin();
        };
        const auto earlier = [&](const ColumnMove& a, const ColumnMove& b) {
            return at(a) < at(b);
        };
        std::stable_sort(kept.begin(), kept.end(), earlier);
        if (kept.empty()) {
            it = diff.operations.erase(it);
            continue;
        }
        op.statements   = {reorder_columns_sql(op.table, kept, c.dialect(),
                                               op.notice_if_refused)};
        op.column_moves = std::move(kept);
        ++it;
    }
}

/// Run `sql` with backslash escapes read, whatever the session's `sql_mode`:
/// where it holds NO_BACKSLASH_ESCAPES, that mode is taken out for the
/// statement and the session's put back after it, whether it went through or
/// not. Session-wide rather than MySQL's `SET_VAR` hint, which 8.4 accepts on
/// an ALTER TABLE and ignores without a warning (probed); MariaDB's `SET
/// STATEMENT` honours it, but one way serves both. The statement itself is
/// unchanged, so its `ALGORITHM=INSTANT` still applies.
void run_reading_escapes(driver::Connection& c, const std::string& sql) {
    std::string was;
    {
        auto stmt = c.prepare("SELECT @@SESSION.sql_mode");
        if (stmt->step() && !stmt->is_null(0)) {
            was = stmt->get_string(0);
        }
    }
    std::string without;
    bool        found = false;
    for (std::size_t from = 0; from <= was.size();) {
        const auto end  = std::min(was.find(',', from), was.size());
        const auto mode = std::string_view(was).substr(from, end - from);
        if (same_ascii(mode, "NO_BACKSLASH_ESCAPES")) {
            found = true;
        } else if (!mode.empty()) {
            without += without.empty() ? "" : ",";
            without += mode;
        }
        from = end + 1;
    }
    if (!found) {
        c.execute(sql);
        return;
    }
    c.execute(detail::format("SET SESSION sql_mode = '{}'", without));
    try {
        c.execute(sql);
    } catch (...) {
        try {
            c.execute(detail::format("SET SESSION sql_mode = '{}'", was));
        } catch (...) {
            // The statement's own failure is the one worth reporting.
        }
        throw;
    }
    c.execute(detail::format("SET SESSION sql_mode = '{}'", was));
}

/// Whether an operation carries a column clause as `SHOW CREATE TABLE` printed
/// it, which is written with backslash escapes.
[[nodiscard]] bool carries_live_clauses(const SchemaOperation& op) {
    return std::any_of(op.column_moves.begin(), op.column_moves.end(),
                       [](const ColumnMove& move) { return !move.definition.empty(); });
}

/// Whether the server refused an `ALGORITHM=INSTANT` it could not honour
/// (1845, 1846), rather than failing for any other reason.
[[nodiscard]] bool refused_instantly(const database_error& e) noexcept {
    return e.native_code() == 1845 || e.native_code() == 1846;
}

/// Apply every statement, reporting how many ran.
///
/// An operation with nothing to run is treated as a defect rather than
/// silently skipped: reporting success for work that did not happen is worse
/// than failing.
///
/// One marked `notice_if_refused` that the server will not make in place is
/// left undone: taken out of the diff and put in its notices, with the reason.
std::size_t apply(driver::Connection& c, SchemaDiff& diff) {
    std::size_t applied = 0;
    std::vector<std::size_t> refused;
    for (std::size_t i = 0; i < diff.operations.size(); ++i) {
        const auto& op = diff.operations[i];
        if ((carries_live_clauses(op) || op.notice_if_refused) && op.statements.size() == 1) {
            try {
                if (carries_live_clauses(op)) {
                    run_reading_escapes(c, op.statements.front());
                } else {
                    c.execute(op.statements.front());
                }
                ++applied;
            } catch (const database_error& e) {
                if (!op.notice_if_refused || !refused_instantly(e)) {
                    throw;
                }
                diff.notices.push_back(detail::format(
                    "{}, which the server refused, so they are left as they are: {}",
                    op.description, e.what()));
                refused.push_back(i);
            }
            continue;
        }
        if (op.statements.empty()) {
            throw schema_error(detail::format(
                "schemata: operation '{}' on '{}' carries no statements -- {}. "
                "This is a defect in the differ, not something the schema did.",
                to_string(op.kind), op.table, op.description));
        }
        // SQLite's is set for the whole run, before it begins.
        if (op.suspends_foreign_keys && is_mysql_family(c.dialect())) {
            run_unchecked(c, op.statements, applied);
            continue;
        }
        for (const auto& statement : op.statements) {
            c.execute(statement);
            ++applied;
        }
    }
    for (auto it = refused.rbegin(); it != refused.rend(); ++it) {
        diff.operations.erase(diff.operations.begin() + static_cast<std::ptrdiff_t>(*it));
    }
    return applied;
}

/// The tables this diff rebuilds, in the order it rebuilds them.
[[nodiscard]] std::vector<std::string> rebuilt_tables(const SchemaDiff& diff) {
    std::vector<std::string> tables;
    for (const auto& op : diff.operations) {
        if (op.kind == OperationKind::rebuild_table) {
            tables.push_back(op.table);
        }
    }
    return tables;
}

/// Whether any operation needs SQLite to stop enforcing foreign keys.
[[nodiscard]] bool suspends_foreign_keys(const SchemaDiff& diff) {
    return std::any_of(diff.operations.begin(), diff.operations.end(),
                       [](const SchemaOperation& op) { return op.suspends_foreign_keys; });
}

/// Whether SQLite is currently enforcing foreign keys on this connection.
///
/// Asked rather than assumed, so that restoring the setting afterwards puts
/// back what was there rather than turning enforcement on for a caller who
/// had deliberately turned it off.
[[nodiscard]] bool foreign_keys_enabled(driver::Connection& c) {
    auto stmt = c.prepare("PRAGMA foreign_keys");
    return stmt->step() && stmt->get_int64(0) != 0;
}

/// Step 9 of the rebuild: prove nothing was orphaned on the way through.
///
/// Enforcement is off while a rebuild runs -- it has to be, since the table
/// is dropped and recreated -- so this is the only thing standing between a
/// rebuild and a quietly broken relationship. Run inside the transaction, so
/// a violation rolls the whole thing back.
///
/// Scoped to the tables that were actually rebuilt. The bare
/// `PRAGMA foreign_key_check` walks the entire database, so one orphan row
/// left in an unrelated table -- by another tool, or by a period with
/// enforcement switched off -- would blame the rebuild for it and block
/// every future schema change with a message naming the wrong table.
void check_foreign_keys(driver::Connection& c, const std::vector<std::string>& tables) {
    std::string message;
    std::size_t found = 0;

    for (const auto& table : tables) {
        auto stmt = c.prepare(detail::format("PRAGMA foreign_key_check({})",
                                             quote_identifier(table, c.dialect())));
        while (stmt->step()) {
            ++found;
            if (found <= 5) {
                message += detail::format("  - row {} of '{}' has no parent in '{}'\n",
                                          stmt->get_int64(1), stmt->get_string(0),
                                          stmt->get_string(2));
            }
        }
    }

    if (found == 0) {
        return;
    }
    throw schema_error(detail::format(
        "schemata: the table rebuild left {} row(s) with no parent row, so it has been "
        "rolled back:\n{}", found, message));
}

/// Refuse schema work inside a transaction the caller owns.
///
/// On the MySQL family DDL commits implicitly, so a `CREATE TABLE` issued
/// inside a transaction ends it -- silently, and taking with it whatever the
/// caller had done so far. The rollback they issue afterwards then rolls back
/// nothing, while every guard above this one still believes the transaction
/// was open. That is how one row becomes two: the work is committed by the
/// DDL and put back as pending by the rollback.
///
/// SQLite would nest a BEGIN here instead and be refused, so the refusal is
/// unconditional: one rule, said once, rather than an engine-dependent
/// surprise.
void refuse_inside_a_transaction(const driver::Connection& connection,
                                 std::string_view          what) {
    if (!connection.in_transaction()) {
        return;
    }
    throw schema_error(detail::format(
        "schemata: {} cannot run inside a transaction you opened. On MySQL and MariaDB "
        "DDL commits implicitly, so the schema change would end your transaction without "
        "saying so and a later rollback would silently do nothing. Finish the "
        "transaction first, then change the schema.",
        what));
}

/// Two names the engines would call the same, without regard to ASCII case.
[[nodiscard]] bool same_column_name(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto fold = [](char c) {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        };
        if (fold(a[i]) != fold(b[i])) {
            return false;
        }
    }
    return true;
}

/// Refuse to take a column out from under a view. SQLite only.
///
/// SQLite runs this check itself for `ALTER TABLE ... DROP COLUMN` and fails
/// with its own message -- but a table rebuild runs with `legacy_alter_table`
/// on, which switches that check off, so the very same drop went through
/// whenever anything else about the table needed a rebuild. What it left
/// behind was a view that failed on every read, in a database that had just
/// been reported as successfully migrated.
///
/// Refused on both paths, and `allow_destructive` does not lift it. That
/// option says yes to losing rows; it does not say yes to leaving the rest of
/// the database broken for every other reader. A view is the user's own
/// object, Schemata does not model one, and the fix -- drop it, or write it
/// against the new shape -- is theirs to choose.
///
/// Name-based and deliberately blunt: see `SnapshotView::mentions`.
void guard_views(const SchemaSnapshot& snapshot, const Model& model, const SchemaDiff& diff) {
    if (snapshot.views.empty()) {
        return;
    }

    // Table and column, for every column this diff would take away.
    std::vector<std::pair<std::string, std::string>> removed;
    for (const auto& op : diff.operations) {
        if (op.kind == OperationKind::drop_column) {
            removed.emplace_back(op.table, op.object);
            continue;
        }
        if (op.kind != OperationKind::rebuild_table) {
            continue;
        }

        // A rebuild regenerates the table from the model, so every live column
        // the model does not have is gone when it finishes -- and so is every
        // generated column, which no model can carry.
        const SnapshotTable* live   = snapshot.find(op.table);
        const Table*         wanted = model.find_table(op.table);
        if (live == nullptr) {
            continue;
        }
        for (const auto& column : live->columns) {
            const bool kept =
                wanted != nullptr &&
                std::any_of(wanted->columns.begin(), wanted->columns.end(),
                            [&](const Column& c) {
                                return same_column_name(c.name, column.name);
                            });
            if (!kept) {
                removed.emplace_back(live->name, column.name);
            }
        }
        for (const auto& column : live->generated_columns) {
            removed.emplace_back(live->name, column);
        }
    }

    std::string message;
    for (const auto& [table, column] : removed) {
        for (const auto& view : snapshot.views) {
            if (view.mentions(table) && view.mentions(column)) {
                message += detail::format("  - view '{}' names '{}.{}'\n", view.name, table, column);
            }
        }
    }
    if (message.empty()) {
        return;
    }

    throw schema_error(detail::format(
        "schemata: refusing to remove a column a view still names:\n{}"
        "SQLite does not rewrite a view when a column it reads goes away, so the view "
        "would fail on every read from then on -- and a table rebuild switches off the "
        "check that would otherwise have stopped this. Drop or change the view first, "
        "then run this again. allow_destructive does not cover it: it says yes to losing "
        "rows, not to leaving the rest of the database broken.",
        message));
}

/// Whether the database was last brought in line with exactly this model --
/// and, for one with keys into other schemas, with those schemas where they are
/// bound now.
[[nodiscard]] bool fingerprint_matches(driver::Connection& c, const Alignment& wanted,
                                       const DiffOptions& options) {
    // Columns out of order are not drift, and are not in the fingerprint's
    // say: a run asked to move them reads the table to find them.
    if (options.ignore_fingerprint || options.reorder_columns || wanted.fingerprint.empty() ||
        recorded_value(c, fingerprint_key) != wanted.fingerprint) {
        return false;
    }
    return wanted.bindings.empty() || recorded_value(c, bindings_key) == wanted.bindings;
}

/// The schema the session is in: the target, once `TargetSchema` has moved it.
[[nodiscard]] std::string current_schema(driver::Connection& connection) {
    auto stmt = connection.prepare("SELECT DATABASE()");
    if (!stmt->step() || stmt->is_null(0)) {
        return {};
    }
    return stmt->get_string(0);
}

/// The copy a run makes before its first destructive statement, named and
/// checked before anything is read: `DiffOptions::backup_schema`, or for
/// `DiffOptions::backup` one after the target and the time. Empty when the
/// options ask for none.
[[nodiscard]] std::string backup_name(driver::Connection& connection,
                                      const DiffOptions&  options) {
    if (options.backup_schema.empty() && !options.backup) {
        return {};
    }
    const auto dialect = connection.dialect();
    if (!is_mysql_family(dialect)) {
        throw schema_error(
            "schemata: DiffOptions::backup_schema and backup copy a MySQL or MariaDB schema "
            "before a destructive change. A SQLite database is one file, and ensure_schema() "
            "changes it in one transaction: copy the file first with SQLite's online backup "
            "API (sqlite3_backup_init()) or VACUUM INTO 'file'.");
    }

    std::string name = options.backup_schema;
    if (name.empty()) {
        const auto schema = current_schema(connection);
        if (schema.empty()) {
            throw schema_error(
                "schemata: DiffOptions::backup names the copy after the schema the run "
                "changes, and this connection is in none. Name the copy in backup_schema, or "
                "the schema in DiffOptions::schema.");
        }
        // To the second, in UTC: `20260930_141503`, which sorts as the time does.
        const auto now =
            std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
        name = detail::format("{}__bk_{:%Y%m%d_%H%M%S}", schema, now);
        // In characters, as identifier_problem() and the server count them:
        // the schema's name is the server's, so it is UTF-8, and a character
        // is every byte that does not continue one.
        const auto characters = static_cast<std::size_t>(std::ranges::count_if(
            name, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
        if (characters > detail::max_schema_name_length) {
            throw schema_error(detail::format(
                "schemata: DiffOptions::backup would name the copy '{}', {} characters, and a "
                "schema name has {} at most. Name it in DiffOptions::backup_schema.",
                name, characters, detail::max_schema_name_length));
        }
    }
    if (const auto bad = identifier_problem(name, dialect)) {
        throw schema_error(detail::format("schemata: DiffOptions::backup_schema '{}': {}",
                                          detail::before_nul(name), *bad));
    }
    return name;
}

/// Copy the schema the run is in into `backup`, where one is asked for and
/// the settled diff destroys something. Before the run's first statement.
void make_backup(driver::Connection& connection, const SchemaDiff& diff,
                 const std::string& backup, EnsureResult& result) {
    if (backup.empty() || !diff.has_destructive()) {
        return;
    }
    if (schema_exists(connection, backup)) {
        throw schema_error(detail::format(
            "schemata: the copy to make before this run's destructive change would be '{}', "
            "and the server already has a schema by that name. Nothing was changed. The copy "
            "is made into a new schema only: drop that one, or name another in "
            "DiffOptions::backup_schema.",
            backup));
    }
    const auto from = current_schema(connection);
    if (from.empty()) {
        throw schema_error(
            "schemata: the copy before this run's destructive change needs the schema the run "
            "changes, and the connection is in none. Nothing was changed.");
    }
    (void)detail::copy_schema_rows(connection, from, backup);
    result.backup_schema = backup;
}

} // namespace

namespace detail {

/// The one door into a model's tables from outside it: `ensure_schema()`
/// holds a run's deferred foreign keys back from a copy of the model.
struct ModelAccess {
    [[nodiscard]] static std::vector<Table>& tables(Model& model) { return model.tables_; }
};

} // namespace detail

namespace {

/// Whether `table` has a row holding a value in every column of the key it
/// already has -- one the key would find nothing for in a table created this
/// run, which is empty. A column the run adds is left out: every row takes its
/// default, and a key arriving NULL is never proposed as costing anything. A
/// table that will not answer is taken to have one, and the key is deferred to
/// the next run, which asks again and refuses as any run would.
[[nodiscard]] bool rows_with_key(driver::Connection& connection, const ForeignKey& fk,
                                 const SnapshotTable& live, std::string_view table) {
    const auto  dialect = connection.dialect();
    std::string where;
    for (const auto& column : fk.columns) {
        if (live.find_column(column) == nullptr) {
            continue;
        }
        where += where.empty() ? " WHERE " : " AND ";
        where += detail::format("{} IS NOT NULL", quote_identifier(column, dialect));
    }
    try {
        auto stmt = connection.prepare(detail::format(
            "SELECT 1 FROM {}{} LIMIT 1", quote_identifier(table, dialect), where));
        return stmt->step();
    } catch (const query_error&) {
        return true;
    }
}

/// Whether the rows still break one arriving constraint, as the settled diff
/// left its operation. An `add_check` or `add_foreign_key` is the constraint
/// alone, and its severity says. A rebuild may be destructive for some other
/// reason, so the constraint's own probes are asked again: it still breaks
/// where a count is not zero, where one cannot be asked, and where it has no
/// probe to ask -- it cannot be asked beforehand.
[[nodiscard]] bool still_breaks(driver::Connection& connection, const SchemaOperation& op,
                                const ArrivingConstraint& arriving) {
    if (op.severity != Severity::destructive) {
        return false;
    }
    if (op.kind != OperationKind::rebuild_table || arriving.probes.empty()) {
        return true;
    }
    for (const auto& probe : arriving.probes) {
        try {
            auto stmt = connection.prepare(probe.count_sql);
            if (!stmt->step() || stmt->get_int64(0) != 0) {
                return true;
            }
        } catch (const query_error&) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] const ArrivingConstraint* arriving_named(
    const std::vector<ArrivingConstraint>& list, std::string_view name) {
    const auto it = std::ranges::find_if(
        list, [&](const ArrivingConstraint& a) { return a.name == name; });
    return it == list.end() ? nullptr : &*it;
}

/// Whether a row of `table` holds a value in every column of `fk` that no
/// row of the referenced table matches: the key would orphan it. A column
/// the table does not have yet means no; a query that cannot be asked, yes.
[[nodiscard]] bool orphans_rows(driver::Connection& connection, const ForeignKey& fk,
                                const SnapshotTable& live, std::string_view table) {
    if (fk.columns.empty() || fk.columns.size() != fk.referenced_columns.size()) {
        return false;
    }
    const auto  dialect = connection.dialect();
    std::string present;
    std::string match;
    for (std::size_t i = 0; i < fk.columns.size(); ++i) {
        if (live.find_column(fk.columns[i]) == nullptr) {
            return false;
        }
        const auto child  = quote_identifier(fk.columns[i], dialect);
        const auto parent = quote_identifier(fk.referenced_columns[i], dialect);
        present += detail::format("{}c.{} IS NOT NULL", present.empty() ? "" : " AND ", child);
        match += detail::format("{}p.{} = c.{}", match.empty() ? "" : " AND ", parent, child);
    }
    try {
        auto stmt = connection.prepare(detail::format(
            "SELECT 1 FROM {} c WHERE {} AND NOT EXISTS (SELECT 1 FROM {} p WHERE {}) LIMIT 1",
            quote_identifier(table, dialect), present,
            quote_identifier(fk.referenced_table, dialect), match));
        return stmt->step();
    } catch (const query_error&) {
        return true;
    }
}

/// What a pass of `migrate_and_ensure()` keeps back beyond what a bare
/// `ensure_schema()` would. `{}` for a bare call.
struct Holding {
    /// Keys an earlier pass of the same startup deferred for the seed.
    std::vector<DeferredForeignKey> keys{};

    /// An `after_schema` migration is pending: a new key into a table that
    /// exists, whose rows it orphans, waits for the seed too, as on the
    /// startup that created the table (SCH-0046: one that stopped before its
    /// seed ran resumes rather than refusing the key).
    bool seed_pending = false;
};

/// The new foreign keys a run holds back. Each is new to a table that
/// already has rows, and the settled diff still finds it destructive:
///
/// - It references a table the same run creates (SCH-0039), which has no
///   rows until a seed, an `after_schema` migration, runs after it, and the
///   table has a row the empty table cannot satisfy. Added after the seed, it
///   goes in. A key into another schema is never one: this run creates
///   nothing there.
/// - Under `backfill` (`DiffOptions::hold_back_for_backfill`), it names a
///   column the same run adds (SCH-0044), whose default the rows would
///   reference nothing with. An `after_columns` migration backfills the
///   rows, and the next run adds it.
/// - It is in `held.keys`: the key the first pass of `migrate_and_ensure()`
///   deferred for the seed, which its pass after the backfill keeps waiting,
///   though the table it references is no longer new to that run.
/// - Under `held.seed_pending`, it references a table in the same schema
///   that exists, and rows already there reference nothing in it yet -- as a
///   startup that stopped before its seed left it, empty or partly written.
///
/// A key that would go in now goes in now, and a recreate is never held: it
/// gives up a live key, which no seed or backfill makes safer to give up.
[[nodiscard]] std::vector<DeferredForeignKey> deferrable_keys(
    driver::Connection& connection, const Model& model, const SchemaSnapshot& snapshot,
    const SchemaDiff& diff, const Holding& held, bool backfill) {
    std::set<std::string> created;
    for (const auto& op : diff.operations) {
        if (op.kind == OperationKind::create_table) {
            created.insert(op.table);
        }
    }
    std::vector<DeferredForeignKey> keys;
    for (const auto& op : diff.operations) {
        if (op.severity != Severity::destructive ||
            (op.kind != OperationKind::add_foreign_key &&
             op.kind != OperationKind::rebuild_table) ||
            op.new_foreign_keys.empty() || created.contains(op.table)) {
            continue;
        }
        const Table*         wanted = model.find_table(op.table);
        const SnapshotTable* live   = snapshot.find(op.table);
        if (wanted == nullptr || live == nullptr) {
            continue;
        }
        for (const auto& fk : wanted->foreign_keys) {
            if (std::ranges::find(op.new_foreign_keys, fk.name) == op.new_foreign_keys.end() ||
                std::ranges::any_of(keys, [&](const DeferredForeignKey& key) {
                    return key.table == wanted->name && key.name == fk.name;
                })) {
                continue;
            }
            std::vector<std::string> arriving;
            const auto* candidate = arriving_named(op.arriving_foreign_keys, fk.name);
            if (backfill && candidate != nullptr && still_breaks(connection, op, *candidate)) {
                for (const auto& column : fk.columns) {
                    if (live->find_column(column) == nullptr) {
                        arriving.push_back(column);
                    }
                }
            }
            const bool waited =
                std::ranges::any_of(held.keys, [&](const DeferredForeignKey& key) {
                    return key.waits_for_seed && key.table == wanted->name && key.name == fk.name;
                });
            // With a seed still to run, a key into a table already there
            // whose rows it orphans waits for it too, empty table or not: the
            // seed may yet supply the rows (SCH-0046). The post-seed pass puts
            // it to the rows again and refuses it if they still break it.
            const bool unseeded =
                created.contains(fk.referenced_table) ||
                (held.seed_pending && snapshot.find(fk.referenced_table) != nullptr &&
                 orphans_rows(connection, fk, *live, wanted->name));
            const bool seed = waited || (fk.referenced_schema.empty() && unseeded &&
                                         rows_with_key(connection, fk, *live, wanted->name));
            if (!seed && arriving.empty()) {
                continue;
            }
            keys.push_back(DeferredForeignKey{wanted->name, fk.name, fk.referenced_table,
                                              std::move(arriving), seed,
                                              fk.referenced_schema});
        }
    }
    return keys;
}

/// The new CHECKs a run holds back under `DiffOptions::hold_back_for_backfill`
/// (SCH-0044): each names a column the same run adds, and the rows, at the
/// column's default, still break it -- or it cannot be asked. Its own probes
/// decide, not the rebuild it comes with. An `after_columns` migration
/// backfills the rows, and the next run adds the CHECK, asking them again.
/// Which CHECKs qualify is the differ's to say
/// (`SchemaOperation::arriving_checks`): never one on a column already there,
/// nor one replacing a live CHECK under its name.
[[nodiscard]] std::vector<DeferredCheck> deferrable_checks(driver::Connection& connection,
                                                           const Model&        model,
                                                           const SchemaDiff&   diff) {
    std::vector<DeferredCheck> checks;
    for (const auto& op : diff.operations) {
        if (op.severity != Severity::destructive || op.arriving_checks.empty()) {
            continue;
        }
        const Table* wanted = model.find_table(op.table);
        if (wanted == nullptr) {
            continue;
        }
        for (const auto& arriving : op.arriving_checks) {
            if (!still_breaks(connection, op, arriving)) {
                continue;
            }
            std::string expression;
            for (const auto& check : wanted->checks) {
                if (check.name == arriving.name) {
                    expression = check.expression;
                }
            }
            for (const auto& column : wanted->columns) {
                if (column.check &&
                    column_check_name(wanted->name, column.name) == arriving.name) {
                    expression = *column.check;
                }
            }
            checks.push_back(DeferredCheck{wanted->name, arriving.name, std::move(expression)});
        }
    }
    return checks;
}

/// `model` without the keys and CHECKs a run holds back.
[[nodiscard]] Model without(const Model& model, const std::vector<DeferredForeignKey>& keys,
                            const std::vector<DeferredCheck>& checks) {
    Model copy = model;
    for (auto& table : detail::ModelAccess::tables(copy)) {
        std::erase_if(table.foreign_keys, [&](const ForeignKey& fk) {
            return std::ranges::any_of(keys, [&](const DeferredForeignKey& key) {
                return key.table == table.name && key.name == fk.name;
            });
        });
        const auto held = [&](std::string_view name) {
            return std::ranges::any_of(checks, [&](const DeferredCheck& check) {
                return check.table == table.name && check.name == name;
            });
        };
        std::erase_if(table.checks, [&](const TableCheck& check) { return held(check.name); });
        for (auto& column : table.columns) {
            if (column.check && held(column_check_name(table.name, column.name))) {
                column.check.reset();
            }
        }
    }
    return copy;
}

/// Say in the diff what was held back, and why. The library writes nowhere
/// else: the result is how a caller hears of it.
void note_deferred(SchemaDiff& diff, const std::vector<DeferredForeignKey>& keys,
                   const std::vector<DeferredCheck>& checks) {
    const auto quoted = [](const std::vector<std::string>& names) {
        std::string out;
        for (const auto& name : names) {
            out += detail::format("{}'{}'", out.empty() ? "" : ", ", name);
        }
        return out;
    };
    for (const auto& key : keys) {
        const auto referenced =
            key.referenced_schema.empty()
                ? detail::format("'{}'", key.referenced_table)
                : detail::format("'{}'.'{}'", key.referenced_schema, key.referenced_table);
        if (key.waits_for_table) {
            diff.notices.push_back(detail::format(
                "foreign key '{}' on '{}' deferred: it references {}, a table this model does "
                "not own, and that table does not exist yet. Once its owner has created it, "
                "run ensure_schema() again, which adds the key, or refuses it if rows "
                "reference nothing in it.",
                key.name, key.table, referenced));
            continue;
        }
        if (key.waits_for_seed && !key.new_columns.empty()) {
            diff.notices.push_back(detail::format(
                "foreign key '{}' on '{}' deferred: {} is created by this run, or a seed is "
                "still to run, and rows reference nothing in it yet; the key names {} this "
                "run adds, which the rows already there take the default in. Backfill them "
                "(an after_columns migration), seed {} (an "
                "after_schema migration) and run ensure_schema() again, which adds the key, or "
                "refuses it if rows still reference nothing.",
                key.name, key.table, referenced, quoted(key.new_columns), referenced));
            continue;
        }
        if (key.waits_for_seed) {
            diff.notices.push_back(detail::format(
                "foreign key '{}' on '{}' deferred: {} is created by this run, or a seed is "
                "still to run, and rows reference nothing in it yet. Seed it (an after_schema "
                "migration) and run ensure_schema() again, which adds the key, or refuses it "
                "if rows still reference nothing.",
                key.name, key.table, referenced));
            continue;
        }
        diff.notices.push_back(detail::format(
            "foreign key '{}' on '{}' deferred: it names {} this run adds, and the rows "
            "already there would reference nothing in {} at the default. Backfill them (an "
            "after_columns migration) and run ensure_schema() again, which adds the key, or "
            "refuses it if rows still reference nothing.",
            key.name, key.table, quoted(key.new_columns), referenced));
    }
    for (const auto& check : checks) {
        diff.notices.push_back(detail::format(
            "CHECK '{}' ({}) on '{}' deferred: it names a column this run adds, and the rows "
            "already there would break it at the column's default. Backfill them (an "
            "after_columns migration) and run ensure_schema() again, which adds the CHECK, or "
            "refuses it if rows still break it.",
            check.name, check.expression, check.table));
    }
}

/// The keys into tables another model owns (SCH-0054) whose table is not
/// there yet, which wait for their owner; and a refusal for any whose table is
/// there but whose referenced columns are neither its primary key nor a unique
/// index over exactly them -- which no engine takes a key onto, and SQLite
/// would take and then fail every write through.
[[nodiscard]] std::vector<DeferredForeignKey> unowned_keys(const Model&          model,
                                                           const SchemaSnapshot& snapshot) {
    std::vector<DeferredForeignKey> waiting;
    std::vector<std::string>        problems;
    for (const auto& table : model.tables()) {
        for (const auto& fk : table.foreign_keys) {
            if (!fk.unowned) {
                continue;
            }
            const SnapshotTable* parent = snapshot.find(fk.referenced_table);
            if (parent == nullptr) {
                DeferredForeignKey key{table.name, fk.name, fk.referenced_table};
                key.waits_for_seed  = false;
                key.waits_for_table = true;
                waiting.push_back(std::move(key));
                continue;
            }
            bool complete = true;
            for (const auto& name : fk.referenced_columns) {
                if (parent->find_column(name) == nullptr) {
                    complete = false;
                    problems.push_back(detail::format(
                        "foreign key '{}' on '{}' references column '{}' of '{}', which that "
                        "table does not have",
                        fk.name, table.name, name, parent->name));
                }
            }
            if (!complete) {
                continue;
            }
            std::vector<std::string> primary;
            for (const auto& column : parent->columns) {
                if (column.primary_key) {
                    primary.push_back(column.name);
                }
            }
            const auto same_set = [](std::vector<std::string> a, std::vector<std::string> b) {
                if (a.size() != b.size()) {
                    return false;
                }
                const auto fold = [](std::string& s) {
                    for (auto& ch : s) {
                        if (ch >= 'A' && ch <= 'Z') {
                            ch = static_cast<char>(ch - 'A' + 'a');
                        }
                    }
                };
                std::ranges::for_each(a, fold);
                std::ranges::for_each(b, fold);
                std::ranges::sort(a);
                std::ranges::sort(b);
                return a == b;
            };
            // SQLite matches a key to its parent's PRIMARY KEY or UNIQUE
            // index as a set of columns. InnoDB needs an index whose columns
            // are the referenced ones in order -- the primary key included,
            // which the snapshot holds as the index PRIMARY, in key order.
            const bool any_order = snapshot.dialect == Dialect::sqlite;
            const auto matches   = [&](const std::vector<std::string>& columns) {
                return any_order ? same_set(columns, fk.referenced_columns)
                                 : same_column_list(columns, fk.referenced_columns);
            };
            bool unique = any_order && matches(primary);
            for (const auto& index : parent->indexes) {
                unique = unique || ((index.unique || index.primary) && !index.expression &&
                                    !index.partial && !index.prefix && matches(index.columns));
            }
            if (!unique) {
                problems.push_back(detail::format(
                    "foreign key '{}' on '{}' references ({}) of '{}', a table this model does "
                    "not own, and those columns are neither its primary key nor a unique index "
                    "over exactly them{}. Its owner has to give it one",
                    fk.name, table.name, column_list(fk.referenced_columns), parent->name,
                    any_order ? "" : ", in that order"));
            }
        }
    }
    if (!problems.empty()) {
        std::string message = detail::format(
            "schemata: {} foreign key(s) into a table this model does not own cannot be made:\n",
            problems.size());
        for (const auto& p : problems) {
            message += detail::format("  - {}\n", p);
        }
        throw schema_error(message);
    }
    return waiting;
}

/// Plan, then hold back what the rows cannot take yet and plan again without
/// it. `plan` sets `result.diff` from the model it is given.
template <typename Plan>
void plan_holding_back(driver::Connection& connection, const Model& model,
                       const SchemaSnapshot& snapshot, const Holding& held,
                       const DiffOptions& options, EnsureResult& result, const Plan& plan) {
    // A key into a table another model owns and has not created yet waits
    // for it (SCH-0054), held back the way a key waiting for a seed is.
    const auto waiting = unowned_keys(model, snapshot);
    const Model owned_only = waiting.empty() ? Model{} : without(model, waiting, {});
    const Model& first     = waiting.empty() ? model : owned_only;

    plan(first);
    const bool backfill = options.hold_back_for_backfill;
    result.deferred_foreign_keys =
        deferrable_keys(connection, first, snapshot, result.diff, held, backfill);
    if (backfill) {
        result.deferred_checks = deferrable_checks(connection, first, result.diff);
    }
    if (result.deferred_foreign_keys.empty() && result.deferred_checks.empty()) {
        if (!waiting.empty()) {
            result.deferred_foreign_keys = waiting;
            note_deferred(result.diff, result.deferred_foreign_keys, result.deferred_checks);
        }
        return;
    }
    result.deferred_foreign_keys.insert(result.deferred_foreign_keys.begin(), waiting.begin(),
                                        waiting.end());
    plan(without(model, result.deferred_foreign_keys, result.deferred_checks));
    note_deferred(result.diff, result.deferred_foreign_keys, result.deferred_checks);
}

[[nodiscard]] bool held_back(const EnsureResult& result) {
    return !result.deferred_foreign_keys.empty() || !result.deferred_checks.empty();
}

/// The MySQL family: under the advisory lock, one statement at a time.
EnsureResult ensure_mysql_family(driver::Connection& connection, const Model& model,
                                 const DiffOptions& options, const Alignment& wanted,
                                 const std::string&                     backup,
                                 const Holding&                         held) {
    EnsureResult result;

    // Held for the read and everything that follows from it. Without it two
    // replicas starting together both read the same schema, both compute the
    // same work, and both do it -- and the losers surface a raw engine error
    // from a call the documentation recommends leaving on in production,
    // which is exactly the configuration that runs it on every replica at
    // once. migrate() has always taken this; ensure_schema took nothing.
    const detail::SchemaLock lock(connection, options.lock_timeout_seconds,
                                  "building the schema of");

    auto snapshot = read_schema(connection);
    print_checks(connection, model, snapshot);
    guard_storage_engines(snapshot, model);

    const auto plan = [&](const Model& applied) {
        result.diff = diff_schema(applied, snapshot, connection.dialect(), options);
        carry_live_definitions(connection, result.diff, snapshot.backslash_escapes);

        // After the diff, so it judges what this run would actually change. An
        // old server is a reason to refuse the column it cannot store, not a
        // reason to refuse every schema change anywhere in the model -- including
        // the ones that emit nothing at all.
        guard_server(connection, applied, result.diff.operations);
        guard_versioned_tables(snapshot, applied, result.diff.operations);

        // Before the destructive guard, because neither is about losing rows here
        // and no option lifts them.
        guard_inbound_keys(connection, snapshot, applied, options.schema_bindings, result.diff);
        guard_referenced_tables(connection, snapshot, applied, options.schema_bindings,
                                result.diff);

        settle_rows(connection, result.diff, options, true);
    };
    // A key into a table this run creates waits for the next run (SCH-0039);
    // a CHECK or a key the rows break at a new column's default waits for the
    // backfill (SCH-0044).
    plan_holding_back(connection, model, snapshot, held, options, result, plan);
    guard_destructive(result.diff, options);

    // Last before the first statement, and still under the lock: the copy is
    // of the schema this diff was read from, and nothing else changes it
    // through Schemata between the two.
    make_backup(connection, result.diff, backup, result);

    // DDL causes an implicit commit here, so a transaction would be a lie.
    // Statements land one at a time; the fingerprint is written only after
    // all of them succeed, so a failure partway leaves the next run to
    // re-read the schema and finish.
    result.applied = apply(connection, result.diff);
    // Not in line with the model while a constraint waits: the next run reads
    // the live schema and adds it.
    if (!held_back(result)) {
        settle_alignment(connection, wanted);
    } else {
        unsettle_alignment(connection);
    }
    return result;
}

/// SQLite: the read, the diff and the apply all inside one BEGIN IMMEDIATE.
///
/// SQLite has a single write lock and BEGIN IMMEDIATE takes it, which is why
/// it needs no advisory lock. But that lock only covers what runs after it.
/// The read used to happen first, so two processes starting on one new file
/// both read it empty, both computed CREATE TABLE for everything, and the one
/// that got the lock second died on "table already exists" -- from a call the
/// documentation recommends leaving on in production. So the transaction
/// begins before anything is read, and the fingerprint is checked again
/// inside it: whoever held the lock before may have just applied this very
/// model, and then there is nothing left to do.
///
/// Some operations need foreign key enforcement off -- a rebuild, which drops
/// and recreates a table, and dropping tables caught in a reference cycle --
/// and `PRAGMA foreign_keys` is a no-op inside a transaction. Whether it is
/// needed is only known once the diff exists, so when it is, the transaction
/// is rolled back, the pragmas set, and the whole read done again under a
/// fresh lock. The schema may have changed while no lock was held, and a diff
/// computed before that is not one to apply.
///
/// Both pragmas are connection state rather than schema, so neither belongs
/// in an operation's statement list: a pragma left behind by a statement that
/// threw is not undone by a rollback, and a connection handed back to the pool
/// would carry it into unrelated work. They are put back whichever way this
/// returns.
///
/// legacy_alter_table is set with foreign_keys because from 3.25 onwards
/// SQLite rewrites references to a renamed table inside views and triggers,
/// and errors outright on a view left pointing at the table just dropped. The
/// rename in a rebuild has to be a rename and nothing else.
EnsureResult ensure_sqlite(driver::Connection& connection, const Model& model,
                           const DiffOptions& options, const Alignment& wanted,
                           const Holding&                         held) {
    EnsureResult result;

    bool suspended  = false;
    bool restore_fk = false;

    const auto restore_pragmas = [&] {
        if (!suspended) {
            return;
        }
        try {
            connection.execute("PRAGMA legacy_alter_table=OFF");
        } catch (...) {
            // The original failure, if there is one, is what matters.
        }
        if (restore_fk) {
            try {
                connection.execute("PRAGMA foreign_keys=ON");
            } catch (...) {
                // Likewise.
            }
        }
    };

    try {
        for (;;) {
            connection.begin();
            bool open = true;
            try {
                if (fingerprint_matches(connection, wanted, options)) {
                    open = false;
                    connection.rollback();
                    result                        = EnsureResult{};
                    result.skipped_by_fingerprint = true;
                    break;
                }

                const auto snapshot = read_schema(connection);
                guard_strict_tables(connection, snapshot, model);

                const auto plan = [&](const Model& applied) {
                    result.diff = diff_schema(applied, snapshot, Dialect::sqlite, options);

                    // Before the destructive guard, because this one is not
                    // about losing rows and no option lifts it.
                    guard_views(snapshot, applied, result.diff);
                    settle_rows(connection, result.diff, options, true);
                };
                // As on the MySQL family: what waits is added by the next
                // run's rebuild, once the new table has rows (SCH-0039) or
                // the backfill has set them (SCH-0044).
                plan_holding_back(connection, model, snapshot, held, options, result, plan);
                guard_destructive(result.diff, options);

                if (!suspended && suspends_foreign_keys(result.diff)) {
                    open = false;
                    connection.rollback();

                    // Marked before the pragmas are set, so a failure setting
                    // them still puts back whatever did get set.
                    suspended  = true;
                    restore_fk = foreign_keys_enabled(connection);
                    if (restore_fk) {
                        connection.execute("PRAGMA foreign_keys=OFF");
                    }
                    connection.execute("PRAGMA legacy_alter_table=ON");
                    continue;
                }

                result.applied = apply(connection, result.diff);

                const auto rebuilt = rebuilt_tables(result.diff);
                if (!rebuilt.empty()) {
                    check_foreign_keys(connection, rebuilt);
                }

                if (!held_back(result)) {
                    settle_alignment(connection, wanted);
                } else {
                    unsettle_alignment(connection);
                }
                open = false;
                connection.commit();
                break;
            } catch (...) {
                if (open) {
                    try {
                        connection.rollback();
                    } catch (...) {
                        // The original failure is the one worth reporting.
                    }
                }
                throw;
            }
        }
    } catch (...) {
        restore_pragmas();
        throw;
    }

    restore_pragmas();
    return result;
}

std::string recorded_value(driver::Connection& c, std::string_view key) {
    try {
        // Identifiers must be quoted for the dialect, not spelled with double
        // quotes: outside ANSI_QUOTES mode MySQL reads "value" as a string
        // literal, so the query would return that text for every row.
        const auto d   = c.dialect();
        auto       stmt = c.prepare(detail::format("SELECT {} FROM {} WHERE {} = ?",
                                                   quote_identifier("value", d),
                                                   quote_identifier(meta_table, d),
                                                   quote_identifier("key", d)));
        stmt->bind(0, key);
        if (stmt->step()) {
            return stmt->get_string(0);
        }
    } catch (const database_error&) {
        // No meta table yet, which simply means nothing has been recorded.
        // Distinguishing "absent" from "unreadable" here would cost a second
        // round trip to learn nothing useful: either way the answer is that
        // the live schema has to be read.
        //
        // Only database faults are swallowed. A programmer error -- a bind
        // index out of range, say -- raises std::invalid_argument and passes
        // straight through, because turning that into "nothing recorded"
        // would hide the defect behind a full schema read on every startup.
    }
    return {};
}

} // namespace

std::string recorded_fingerprint(driver::Connection& c, std::string_view schema) {
    const detail::TargetSchema target(c, schema);
    return recorded_value(c, fingerprint_key);
}

SchemaDiff verify_schema(driver::Connection& connection, const Model& model,
                         const SchemaBindings& bindings, std::string_view schema,
                         const ValidateOptions& validation) {
    const detail::TargetSchema target(connection, schema, &bindings);

    // The same gates ensure_schema applies, and for the same reason. Without
    // them the two disagreed about whether a model was usable at all: a schema
    // could be read, scaffolded correctly, attested here as a perfect match,
    // and then refused outright by ensure_schema. A deploy gate that passes
    // what the deploy will reject is worse than one that fails.
    guard_model(model, connection.dialect(), validation);
    guard_bindings(model, bindings, connection.dialect());
    guard_folded_table_names(connection, model);

    auto snapshot = read_schema(connection);
    print_checks(connection, model, snapshot);
    guard_storage_engines(snapshot, model);
    guard_strict_tables(connection, snapshot, model);

    DiffOptions options;
    options.schema_bindings = bindings;
    auto       diff         = diff_schema(model, snapshot, connection.dialect(), options);

    // Columns out of the model's order are never drift, even where
    // ensure_schema() would move them unasked (MariaDB, in place): a notice.
    for (auto it = diff.operations.begin(); it != diff.operations.end();) {
        if (it->kind != OperationKind::reorder_columns) {
            ++it;
            continue;
        }
        auto said = it->description;
        if (const auto at = said.find(" -- moved"); at != std::string::npos) {
            said = said.substr(0, at) + (it->notice_if_refused
                                             ? " -- would be moved in place by "
                                               "ensure_schema() (ALGORITHM=INSTANT)"
                                             : " -- would be moved by ensure_schema()");
        }
        diff.notices.push_back(std::move(said));
        it = diff.operations.erase(it);
    }

    // After the diff, because both refuse what a run would *do* rather than
    // what the database is: a system-versioned table nothing would touch, and a
    // view over columns nothing would drop, are attested like anything else.
    // Both also run in ensure_schema(), so the gate cannot pass what the deploy
    // would refuse.
    guard_versioned_tables(snapshot, model, diff.operations);
    guard_views(snapshot, model, diff);
    guard_inbound_keys(connection, snapshot, model, bindings, diff);
    guard_referenced_tables(connection, snapshot, model, bindings, diff);

    // What each operation costs given the rows the table holds, asked as
    // ensure_schema() asks it and refusing nothing: a new CHECK every row
    // meets is reported additive, as ensure_schema() would apply it.
    settle_rows(connection, diff, options, false);
    return diff;
}

namespace {

/// `ensure_schema()`, keeping `held` -- keys an earlier pass of the same
/// startup deferred for the seed -- waiting where they still would not go in.
EnsureResult ensure_holding(driver::Connection& connection, const Model& model,
                            const DiffOptions&                     options,
                            const Holding&                         held) {
    refuse_inside_a_transaction(connection, "ensure_schema()");

    // Before anything is read, and for the whole call: the lock, the
    // fingerprint and every statement belong to the target.
    const detail::TargetSchema target(connection, options.schema, &options.schema_bindings);

    const auto dialect = connection.dialect();
    // Named and checked before anything is read, so a name that could never
    // be made stops the call before it does anything at all.
    const auto backup = backup_name(connection, options);
    guard_model(model, dialect, options.validation);
    guard_bindings(model, options.schema_bindings, dialect);

    // Before the fingerprint. A model naming such a table could have been
    // applied once, fingerprint and all, before this was checked -- and the
    // fast path would then go on attesting a schema the next real read calls
    // drift.
    guard_folded_table_names(connection, model);

    const Alignment wanted{model.fingerprint(dialect),
                           reaches_other_schemas(model)
                               ? detail::binding_record(model, options.schema_bindings,
                                                        server_folds_names(connection))
                               : std::string{}};
    if (fingerprint_matches(connection, wanted, options)) {
        // The schema was last brought in line with this exact model, so there
        // is nothing to read and nothing to do.
        EnsureResult result;
        result.skipped_by_fingerprint = true;
        return result;
    }

    if (is_mysql_family(dialect)) {
        return ensure_mysql_family(connection, model, options, wanted, backup, held);
    }
    return ensure_sqlite(connection, model, options, wanted, held);
}

} // namespace

EnsureResult ensure_schema(driver::Connection& connection, const Model& model,
                           const DiffOptions& options) {
    return ensure_holding(connection, model, options, {});
}

StartupResult migrate_and_ensure(driver::Connection&           connection,
                                 const std::vector<Migration>& migrations, const Model& model,
                                 const MigrateOptions& migrate_options,
                                 const DiffOptions&    schema_options) {
    StartupOptions options;
    options.migrate = migrate_options;
    options.schema  = schema_options;
    return migrate_and_ensure(connection, migrations, model, options);
}

StartupResult migrate_and_ensure(driver::Connection&           connection,
                                 const std::vector<Migration>& migrations, const Model& model,
                                 const StartupOptions&         options) {
    const auto& migrate_options = options.migrate;
    const auto& schema_options  = options.schema;
    if (migrate_options.dry_run) {
        throw schema_error(
            "schemata: migrate_and_ensure() runs the startup; it has no dry run. Ask "
            "pending_migrations() and verify_schema() what a run would do.");
    }
    auto passes = migrate_options;

    StartupResult result;
    passes.phase  = MigrationPhase::before_schema;
    result.before = migrate(connection, migrations, passes);
    // The first pass checks the whole list whatever its phase and re-records
    // every accepted checksum; the later passes would find those ids unchanged
    // and refuse them as stale entries.
    passes.accept_changed.clear();

    // The first pass holds back for a backfill only when there is one to
    // run: an after_columns migration the ledger has not recorded. Otherwise
    // it refuses such a constraint at once, as a bare ensure_schema() does.
    auto       first      = schema_options;
    const auto is_pending = [&](MigrationPhase phase) {
        if (std::ranges::none_of(migrations,
                                 [&](const Migration& m) { return m.phase == phase; })) {
            return false;
        }
        const auto pending = pending_migrations(connection, migrations, migrate_options.schema);
        return std::ranges::any_of(migrations, [&](const Migration& m) {
            return m.phase == phase && std::ranges::find(pending, m.id) != pending.end();
        });
    };
    if (!first.hold_back_for_backfill) {
        first.hold_back_for_backfill = is_pending(MigrationPhase::after_columns);
    }
    // A seed still to run: a new key into a table that exists, whose rows it
    // orphans, waits for it, as on the startup that created the table. That is
    // how a startup that stopped before its seed (a throwing before_seed, a
    // failing seed) resumes rather than refusing the key (SCH-0046).
    Holding holding;
    holding.seed_pending = is_pending(MigrationPhase::after_schema);
    result.schema        = ensure_holding(connection, model, first, holding);
    passes.phase   = MigrationPhase::after_columns;
    result.columns = migrate(connection, migrations, passes);

    // Only when the first pass held something back for the backfill. A key
    // it deferred for the seed keeps waiting: the table it references is no
    // longer new, but it is still empty until after_schema runs.
    const EnsureResult* last = &result.schema;
    const bool backfilled =
        !result.schema.deferred_checks.empty() ||
        std::ranges::any_of(result.schema.deferred_foreign_keys, [](const DeferredForeignKey& key) {
            return !key.new_columns.empty();
        });
    if (backfilled) {
        Holding seeded;
        seeded.seed_pending = holding.seed_pending;
        for (const auto& key : result.schema.deferred_foreign_keys) {
            if (key.waits_for_seed) {
                seeded.keys.push_back(key);
            }
        }
        result.post_columns = ensure_holding(connection, model, schema_options, seeded);
        last                = &*result.post_columns;
    }

    // Every model table exists now. The caller's write the seed depends on
    // goes here; a throw stops the startup with the seed not yet run.
    if (options.before_seed) {
        options.before_seed(connection, result.schema);
        if (connection.in_transaction()) {
            throw schema_error(
                "schemata: migrate_and_ensure(): the before_seed hook returned with a "
                "transaction open. Commit or roll back what it opened before it returns; "
                "the after_schema pass does not run inside it.");
        }
    }

    passes.phase = MigrationPhase::after_schema;
    result.after = migrate(connection, migrations, passes);
    if (!last->deferred_foreign_keys.empty()) {
        result.post_seed = ensure_schema(connection, model, schema_options);
    }
    return result;
}

namespace {

/// The character set a collation belongs to, or empty when the server has no
/// collation of that name.
///
/// COLLATIONS answers for every MySQL collation and for most of MariaDB's.
/// MariaDB 10.10 and later list their UCA-14 collations there once, by a
/// short name with no character set -- `uca1400_ai_ci` -- and the full names
/// a column or a database carries, `utf8mb4_uca1400_ai_ci` among them, only
/// in COLLATION_CHARACTER_SET_APPLICABILITY. That table has no full name on
/// MySQL or on an older MariaDB, so it is only asked when COLLATIONS had
/// nothing, and asking it failing means the same as its having nothing.
[[nodiscard]] std::string collation_charset(driver::Connection& connection,
                                            std::string_view    collation) {
    {
        auto stmt = connection.prepare(
            "SELECT CHARACTER_SET_NAME FROM information_schema.COLLATIONS "
            "WHERE COLLATION_NAME = ? AND CHARACTER_SET_NAME IS NOT NULL");
        stmt->bind(0, collation);
        if (stmt->step()) {
            return stmt->get_string(0);
        }
    }
    if (connection.dialect() != Dialect::mariadb) {
        return {};
    }
    try {
        auto stmt = connection.prepare(
            "SELECT CHARACTER_SET_NAME FROM information_schema.COLLATION_CHARACTER_SET_APPLICABILITY "
            "WHERE FULL_COLLATION_NAME = ?");
        stmt->bind(0, collation);
        return stmt->step() ? stmt->get_string(0) : std::string{};
    } catch (const query_error&) {
        return {};
    }
}

} // namespace

EnsureDatabaseResult ensure_database(driver::Connection& connection, std::string_view name,
                                     std::string_view collation) {
    const auto dialect = connection.dialect();
    if (!is_mysql_family(dialect)) {
        throw schema_error(
            "schemata: ensure_database() is for MySQL and MariaDB. A SQLite database is its "
            "file, and opening the file creates it.");
    }
    refuse_inside_a_transaction(connection, "ensure_database()");

    if (const auto bad = identifier_problem(name, dialect)) {
        // Printed up to a NUL alone, or what() would end there without the reason.
        throw schema_error(
            detail::format("schemata: database '{}': {}", detail::before_nul(name), *bad));
    }

    std::string charset = "utf8mb4";
    if (!collation.empty()) {
        if (const auto bad = collation_problem(collation)) {
            throw schema_error(
                detail::format("schemata: database '{}': {}", detail::before_nul(name), *bad));
        }
        charset = collation_charset(connection, collation);
        if (charset.empty()) {
            throw schema_error(detail::format(
                "schemata: database '{}': this server has no collation '{}'", name, collation));
        }
    }

    std::string current;
    bool        exists = false;
    {
        auto stmt = connection.prepare("SELECT DEFAULT_COLLATION_NAME FROM "
                                       "information_schema.SCHEMATA WHERE SCHEMA_NAME = ?");
        stmt->bind(0, name);
        if (stmt->step()) {
            exists  = true;
            current = stmt->get_string(0);
        }
    }

    const auto quoted  = quote_identifier(name, dialect);
    const auto clauses =
        collation.empty() ? detail::format("CHARACTER SET {}", charset)
                          : detail::format("CHARACTER SET {} COLLATE {}", charset, collation);

    EnsureDatabaseResult result;
    if (!exists) {
        // IF NOT EXISTS for a second process creating it between the read and
        // here; either way it is there afterwards.
        connection.execute(detail::format("CREATE DATABASE IF NOT EXISTS {} {}", quoted, clauses));
        result.created = true;
        return result;
    }
    if (!collation.empty() && !same_column_name(current, collation)) {
        connection.execute(detail::format("ALTER DATABASE {} {}", quoted, clauses));
        result.default_changed = true;
    }
    return result;
}

namespace {

/// Whether the name in column 0 is `wanted` as the server compares names:
/// byte for byte under `lower_case_table_names` = 0 (column 1), and without
/// regard to ASCII case otherwise. information_schema compares under a
/// case-insensitive collation on MariaDB whatever the setting, so its match
/// alone would say yes to `Foo` for a table the server only knows as `foo`.
[[nodiscard]] bool named_as_the_server_compares(driver::Statement& stmt,
                                                std::string_view   wanted) {
    const auto stored = stmt.get_string(0);
    if (!stmt.is_null(1) && stmt.get_int64(1) == 0) {
        return stored == wanted;
    }
    return stored.size() == wanted.size() &&
           std::equal(stored.begin(), stored.end(), wanted.begin(), [](char a, char b) {
               const auto fold = [](char ch) {
                   return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
               };
               return fold(a) == fold(b);
           });
}

} // namespace

bool schema_exists(driver::Connection& connection, std::string_view name) {
    if (!is_mysql_family(connection.dialect())) {
        throw schema_error(
            "schemata: schema_exists() is for MySQL and MariaDB. A SQLite connection is one "
            "database, and table_exists() answers for what is in it.");
    }
    auto stmt = connection.prepare(
        "SELECT SCHEMA_NAME, @@lower_case_table_names FROM information_schema.SCHEMATA "
        "WHERE SCHEMA_NAME = ?");
    stmt->bind(0, name);
    return stmt->step() && named_as_the_server_compares(*stmt, name);
}

bool table_exists(driver::Connection& connection, std::string_view table,
                  std::string_view schema) {
    if (!is_mysql_family(connection.dialect())) {
        if (!schema.empty()) {
            throw schema_error(detail::format(
                "schemata: table_exists() was given schema '{}', and a schema is a MySQL and "
                "MariaDB setting -- a SQLite connection is one database",
                detail::before_nul(schema)));
        }
        // `main` alone, as an unqualified sqlite_master is: a TEMP table is the
        // connection's, and an attached database is somebody else's.
        auto stmt = connection.prepare(
            "SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ? COLLATE NOCASE");
        stmt->bind(0, table);
        return stmt->step();
    }

    std::string in(schema);
    if (in.empty()) {
        auto stmt = connection.prepare("SELECT DATABASE()");
        if (!stmt->step() || stmt->is_null(0)) {
            throw schema_error(detail::format(
                "schemata: table_exists('{}') was asked on a connection with no default "
                "schema; name the schema to look in",
                detail::before_nul(table)));
        }
        in = stmt->get_string(0);
    }
    auto stmt = connection.prepare(
        "SELECT TABLE_NAME, @@lower_case_table_names FROM information_schema.TABLES "
        "WHERE TABLE_SCHEMA = ? AND TABLE_NAME = ? "
        "AND TABLE_TYPE IN ('BASE TABLE', 'SYSTEM VERSIONED')");
    stmt->bind(0, std::string_view{in});
    stmt->bind(1, table);
    while (stmt->step()) {
        if (named_as_the_server_compares(*stmt, table)) {
            return true;
        }
    }
    return false;
}

} // namespace schemata
