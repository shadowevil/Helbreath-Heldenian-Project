#include <schemata/model/model.h>

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include <schemata/core/error.h>
#include <schemata/core/hash.h>
#include <schemata/core/identifier.h>
#include <schemata/sql/ddl.h>

#include "core/format.h"
#include "model/collation_detail.h"
#include "sql/tokens.h"

namespace schemata {

namespace {

/// Whether the MySQL family reads this number-like run as a `0x` hex or `0b`
/// bit literal: the prefix in lower case, then at least one digit of its base
/// and nothing else. `0X61`, `0B1` and `0xg` are identifiers there, as a
/// server reads them. The quoted forms are another matter: `x'61'`, `b'1'` and
/// `N'a'` take their letter in either case.
[[nodiscard]] bool prefixed_literal(std::string_view run) {
    if (run.size() < 3 || run[0] != '0' || (run[1] != 'x' && run[1] != 'b')) {
        return false;
    }
    const bool hex = run[1] == 'x';
    return std::all_of(run.begin() + 2, run.end(), [&](char c) {
        return hex ? (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')
                   : c == '0' || c == '1';
    });
}

/// What is wrong with a CHECK expression, if anything.
///
/// Deliberately thin. A CHECK is raw SQL that reaches the server as syntax,
/// and there is no dialect-independent grammar to hold it to: what MariaDB
/// accepts in one is not what SQLite does. What is checked here is only what
/// is wrong under every grammar, and the reason to check it here rather than
/// let the server say so is the same reason `identifier_problem` exists --
/// the model is where it can still be fixed, and a CREATE TABLE that fails on
/// an unbalanced bracket reports the bracket rather than the column.
///
/// This is not a sanitiser and must not be read as one. The expression comes
/// from the model, the same as a column default does, and a model that takes
/// one from user input has already lost -- see `Column::check`.
///
/// Read as the engine reads it: on the MySQL family a backslash in a string
/// literal escapes the character after it, as it does under the default
/// `sql_mode` -- the model knows no session, so the default is assumed.
///
/// And one thing only the MySQL family gets wrong: a hex, bit or national
/// literal (`x'61'`, `0x61`, `b'1'`, `0b1`, `N'a'`), which MySQL stores as
/// `0x61` or `_utf8mb3'a'` and MariaDB as `'a'`. The CHECK read back never
/// says what the model's does, so the differ proposes it again on every run
/// and the server refuses the name (3822, 1826).
[[nodiscard]] std::optional<std::string> check_expression_problem(std::string_view expression,
                                                                  Dialect          dialect) {
    const auto tokens = detail::tokenize(expression, is_mysql_family(dialect));
    if (tokens.empty()) {
        return "the expression is empty";
    }

    if (is_mysql_family(dialect)) {
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            const auto& token = tokens[i];
            std::string_view kind;
            std::size_t      end = token.end;
            if (token.kind == detail::SqlToken::Kind::blob) {
                kind = "hex";
            } else if (token.kind == detail::SqlToken::Kind::number &&
                       prefixed_literal(token.text)) {
                kind = token.text[1] == 'x' ? "hex" : "bit";
            } else if (token.kind == detail::SqlToken::Kind::word && token.text.size() == 1 &&
                       i + 1 < tokens.size() &&
                       tokens[i + 1].kind == detail::SqlToken::Kind::string &&
                       tokens[i + 1].begin == token.end) {
                const char c = token.text[0];
                kind = c == 'b' || c == 'B' ? "bit" : c == 'n' || c == 'N' ? "national" : "";
                end  = tokens[i + 1].end;
            }
            if (!kind.empty()) {
                return detail::format(
                    "{} is a {} literal, which {} stores in another spelling, so the CHECK "
                    "read back never matches the model's and is proposed again on every "
                    "run; write it as a plain string or number",
                    expression.substr(token.begin, end - token.begin), kind,
                    dialect == Dialect::mysql ? "MySQL" : "MariaDB");
            }
        }
    }

    int depth = 0;
    for (const auto& token : tokens) {
        if (token.kind != detail::SqlToken::Kind::symbol) {
            continue;
        }
        if (token.text == "(") {
            ++depth;
        } else if (token.text == ")" && --depth < 0) {
            return "the expression closes a parenthesis it never opened";
        } else if (token.text == ";") {
            // Not a security boundary -- see above -- but a semicolon is
            // never part of an expression, and one here means the clause was
            // pasted from a statement.
            return "a CHECK is one expression and cannot contain a semicolon";
        }
    }
    if (depth > 0) {
        return "the expression leaves a parenthesis open";
    }

    // The tokeniser ends a quoted run at the end of the text whether or not
    // the closing delimiter was there, so an unterminated one is only visible
    // as the last token reaching the end without it.
    const auto& last = tokens.back();
    const bool  quoted = last.kind == detail::SqlToken::Kind::string ||
                        last.kind == detail::SqlToken::Kind::identifier ||
                        last.kind == detail::SqlToken::Kind::blob;
    if (quoted && last.end == expression.size() &&
        (last.end - last.begin) <= last.text.size() + 1) {
        return "the expression leaves a quote open";
    }
    return std::nullopt;
}

/// InnoDB's ceiling on one index entry, in bytes.
///
/// 3072 for the DYNAMIC row format both servers default to. SQLite has no
/// such limit, and neither does any other part of Schemata.
constexpr int innodb_max_key_bytes = 3072;

/// True when a column renders as one of the large-object types.
///
/// `TEXT`, `BLOB` and their size variants -- the ones MySQL will not give a
/// default and will not index without a prefix length. `VARCHAR(n)` and
/// `VARBINARY(n)` are neither, however long they are, which is why this asks
/// what the column renders as rather than what its ColumnType says.
[[nodiscard]] bool renders_as_lob(const Column& column) {
    if (!column.allowed.empty()) {
        return false;  // an ENUM, whatever its ColumnType
    }
    if (column.type == ColumnType::text) {
        return !column.max_length || *column.max_length > max_varchar_length;
    }
    if (column.type == ColumnType::blob) {
        return !column.max_length || *column.max_length > max_varbinary_length;
    }
    return false;
}

/// What one column costs inside an index entry: text at utf8mb4's four bytes
/// a character, binary at one a byte. Absent when the column cannot be
/// indexed whole at all.
[[nodiscard]] std::optional<int> index_key_bytes(const Column& column) {
    if (!column.allowed.empty()) {
        // An enumeration is stored as its position, not its text: one byte up
        // to 255 values and two beyond. Treating it as the text it renders
        // from would call a perfectly indexable column unindexable.
        return column.allowed.size() <= 255 ? 1 : 2;
    }

    if (is_integer(column.type)) {
        return integer_width(column.type);
    }

    switch (column.type) {
        case ColumnType::boolean:   return 1;
        case ColumnType::real32:    return 4;
        case ColumnType::real:      return 8;
        case ColumnType::decimal:
            // Four decimal digits to nine bytes, plus a partial group.
            // InnoDB's own packing, and the reason a DECIMAL is so much
            // cheaper to index than its digit count suggests.
            return (column.precision.value_or(10) / 9) * 4 +
                   (column.precision.value_or(10) % 9 + 1) / 2 + 1;
        case ColumnType::date:      return 3;
        case ColumnType::timestamp: return 8;  // DATETIME(6)
        case ColumnType::text:
            return column.max_length ? std::optional<int>{*column.max_length * 4}
                                     : std::nullopt;
        case ColumnType::blob:
            // `BINARY(n)` and `VARBINARY(n)` index like any other column, at n
            // bytes -- a UUID key is sixteen. Only past the cut-over, where the
            // column renders as a BLOB variant, does it stop being indexable
            // whole. This used to answer "never" for every blob, which refused
            // a BINARY(16) key both servers build without a murmur.
            return !renders_as_lob(column) ? std::optional<int>{*column.max_length}
                                           : std::nullopt;
        default:
            return std::nullopt;
    }
}

/// The name a column's type is fingerprinted under on this engine.
///
/// On the MySQL family, its own: every type Schemata has is a different
/// column there. On SQLite, one name for each set of types SQLite is given
/// identically and the differ compares as one. Every signed integer width is
/// `INTEGER` (sql/ddl.cpp, STRICT or not), and so is every unsigned one, with
/// `CHECK (col >= 0)` beside it that depends on the signedness and never on
/// the width; `comparable_type` folds them all, and the signedness is
/// compared on its own (`sqlite_signedness_differs`, `with_model_signedness`),
/// which is why the two stay apart here. `real32` and `real` are both `REAL`,
/// and a date and a timestamp are both `TEXT` with no CHECK, folded alike.
///
/// The name each set hashes under is the type a model most often already
/// uses, so a model of int64, uint64, real and timestamp columns hashes as it
/// always did. Not boolean, which is `INTEGER` too but not an integer to the
/// emitter -- an identity key is spelled inline only for an integer -- nor
/// text, whose collation a rebuild carries where a date's it does not.
[[nodiscard]] std::string_view fingerprinted_type(ColumnType type, Dialect dialect) {
    if (is_mysql_family(dialect)) {
        return to_string(type);
    }
    if (is_integer(type)) {
        return to_string(is_unsigned(type) ? ColumnType::uint64 : ColumnType::int64);
    }
    switch (type) {
        case ColumnType::real32: return to_string(ColumnType::real);
        case ColumnType::date:   return to_string(ColumnType::timestamp);
        default:                 return to_string(type);
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Table
// ---------------------------------------------------------------------------

const Column* Table::find_column(std::string_view wanted) const {
    const auto it = std::find_if(columns.begin(), columns.end(),
                                 [&](const Column& c) { return c.name == wanted; });
    return it == columns.end() ? nullptr : &*it;
}

const Navigation* Table::find_navigation(const MemberKey& key) const {
    const auto it = std::find_if(navigations.begin(), navigations.end(),
                                 [&](const Navigation& n) { return n.member == key; });
    return it == navigations.end() ? nullptr : &*it;
}

const Column* Table::find_member(const MemberKey& key) const {
    const auto it = std::find_if(columns.begin(), columns.end(),
                                 [&](const Column& c) { return c.member == key; });
    return it == columns.end() ? nullptr : &*it;
}

std::vector<const Column*> Table::key_columns() const {
    std::vector<const Column*> keys;
    for (const auto& c : columns) {
        if (c.primary_key) {
            keys.push_back(&c);
        }
    }
    return keys;
}

// ---------------------------------------------------------------------------
// Model
// ---------------------------------------------------------------------------

const Table* Model::find(std::type_index entity) const {
    const auto it = std::find_if(tables_.begin(), tables_.end(),
                                 [&](const Table& t) { return t.entity == entity; });
    return it == tables_.end() ? nullptr : &*it;
}

const Table* Model::find_table(std::string_view wanted) const {
    const auto it = std::find_if(tables_.begin(), tables_.end(),
                                 [&](const Table& t) { return t.name == wanted; });
    return it == tables_.end() ? nullptr : &*it;
}

Model& Model::add_table(Table table) {
    tables_.push_back(std::move(table));
    resolve_references();
    return *this;
}

void Model::resolve_references() {
    for (auto& table : tables_) {
        for (auto& fk : table.foreign_keys) {
            if (!fk.referenced_table.empty()) {
                // Resolved already, or declared with references(), which
                // names its target outright -- and leaves the constraint
                // unnamed until the table's own name is certain.
                if (fk.name.empty()) {
                    fk.name = generated_identifier(
                        detail::format("FK_{}_{}_{}", table.name, fk.referenced_table,
                                       fk.columns.empty() ? "" : fk.columns.front()),
                        Dialect::mysql);
                }
                continue;
            }
            // A key added by add_table() has no entity to resolve from, and
            // every such table shares the same empty one -- matching on it
            // would point the key at whichever of them came first.
            if (fk.referenced_entity == std::type_index(typeid(void))) {
                continue;
            }
            const Table* target = find(fk.referenced_entity);
            if (target == nullptr) {
                continue;  // may be registered later; validate() reports it if not
            }

            fk.referenced_table = target->name;
            for (const Column* key : target->key_columns()) {
                fk.referenced_columns.push_back(key->name);
            }

            if (fk.name.empty()) {
                // Portable by construction: the same limit on every engine,
                // so the name does not depend on which one this model meets.
                fk.name = generated_identifier(
                    detail::format("FK_{}_{}_{}", table.name, target->name,
                                   fk.columns.empty() ? "" : fk.columns.front()),
                    Dialect::mysql);
            }
        }
    }
}

std::string Model::fingerprint(Dialect dialect) const {
    // Tables are hashed in name order rather than declaration order: the
    // order entities were registered in is not a property of the schema.
    std::vector<const Table*> ordered;
    ordered.reserve(tables_.size());
    for (const auto& t : tables_) {
        ordered.push_back(&t);
    }
    std::sort(ordered.begin(), ordered.end(),
              [](const Table* a, const Table* b) { return a->name < b->name; });

    detail::Fnv1a h;

    // The rules a live schema is read and compared by. A recorded fingerprint
    // says the database was found in line with this model under the rules of
    // the release that recorded it; change the rules -- a column read
    // differently, a property compared that was not -- and a database in line
    // under the old ones may not be under the new. Trusting the record then
    // has ensure_schema() skip the very drift verify_schema() reports, which
    // is how v0.1.0-rc.3's databases would have met a key read truthfully.
    //
    // Bump it with any such change. It costs each database one read of the
    // live schema, once, on the first run of the release that bumped it.
    //
    // 3: a foreign key is compared on the schema it references as well as the
    // table, so a key into `world.items` no longer matches a model's `items`.
    //
    // 4, on the MySQL family alone: an index standing under a foreign key's
    // name is compared where the model covers the key, so one a dump-restored
    // schema carries beside the declared index no longer passes as the
    // constraint's own. SQLite keeps no index for a key, reads and compares
    // as it did, and stays at 3: its fingerprints do not move.
    //
    // Not bumped for hashing per dialect (v0.1.0-rc.14): that changed what is
    // hashed, not how a schema is read or compared. What it gates below is
    // each left out only where its engine emits nothing, so a model using
    // none of it hashes exactly as it did, and only a database whose model
    // does use some is read once more.
    h.add(is_mysql_family(dialect) ? "rules 4" : "rules 3");

    for (const Table* table : ordered) {
        h.add("T");
        h.add(table->name);
        // Only when set, so a model that never says it hashes as it always
        // did and no database is read again for a feature it does not use --
        // and only on SQLite, which is the only engine that can be given it.
        // `) STRICT` is emitted nowhere else (sql/ddl.cpp), the rebuild that
        // makes a table STRICT is SQLite's alone (schema/differ.cpp), and the
        // guard that refuses one returns at once on the MySQL family
        // (schema/manage.cpp). Marking a table STRICT is therefore a line a
        // MySQL database could never hold, and asking it to read its schema
        // over one bought nothing.
        if (table->strict && dialect == Dialect::sqlite) {
            h.add("strict");
        }

        // Columns keep declaration order, because that is the order they are
        // created in and is visible in the database.
        for (const auto& c : table->columns) {
            h.add("C");
            h.add(c.name);
            // Under the name this engine can tell apart: see
            // `fingerprinted_type`. An int32 made an int64 changes nothing
            // SQLite is given, and reading its schema over one found nothing.
            h.add(fingerprinted_type(c.type, dialect));
            h.add(c.nullable ? "null" : "notnull");
            h.add(c.primary_key ? "pk" : "");
            h.add(c.identity ? "id" : "");
            h.add(c.unique ? "uq" : "");
            // A blob's length reaches no SQLite table: it is a bare `BLOB`
            // there, and `type_matches` compares a length on the MySQL family
            // alone. A SQLite rebuild does read it -- to keep the live
            // column's own spelling of its type, and to call a change widening
            // or destructive -- but only inside an operation some other
            // difference made, and that difference moves the hash itself. A
            // change to the length alone, read and diffed, proposes nothing.
            const bool on_sqlite = dialect == Dialect::sqlite;
            h.add(c.max_length && !(on_sqlite && c.type == ColumnType::blob)
                      ? std::to_string(*c.max_length)
                      : "");
            h.add(c.default_sql.value_or(""));

            // Everything else that reaches the database. Left out, a model
            // whose only change is .precision(3) to .precision(6) hashes the
            // same as the one before it, and ensure_schema takes the fast
            // path past the very drift it was asked to heal.
            //
            // Two of them reach no SQLite table, and are left out there. A
            // blob's padding: SQLite declares every blob a bare `BLOB`, and
            // `comparable_fixed` is asked on the MySQL family alone. A
            // timestamp's digits: it is `TEXT` there, a default of the current
            // time is `CURRENT_TIMESTAMP` whatever they are, the on-update
            // trigger writes all six, and `type_matches` compares them on the
            // MySQL family alone, since comparing them anywhere else "would
            // report drift that no DDL could ever fix".
            h.add(c.fixed_length && !(on_sqlite && c.type == ColumnType::blob) ? "fixed" : "");
            h.add(c.precision && !(on_sqlite && c.type == ColumnType::timestamp)
                      ? std::to_string(*c.precision)
                      : "");
            h.add(c.scale ? std::to_string(*c.scale) : "");
            // Not just "onupdate". The text of the SQLite trigger standing in
            // for this clause changed -- keyed on the primary key rather than
            // on rowid, and moving a column that holds NULL -- and a database
            // an older release built carries the old one. Hashing the same
            // string as that release did would have ensure_schema trust the
            // recorded fingerprint, never read the schema, and never replace
            // it. Changing it costs one read of the live schema, once.
            h.add(c.on_update_now ? "onupdate-keyed" : "");
            h.add(c.collation);
            h.add(c.check.value_or(""));
            for (const auto& value : c.allowed) {
                h.add("V");
                h.add(value);
            }
        }

        // Table CHECKs keep declaration order, which is also the order they
        // are emitted in. They are hashed as written rather than normalised:
        // the fingerprint asks whether the model changed, and a model whose
        // CHECK was respelled did change even where the rule did not.
        for (const auto& check : table->checks) {
            h.add("K");
            h.add(check.name);
            h.add(check.expression);
        }
        // Only when there are any, like `strict`: nothing else hashes
        // differently for a feature it does not use.
        for (const auto& retired : table->retired_checks) {
            h.add("RK");
            h.add(retired);
        }

        // Indexes and foreign keys are hashed in name order: unlike columns,
        // the order they were declared in has no meaning.
        std::vector<const Index*> indexes;
        for (const auto& i : table->indexes) {
            indexes.push_back(&i);
        }
        std::sort(indexes.begin(), indexes.end(),
                  [](const Index* a, const Index* b) { return a->name < b->name; });
        for (const Index* i : indexes) {
            h.add("I");
            h.add(i->name);
            h.add(i->unique ? "uq" : "");
            for (const auto& c : i->columns) {
                h.add(c);
            }
        }

        std::vector<const ForeignKey*> keys;
        for (const auto& f : table->foreign_keys) {
            keys.push_back(&f);
        }
        std::sort(keys.begin(), keys.end(),
                  [](const ForeignKey* a, const ForeignKey* b) { return a->name < b->name; });
        for (const ForeignKey* f : keys) {
            h.add("F");
            h.add(f->name);
            for (const auto& c : f->columns) {
                h.add(c);
            }
            // The alias and never the schema it is bound to, which is the
            // environment's: one model has to fingerprint the same in each of
            // them. Only when set, so every key into this schema hashes as it
            // always did.
            if (!f->referenced_schema.empty()) {
                h.add("S");
                h.add(f->referenced_schema);
            }
            // Only when set, as the alias: every owned key hashes as before.
            if (f->unowned) {
                h.add("U");
            }
            h.add(f->referenced_table);
            for (const auto& c : f->referenced_columns) {
                h.add(c);
            }
            h.add(to_sql(f->on_delete));
            h.add(to_sql(f->on_update));
        }
    }

    // The alias table, in a fixed order rather than declaration order.
    // Remapping "ci" from one engine name to another changes the schema as
    // surely as changing a column's type does, and the fast path has to
    // notice.
    //
    // This engine's entries alone. `Collations::find` matches the dialect as
    // well as the alias, so an entry naming another one can never become a
    // COLLATE clause here -- saying what "ci" means on SQLite is not a change
    // a MySQL database has any way of seeing, and reading its schema over one
    // was the whole of R44's complaint.
    std::vector<const Collations::Entry*> collations;
    collations.reserve(collations_.entries().size());
    for (const auto& entry : collations_.entries()) {
        if (entry.dialect != dialect) {
            continue;
        }
        collations.push_back(&entry);
    }
    std::sort(collations.begin(), collations.end(),
              [](const Collations::Entry* a, const Collations::Entry* b) {
                  return std::tie(a->alias, a->dialect) < std::tie(b->alias, b->dialect);
              });
    for (const Collations::Entry* entry : collations) {
        h.add("L");
        h.add(entry->alias);
        h.add(to_string(entry->dialect));
        h.add(entry->name);
    }

    // Only when set, so every model that sets none hashes as it always did.
    // "D2" since the default became something the differ checks: a database
    // an earlier release recorded under "D" is read once more, so a table it
    // created without the default is found and given it. "D3" since the
    // columns that name no collation are held to it too: a database rc.11
    // recorded under "D2" had its tables' defaults healed and their columns
    // left on the old one, and is read once more so they are moved.
    //
    // And only on the MySQL family, which is the only place it is emitted:
    // `CREATE TABLE ... COLLATE=` and `diff_table_default` both stand behind
    // `is_mysql_family`, and `modelled_collation` reaches the default only
    // there. SQLite has no table default to give, so naming one moves nothing
    // it could read back.
    if (is_mysql_family(dialect) && !collations_.table_default().empty()) {
        h.add("D3");
        h.add(collations_.table_default());
    }

    // Only when there are any, like a retired CHECK: a model that retires
    // nothing hashes as it always did. In name order, as tables are.
    std::vector<std::string> retired = retired_tables_;
    std::sort(retired.begin(), retired.end());
    for (const auto& name : retired) {
        h.add("RT");
        h.add(name);
    }

    return h.hex();
}

void Collations::add(std::string_view alias, Dialect dialect, std::string_view name) {
    if (alias.empty()) {
        throw schema_error("schemata: a collation alias cannot be empty");
    }
    if (const auto bad = collation_problem(name)) {
        // Thrown rather than collected, because this one is the injection
        // surface: a collation reaches the server as syntax and there is no
        // quoting that both families accept. Refusing at the boundary means
        // nothing downstream has to wonder whether it was checked.
        throw schema_error(detail::format("schemata: collation alias '{}' for {}: {}", alias,
                                          to_string(dialect), *bad));
    }

    for (auto& entry : entries_) {
        if (entry.alias == alias && entry.dialect == dialect) {
            entry.name = std::string{name};
            return;
        }
    }
    entries_.push_back(Entry{std::string{alias}, dialect, std::string{name}});
}

const std::string* Collations::find(std::string_view alias, Dialect dialect) const {
    for (const auto& entry : entries_) {
        if (entry.alias == alias && entry.dialect == dialect) {
            return &entry.name;
        }
    }
    return nullptr;
}

Model& Model::collation(std::string_view alias, Dialect dialect, std::string_view name) {
    collations_.add(alias, dialect, name);
    return *this;
}

Model& Model::default_collation(std::string_view alias) {
    collations_.set_table_default(alias);
    return *this;
}

Model& Model::retire_table(std::string_view name) {
    retired_tables_.emplace_back(name);
    return *this;
}

/// A name folded the way the engines fold it when deciding whether two are
/// the same.
///
/// Column names are case-insensitive on every engine here, and so are index
/// names, so `Foo` and `foo` in one table are not two columns -- they are one
/// column declared twice, and the model that does it fails at migration time
/// with a duplicate-name error from the server. validate() is documented to
/// catch exactly that class of thing before it gets there.
///
/// ASCII only, deliberately. Case folding beyond it is locale- and
/// collation-dependent and the engines do not agree about it; the accidental
/// duplicate this is here to catch is `Foo`/`foo`, not an eszett.
[[nodiscard]] std::string folded(std::string_view name);

/// Whether a key's referential action writes to its own columns.
///
/// Those are the actions the MySQL family will not have a CHECK watch:
/// `ON UPDATE CASCADE` rewrites the key when the parent's changes, and SET
/// NULL and SET DEFAULT overwrite it on either event. `ON DELETE CASCADE`
/// deletes the row instead of changing it, and the servers accept a CHECK on
/// its columns -- tried on MySQL 8.4 and MariaDB 12.3, which agree.
[[nodiscard]] std::string_view action_writing_columns(const ForeignKey& fk) {
    const auto writes = [](ReferentialAction a) {
        return a == ReferentialAction::set_null || a == ReferentialAction::set_default;
    };
    if (fk.on_update == ReferentialAction::cascade) {
        return "ON UPDATE CASCADE";
    }
    if (writes(fk.on_update)) {
        return fk.on_update == ReferentialAction::set_null ? "ON UPDATE SET NULL"
                                                           : "ON UPDATE SET DEFAULT";
    }
    if (writes(fk.on_delete)) {
        return fk.on_delete == ReferentialAction::set_null ? "ON DELETE SET NULL"
                                                           : "ON DELETE SET DEFAULT";
    }
    return {};
}

/// The columns of `table` a CHECK expression names, as declared, each once.
///
/// Read from its tokens: a bare word or a quoted identifier that is one of the
/// table's columns, unless a parenthesis follows it and makes it a function.
/// A literal saying a column's name is a literal -- read as the engine reads
/// one, a backslash escaping on the MySQL family. Qualified names reduce to
/// their last part, which is the column.
[[nodiscard]] std::vector<std::string> columns_named(std::string_view expression,
                                                     const Table& table, Dialect dialect) {
    std::map<std::string, std::string> columns;
    for (const auto& c : table.columns) {
        columns.emplace(folded(c.name), c.name);
    }

    const auto tokens = detail::tokenize(expression, is_mysql_family(dialect));
    std::vector<std::string> named;
    std::set<std::string>    seen;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const auto& token = tokens[i];
        if (token.kind != detail::SqlToken::Kind::word &&
            token.kind != detail::SqlToken::Kind::identifier) {
            continue;
        }
        if (token.kind == detail::SqlToken::Kind::word && i + 1 < tokens.size() &&
            detail::is_symbol(tokens[i + 1], "(")) {
            continue;
        }
        const auto column = columns.find(folded(token.text));
        if (column != columns.end() && seen.insert(column->first).second) {
            named.push_back(column->second);
        }
    }
    return named;
}

[[nodiscard]] std::string folded(std::string_view name) {
    std::string out(name);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

std::string detail::modelled_collation(const Column& column, const Collations& aliases,
                                       Dialect dialect) {
    if (!column.collation.empty()) {
        const std::string* name = aliases.find(column.collation, dialect);
        return name != nullptr ? *name : std::string{};
    }
    if (column.type != ColumnType::text || !is_mysql_family(dialect)) {
        return {};
    }
    const auto& alias = aliases.table_default();
    if (alias.empty()) {
        return {};
    }
    const std::string* name = aliases.find(alias, dialect);
    return name != nullptr ? *name : std::string{};
}

bool detail::same_collation(std::string_view a, std::string_view b) {
    return folded(a) == folded(b);
}

namespace {

/// A column list as a message shows it: `(a, b)`.
[[nodiscard]] std::string column_list(const std::vector<std::string>& names) {
    std::string out = "(";
    for (std::size_t i = 0; i < names.size(); ++i) {
        out += i == 0 ? "" : ", ";
        out += names[i];
    }
    return out + ")";
}

/// Whether `columns` are the first columns of `index`, in order, compared as
/// the engines compare column names.
[[nodiscard]] bool leads(const std::vector<std::string>& columns,
                         const std::vector<std::string>& index) {
    if (columns.empty() || columns.size() > index.size()) {
        return false;
    }
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (folded(columns[i]) != folded(index[i])) {
            return false;
        }
    }
    return true;
}

/// The problems `ValidateOptions` asks for, table by table.
void validate_opted(const std::vector<Table>& tables, const ValidateOptions& options,
                    std::vector<std::string>& problems) {
    for (const auto& table : tables) {
        if (options.unique_columns_not_null) {
            for (const auto& column : table.columns) {
                if (column.unique && column.nullable && !column.primary_key) {
                    problems.push_back(detail::format(
                        "table '{}': column '{}' is unique() and nullable, and a unique key "
                        "does not hold where its column is NULL -- any number of rows may "
                        "hold NULL there. Make it NOT NULL (a member that is not "
                        "std::optional), or leave ValidateOptions::unique_columns_not_null "
                        "off",
                        table.name, column.name));
                }
            }
            for (const auto& index : table.indexes) {
                if (!index.unique) {
                    continue;
                }
                std::vector<std::string> nullable;
                for (const auto& name : index.columns) {
                    const Column* column = table.find_column(name);
                    if (column != nullptr && column->nullable) {
                        nullable.push_back(column->name);
                    }
                }
                if (!nullable.empty()) {
                    problems.push_back(detail::format(
                        "table '{}': unique index '{}' on {} is over nullable column(s) {}, "
                        "and a unique key does not hold for a row holding NULL in one of "
                        "them -- any number of such rows may share the rest. Make them NOT "
                        "NULL, or leave ValidateOptions::unique_columns_not_null off",
                        table.name, index.name, column_list(index.columns),
                        column_list(nullable)));
                }
            }
        }

        if (options.foreign_keys_indexed) {
            std::vector<std::string> primary;
            for (const Column* key : table.key_columns()) {
                primary.push_back(key->name);
            }
            for (const auto& fk : table.foreign_keys) {
                bool indexed = leads(fk.columns, primary);
                for (const auto& index : table.indexes) {
                    indexed = indexed || leads(fk.columns, index.columns);
                }
                for (const auto& column : table.columns) {
                    indexed = indexed || (column.unique && leads(fk.columns, {column.name}));
                }
                if (!indexed) {
                    problems.push_back(detail::format(
                        "table '{}': foreign key '{}' on {} is not the leading columns of "
                        "any index the model declares, of the primary key, or of a unique() "
                        "column. InnoDB would make an index for it of its own, which the "
                        "model never names, and SQLite would scan '{}' for every parent row "
                        "deleted. Declare one -- indexed() on the column, or "
                        "e.index({{\"{}\"}}) -- or leave "
                        "ValidateOptions::foreign_keys_indexed off",
                        table.name, fk.name, column_list(fk.columns), table.name,
                        [&] {
                            std::string joined;
                            for (std::size_t i = 0; i < fk.columns.size(); ++i) {
                                joined += i == 0 ? "" : "\", \"";
                                joined += fk.columns[i];
                            }
                            return joined;
                        }()));
                }
            }
        }
    }
}

} // namespace

std::vector<std::string> Model::validate(Dialect dialect) const {
    return validate(dialect, ValidateOptions{});
}

std::vector<std::string> Model::validate(Dialect                dialect,
                                         const ValidateOptions& options) const {
    std::vector<std::string> problems;

    // Folded, like columns. SQLite compares table names without regard to
    // case, and so do MySQL and MariaDB wherever lower_case_table_names folds
    // them -- the default on Windows and macOS. A model declaring `ord_dup`
    // and `ORD_DUP` is one table declared twice there, and the second CREATE
    // TABLE fails; a model that only works on a Linux server is not one this
    // should pass. Folded name to the spelling that claimed it.
    std::map<std::string, std::string> seen_tables;

    // SQLite scopes a trigger name to the database, and the one standing in
    // for on_update_now is `trg_<table>_<column>_on_update` -- joined with an
    // underscore either part may contain, so two different columns can
    // generate one name. Folded name to the column that generated it.
    std::map<std::string, std::string> trigger_owners;

    // SQLite keeps indexes in a database-wide namespace, so two tables
    // cannot share an index name there even though MySQL allows it. The
    // generated names (IX_<table>_<column>, UX_<table>_<column>) carry the
    // table already, so this only catches a hand-written collision -- or one
    // produced by declaring properties before e.table(), which leaves the
    // table name empty in the generated name.
    std::set<std::string> seen_indexes;

    // Foreign key names, folded, to the table holding each. The MySQL family
    // keeps them unique across the schema.
    std::map<std::string, std::string> foreign_key_owners;

    // CHECK names, folded, to the CHECK that claimed each, in words. MySQL
    // keeps them unique across the schema, so on MySQL this spans every
    // table; MariaDB keeps them per table, as does this for SQLite, where a
    // CHECK is retired by its name.
    std::map<std::string, std::string> check_owners;

    /// Collation aliases with no mapping for this dialect: the first column
    /// that asked for each, and how many did.
    std::map<std::string, std::pair<std::string, std::size_t>> missing_collations;

    for (const auto& table : tables_) {
        if (const auto bad = identifier_problem(table.name, dialect)) {
            problems.push_back(detail::format("table '{}': {}", table.name, *bad));
        }

        // Prefixes somebody else owns. SQLite refuses to create a table whose
        // name starts `sqlite_`, in any case. `__schemata_` is this library's
        // own, and the reader leaves such tables out of every snapshot: a
        // model table there was created once and then never found again, so
        // every later run proposed a CREATE the engine refused. Both on every
        // dialect, so that a model does not pass on one engine and fail on the
        // next.
        if (const auto lowered = folded(table.name); lowered.starts_with("sqlite_")) {
            problems.push_back(detail::format(
                "table '{}': the prefix 'sqlite_' is reserved -- SQLite keeps it for its own "
                "tables and refuses to create one, whatever the case",
                table.name));
        } else if (lowered.starts_with("__schemata_")) {
            problems.push_back(detail::format(
                "table '{}': the prefix '__schemata_' is reserved -- Schemata keeps its own "
                "tables there and never reads such a table back as part of the schema",
                table.name));
        }
        if (const auto [claimed, fresh] = seen_tables.emplace(folded(table.name), table.name);
            !fresh) {
            if (claimed->second == table.name) {
                problems.push_back(
                    detail::format("table '{}' is mapped more than once", table.name));
            } else {
                problems.push_back(detail::format(
                    "tables '{}' and '{}' differ only in case. SQLite compares table names "
                    "without regard to case, and so do MySQL and MariaDB wherever "
                    "lower_case_table_names folds them, so these are one table declared "
                    "twice and the second CREATE TABLE fails",
                    claimed->second, table.name));
            }
        }

        if (table.columns.empty()) {
            problems.push_back(detail::format("table '{}' has no columns", table.name));
        }

        // A rename names a column the table no longer declares, and only one
        // column may claim it: two renamed from one name, or one renamed from
        // a name another still has, would each take the other's rows.
        std::map<std::string, std::string> renamed_froms;
        for (const auto& c : table.columns) {
            if (c.renamed_from.empty()) {
                continue;
            }
            if (const auto bad = identifier_problem(c.renamed_from, dialect)) {
                problems.push_back(detail::format("{}.{}: renamed_from('{}'): {}", table.name,
                                                  c.name, c.renamed_from, *bad));
            }
            const auto holder =
                std::find_if(table.columns.begin(), table.columns.end(), [&](const Column& other) {
                    return folded(other.name) == folded(c.renamed_from);
                });
            // The case-only check must run before the "still declared" check.
            if (folded(c.renamed_from) == folded(c.name)) {
                problems.push_back(detail::format(
                    "{}.{} is declared renamed from '{}', which differs from its name only in "
                    "case: column names compare without regard to case on every engine here, "
                    "so that is no rename -- drop renamed_from()",
                    table.name, c.name, c.renamed_from));
            } else if (holder != table.columns.end() && !holder->renamed_from.empty()) {
                problems.push_back(detail::format(
                    "{}.{} is declared renamed from '{}', which is itself declared renamed from "
                    "'{}': a chain of renames is not supported, since a database on the oldest "
                    "name could take either step first. Declare only the last step, from the "
                    "name the databases still have",
                    table.name, c.name, c.renamed_from, holder->renamed_from));
            } else if (holder != table.columns.end()) {
                problems.push_back(detail::format(
                    "{}.{} is declared renamed from '{}', which the table still declares as a "
                    "column (names compare without regard to case)",
                    table.name, c.name, c.renamed_from));
            }
            if (const auto [claimed, fresh] =
                    renamed_froms.emplace(folded(c.renamed_from), c.name);
                !fresh) {
                problems.push_back(detail::format(
                    "{}.{} and {}.{} are both declared renamed from '{}'; only one column "
                    "can take its rows",
                    table.name, claimed->second, table.name, c.name, c.renamed_from));
            }
        }

        std::set<std::string> seen_columns;
        int                   identity_count = 0;

        for (const auto& c : table.columns) {
            if (const auto bad = identifier_problem(c.name, dialect)) {
                problems.push_back(detail::format("{}.{}: {}", table.name, c.name, *bad));
            }
            if (c.check) {
                if (const auto bad = check_expression_problem(*c.check, dialect)) {
                    problems.push_back(
                        detail::format("CHECK on {}.{}: {}", table.name, c.name, *bad));
                }
            }
            if (!seen_columns.insert(folded(c.name)).second) {
                // Named rather than counted, because the two spellings are
                // not the same string and the caller has to be told which
                // pair the server will object to.
                problems.push_back(detail::format(
                    "{}.{} is declared more than once (column names are case-insensitive "
                    "on every engine here, so two that differ only in case are one column)",
                    table.name, c.name));
            }

            if (c.identity) {
                ++identity_count;
                if (!c.primary_key) {
                    problems.push_back(detail::format(
                        "{}.{} is an identity column but not part of the primary key",
                        table.name, c.name));
                }
                if (!is_integer(c.type)) {
                    problems.push_back(detail::format(
                        "{}.{} is an identity column but its type is {}; "
                        "only integers can be generated",
                        table.name, c.name, to_string(c.type)));
                }
            }

            if (c.primary_key && c.nullable) {
                // MySQL and MariaDB force a primary key column to NOT NULL
                // whatever the DDL asked for, so there the model and the live
                // schema can never agree. SQLite would take one -- a rowid
                // table's key does not imply NOT NULL -- but a model that
                // needs a NULL key is not portable, and a key that can be
                // NULL, twice, is not much of a key. The fix is in the
                // entity: drop the std::optional.
                problems.push_back(detail::format(
                    "{}.{} is part of the primary key but is declared nullable; "
                    "a key column cannot be std::optional",
                    table.name, c.name));
            }

            if (c.unique) {
                // The index backing a unique column is named at emit time,
                // so its name never passes through the checks below.
                const auto implied = implicit_unique_index_name(table.name, c.name);
                if (const auto bad = identifier_problem(implied, dialect)) {
                    problems.push_back(detail::format(
                        "{}.{} is unique, and the index name that implies ('{}') {}",
                        table.name, c.name, implied, *bad));
                }
            }

            // MySQL cannot give a TEXT or BLOB column a default. Not at any
            // version -- the manual allows one only "written as an
            // expression", and the parenthesised form is not usable here:
            // MySQL records the client connection's character set into it, so
            // information_schema reports the default back as `_cp850'x'` or
            // `_utf8mb4'x'` depending on how the connection was made. The
            // differ would then see a column that never matches its model and
            // propose the same change on every single run.
            //
            // MariaDB stores and returns a plain literal from 10.2.1, which
            // `ensure_schema` checks against the live server -- this rule only
            // covers what is impossible regardless of version.
            // An enumeration renders as ENUM(...) rather than TEXT and can
            // carry a default perfectly well, so `allowed` excuses it from
            // the rule below.
            // `DEFAULT NULL` is the exception: MySQL takes it on a TEXT or
            // BLOB column perfectly happily, because it is not storing a
            // value so much as saying there is none. Only a real default is
            // refused.
            const bool null_default =
                c.default_sql && (*c.default_sql == "NULL" || *c.default_sql == "null");

            if (dialect == Dialect::mysql && c.default_sql && !null_default &&
                renders_as_lob(c)) {
                problems.push_back(detail::format(
                    "{}.{} declares a default and renders as {}, which MySQL cannot "
                    "give a default at any version. Give the column a max_length so "
                    "it renders as {}, or drop the default and set the value on "
                    "insert",
                    table.name, c.name, c.type == ColumnType::blob ? "BLOB" : "TEXT",
                    c.type == ColumnType::blob ? "VARBINARY(n)" : "VARCHAR(n)"));
            }

            if (c.max_length && *c.max_length <= 0) {
                problems.push_back(detail::format("{}.{}: max_length must be positive",
                                                  table.name, c.name));
            }
            if (c.max_length && c.type != ColumnType::text && c.type != ColumnType::blob) {
                problems.push_back(detail::format(
                    "{}.{}: max_length applies to text and blob columns, but the type "
                    "is {}",
                    table.name, c.name, to_string(c.type)));
            }
            if (!c.allowed.empty()) {
                if (c.type != ColumnType::text) {
                    problems.push_back(detail::format(
                        "{}.{}: one_of() lists the values a text column accepts, but "
                        "the type is {}",
                        table.name, c.name, to_string(c.type)));
                }

                std::set<std::string>              seen;
                std::map<std::string, std::string> seen_folded;
                for (const auto& value : c.allowed) {
                    if (!seen.insert(value).second) {
                        problems.push_back(detail::format(
                            "{}.{}: one_of() lists '{}' twice; MySQL numbers an "
                            "enumeration by position, so a repeated value is two "
                            "different stored values that read back the same",
                            table.name, c.name, value));
                    } else if (const auto [twin, fresh] =
                                   seen_folded.emplace(folded(value), value);
                               !fresh && is_mysql_family(dialect)) {
                        // The servers compare ENUM members under the column's
                        // collation, and refuse the column (1291) when two are
                        // equal under it. SQLite's CHECK compares bytes and takes
                        // both. ASCII case is the part of every collation's
                        // equality that can be judged without the collation.
                        problems.push_back(detail::format(
                            "{}.{}: one_of() lists '{}' and '{}', which MySQL and MariaDB "
                            "compare as one value; they refuse an enumeration holding "
                            "both",
                            table.name, c.name, twin->second, value));
                    }
                    if (value.find('\0') != std::string::npos) {
                        // SQLite cuts the CREATE TABLE text at the NUL and fails;
                        // the MySQL family happens to store it. One rule for all
                        // three -- and the message spells the NUL out, where
                        // printing the value would cut the message short too.
                        std::string shown;
                        for (const char ch : value) {
                            shown += ch == '\0' ? std::string("\\0") : std::string(1, ch);
                        }
                        problems.push_back(detail::format(
                            "{}.{}: one_of() value '{}' contains a NUL character, which "
                            "SQLite cannot keep in a table's definition",
                            table.name, c.name, shown));
                        continue;
                    }
                    if (is_mysql_family(dialect) &&
                        std::any_of(value.begin(), value.end(), [](unsigned char byte) {
                            return byte >= 0xF0;
                        })) {
                        // An enumeration's values *are* its type, so they live
                        // in the schema metadata rather than in a column, and
                        // these servers describe that in utf8mb3. The value
                        // reads back as '?' and the column drifts for good.
                        problems.push_back(detail::format(
                            "{}.{}: one_of() value '{}' contains a character outside the "
                            "Basic Multilingual Plane, which MySQL and MariaDB cannot "
                            "describe in their own schema metadata",
                            table.name, c.name, value));
                    }
                    if (value.find('\'') != std::string::npos ||
                        value.find('\\') != std::string::npos) {
                        // The engines do not agree about escaping: MySQL treats
                        // a backslash as an escape character by default and
                        // SQLite does not, so the same literal would mean two
                        // different things in the two schemas.
                        problems.push_back(detail::format(
                            "{}.{}: one_of() value '{}' contains a quote or a "
                            "backslash. The engines escape those differently, so the "
                            "column would accept different values on each",
                            table.name, c.name, value));
                    }
                }
            }

            if (c.on_update_now && c.type != ColumnType::timestamp) {
                problems.push_back(detail::format(
                    "{}.{}: on_update_now() sets the column to the current time, but "
                    "the type is {}",
                    table.name, c.name, to_string(c.type)));
            }

            if (c.on_update_now && dialect == Dialect::sqlite) {
                // Refused rather than renamed. The reader recognises the
                // library's triggers by this name, so a new scheme would orphan
                // every trigger already in every database. What the collision
                // did instead was worse: a fresh build failed on "already
                // exists" for ever, and an existing one had the name reclaimed
                // back and forth between the two tables on every run, each time
                // leaving one of the columns no longer updating itself.
                const auto name  = on_update_trigger_name(table.name, c.name);
                const auto owner = detail::format("{}.{}", table.name, c.name);
                if (const auto [holder, fresh] = trigger_owners.emplace(folded(name), owner);
                    !fresh) {
                    problems.push_back(detail::format(
                        "{} and {} both declare on_update_now(), and on SQLite each is "
                        "kept by a trigger named '{}'. Trigger names are unique across a "
                        "SQLite database, so only one of the two could exist; rename one "
                        "of the columns or tables",
                        holder->second, owner, name));
                }
            }

            if (!c.collation.empty()) {
                if (c.type != ColumnType::text) {
                    // A collation decides how two values compare as text.
                    // Nothing else here is text: the MySQL family reports no
                    // collation at all for a number or a blob, so a model
                    // that asked for one could never match what it read back.
                    problems.push_back(detail::format(
                        "{}.{}: collation() applies to text columns, but the type is {}",
                        table.name, c.name, to_string(c.type)));
                } else if (collations_.find(c.collation, dialect) == nullptr) {
                    // Gathered rather than reported here. One alias can be
                    // worn by hundreds of columns and the fix is a single
                    // line, so a message per column would bury it.
                    auto& gap = missing_collations[c.collation];
                    if (gap.second == 0) {
                        gap.first = detail::format("{}.{}", table.name, c.name);
                    }
                    ++gap.second;
                }
            }

            if (c.type == ColumnType::decimal) {
                const int p = c.precision.value_or(default_decimal_precision);
                const int q = c.scale.value_or(0);

                if (p < 1) {
                    problems.push_back(detail::format(
                        "{}.{}: a decimal needs at least one digit of precision",
                        table.name, c.name));
                } else if (p > max_exact_decimal_digits) {
                    // The value travels through a double, which stops being
                    // reversible past 15 significant decimal digits. Storing
                    // a wider column would mean writing a number the library
                    // cannot read back, which is worse than refusing it.
                    problems.push_back(detail::format(
                        "{}.{} asks for a decimal of {} digits; a double carries {} "
                        "exactly and the value travels through one, so the digits "
                        "beyond that would not come back. Narrow the column, or hold "
                        "the value as text and do the arithmetic yourself",
                        table.name, c.name, p, max_exact_decimal_digits));
                }
                if (q < 0) {
                    problems.push_back(detail::format("{}.{}: a decimal scale cannot be "
                                                      "negative",
                                                      table.name, c.name));
                } else if (q > p) {
                    problems.push_back(detail::format(
                        "{}.{} asks for a decimal with {} digits after the point out "
                        "of {} in total; the scale cannot exceed the precision",
                        table.name, c.name, q, p));
                }
            } else if (c.scale) {
                problems.push_back(detail::format(
                    "{}.{}: a scale applies to a decimal column, but the type is {}",
                    table.name, c.name, to_string(c.type)));
            }

            if (c.type == ColumnType::timestamp && c.precision) {
                if (*c.precision < 0 || *c.precision > default_timestamp_precision) {
                    problems.push_back(detail::format(
                        "{}.{} asks for {} fractional-second digits; the MySQL family "
                        "stores 0 to {} and schemata::timestamp holds {}",
                        table.name, c.name, *c.precision, default_timestamp_precision,
                        default_timestamp_precision));
                }
            } else if (c.precision && c.type != ColumnType::decimal) {
                problems.push_back(detail::format(
                    "{}.{}: a precision applies to a decimal or timestamp column, but "
                    "the type is {}",
                    table.name, c.name, to_string(c.type)));
            }

            if (c.fixed_length && !c.max_length) {
                problems.push_back(detail::format(
                    "{}.{} asks for a fixed length and declares no max_length; there "
                    "is no length to pad to. Add max_length, or drop fixed_length",
                    table.name, c.name));
            }
            if (c.fixed_length && c.max_length && *c.max_length > max_fixed_length) {
                // CHAR(n) and BINARY(n) stop at 255 on both servers, whatever a
                // varying column could hold. The bound used to be the VARCHAR
                // cut-over, so CHAR(16383) and BINARY(65532) passed here and
                // were refused at CREATE TABLE (1074). Silently dropping the
                // padding instead would be a column that is not what it says.
                problems.push_back(detail::format(
                    "{}.{} asks for a fixed length of {}, and a CHAR or BINARY column "
                    "can be at most {}. Drop fixed_length to have a varying column of "
                    "that length, or shorten it",
                    table.name, c.name, *c.max_length, max_fixed_length));
            }
        }

        // Both engines allow at most one generated column per table.
        if (identity_count > 1) {
            problems.push_back(detail::format(
                "table '{}' declares {} identity columns; at most one is supported",
                table.name, identity_count));
        }

        if (dialect == Dialect::sqlite && identity_count == 1 &&
            table.key_columns().size() > 1) {
            // SQLite spells a generated key as INTEGER PRIMARY KEY
            // AUTOINCREMENT on the column itself, which only exists for a
            // single-column key. With a composite key the keyword is simply
            // dropped, the column reads back as not generated, and the
            // resulting diff asks for a table rebuild that SQLite cannot do.
            problems.push_back(detail::format(
                "table '{}' has an identity column inside a composite primary key, "
                "which SQLite cannot express",
                table.name));
        }

        if (table.key_columns().empty()) {
            problems.push_back(detail::format(
                "table '{}' has no primary key; rows could not be updated or deleted "
                "by identity",
                table.name));
        }

        // An index entry the MySQL family cannot store as declared.
        //
        // Worth catching in the model rather than at migration time, because
        // the two servers fail differently and only one of them fails
        // loudly: MySQL refuses outright (1170 for an unbounded column, 1071
        // for an over-long key), while MariaDB accepts the statement and
        // quietly substitutes something else -- a hash index for a unique
        // one, a 768-byte prefix for the rest. Neither substitution is what
        // the model asked for, and neither shows up as drift afterwards,
        // since an index type and a prefix length are not part of the
        // snapshot.
        const auto check_key_length = [&](std::string_view             index_name,
                                          const std::vector<std::string>& columns) {
            if (!is_mysql_family(dialect)) {
                return;
            }

            int total = 0;
            for (const auto& name : columns) {
                const Column* c = table.find_column(name);
                if (c == nullptr) {
                    continue;  // already reported
                }
                const auto bytes = index_key_bytes(*c);
                if (!bytes) {
                    // Said as it is. A blob declaring a length past the
                    // VARBINARY cut-over has one; it renders as a BLOB variant
                    // anyway, and telling the caller to declare a length they
                    // already declared sends them looking in the wrong place.
                    const auto what =
                        c->type == ColumnType::blob && c->max_length
                            ? detail::format("a blob of up to {} bytes, which renders as a "
                                             "BLOB variant rather than VARBINARY",
                                             *c->max_length)
                            : detail::format("{} with no declared length",
                                             c->type == ColumnType::blob ? "a blob"
                                                                      : "unbounded text");
                    const auto fix = c->type == ColumnType::blob
                                         ? detail::format("a max_length of at most {}",
                                                          max_varbinary_length)
                                         : std::string("a max_length");
                    problems.push_back(detail::format(
                        "index '{}' covers '{}.{}', which is {}; MySQL refuses to index "
                        "one at all and MariaDB silently indexes something else. Give "
                        "the column {}, or leave it out of the index",
                        index_name, table.name, c->name, what, fix));
                    return;
                }
                total += *bytes;
            }

            if (total > innodb_max_key_bytes) {
                problems.push_back(detail::format(
                    "index '{}' on '{}' needs {} bytes an entry (four a character for "
                    "text, one a byte for binary), over InnoDB's {}-byte limit; MySQL "
                    "refuses it and MariaDB silently indexes something else. Shorten "
                    "the columns or index fewer of them",
                    index_name, table.name, total, innodb_max_key_bytes));
            }
        };

        // The primary key is an index too, and the commonest place to put a
        // string that turns out to have no length.
        {
            std::vector<std::string> key_names;
            for (const Column* c : table.key_columns()) {
                key_names.push_back(c->name);
            }
            if (!key_names.empty()) {
                check_key_length("PRIMARY", key_names);
            }
        }

        for (const auto& c : table.columns) {
            if (c.unique) {
                check_key_length(implicit_unique_index_name(table.name, c.name), {c.name});
            }
        }

        for (const auto& check : table.checks) {
            if (const auto bad = identifier_problem(check.name, dialect)) {
                problems.push_back(detail::format("CHECK on '{}': {}", table.name, *bad));
            }
            if (const auto bad = check_expression_problem(check.expression, dialect)) {
                problems.push_back(
                    detail::format("CHECK '{}' on '{}': {}", check.name, table.name, *bad));
            }
        }

        // Two CHECKs of one name: a column's own, named CK_<table>_<column>
        // -- which `a_b.c` and `a.b_c` both generate -- or one given its
        // name. The server refuses the second CREATE or ADD CONSTRAINT partway
        // through a run, the statements before it committed; SQLite takes both
        // and leaves `retire_check()` unable to tell them apart.
        if (dialect != Dialect::mysql) {
            check_owners.clear();
        }
        const auto claim_check = [&](const std::string& name, const std::string& owner) {
            if (name.empty()) {
                return;
            }
            const auto [holder, fresh] = check_owners.emplace(folded(name), owner);
            if (fresh) {
                return;
            }
            problems.push_back(detail::format(
                "{} and {} are both named '{}'; {}. Give the table's CHECK another name, or "
                "rename the column or table a column's own CHECK is named after "
                "(CK_<table>_<column>)",
                holder->second, owner, name,
                dialect == Dialect::mysql
                    ? "MySQL keeps a CHECK's name unique across the schema and refuses the "
                      "second (3822)"
                : dialect == Dialect::mariadb
                    ? "MariaDB keeps a CHECK's name unique within its table and refuses the "
                      "second (1826)"
                    : "a CHECK is retired by its name, and two of one name in a table cannot "
                      "be told apart"));
        };
        // A column's own CHECK is named only on the MySQL family; SQLite's
        // CREATE TABLE writes it unnamed beside its column, where no name can
        // collide with anything.
        for (const auto& c : table.columns) {
            if (c.check && is_mysql_family(dialect)) {
                claim_check(column_check_name(table.name, c.name),
                            detail::format("the CHECK on {}.{}", table.name, c.name));
            }
        }
        for (const auto& check : table.checks) {
            claim_check(check.name,
                        detail::format("CHECK '{}' on '{}'", check.name, table.name));
        }

        // Columns the MySQL family will not let a CHECK name, which it
        // otherwise says only when CREATE TABLE fails: an AUTO_INCREMENT
        // column (MySQL 3818), and a column a foreign key's action writes to
        // (MySQL 3823). MariaDB refuses both as well, as 1901.
        if (is_mysql_family(dialect)) {
            std::map<std::string, std::string> barred;
            for (const auto& c : table.columns) {
                if (c.identity) {
                    barred.emplace(folded(c.name),
                                   "is AUTO_INCREMENT, which the MySQL family will not have "
                                   "a CHECK read (MySQL 3818, MariaDB 1901)");
                }
            }
            for (const auto& fk : table.foreign_keys) {
                const auto action = action_writing_columns(fk);
                if (action.empty()) {
                    continue;
                }
                for (const auto& column : fk.columns) {
                    barred.emplace(
                        folded(column),
                        detail::format(
                            "is written by foreign key '{}' {}, and the MySQL family "
                            "will not have a CHECK watch a column a referential "
                            "action writes to (MySQL 3823, MariaDB 1901). Make the "
                            "action RESTRICT or NO ACTION -- ON DELETE CASCADE is "
                            "allowed -- or drop the rule",
                            fk.name, action));
                }
            }

            const auto refuse_barred = [&](std::string_view expression, const std::string& what) {
                for (const auto& column : columns_named(expression, table, dialect)) {
                    const auto reason = barred.find(folded(column));
                    if (reason != barred.end()) {
                        problems.push_back(detail::format("{} names '{}', which {}", what,
                                                          column, reason->second));
                    }
                }
            };
            if (!barred.empty()) {
                for (const auto& c : table.columns) {
                    if (c.check) {
                        refuse_barred(*c.check, detail::format("the CHECK on {}.{}",
                                                               table.name, c.name));
                    }
                }
                for (const auto& check : table.checks) {
                    refuse_barred(check.expression, detail::format("CHECK '{}' on '{}'",
                                                                   check.name, table.name));
                }
            }
        }

        for (const auto& index : table.indexes) {
            check_key_length(index.name, index.columns);

            if (const auto bad = identifier_problem(index.name, dialect)) {
                problems.push_back(detail::format("index '{}': {}", index.name, *bad));
            }
            // SQLite only. Index names are per-database there and per-table
            // on the MySQL family, so `idx_ts` on four tables is ordinary in
            // a MySQL schema and impossible in a SQLite one. Refusing it
            // everywhere would mean a model scaffolded from a real MySQL
            // database could not be applied back to the database it came
            // from, which is too high a price for a portability warning.
            if (dialect == Dialect::sqlite && !seen_indexes.insert(folded(index.name)).second) {
                problems.push_back(detail::format(
                    "index '{}' on '{}' shares its name with another index; SQLite "
                    "keeps index names unique across the whole database, where the "
                    "MySQL family keeps them unique only within a table. Rename it to "
                    "something like '{}_{}' if this model has to run on SQLite too",
                    index.name, table.name, table.name, index.name));
            }
            if (index.columns.empty()) {
                problems.push_back(detail::format("index '{}' names no columns", index.name));
            }
            for (const auto& column : index.columns) {
                if (table.find_column(column) == nullptr) {
                    problems.push_back(detail::format(
                        "index '{}' names column '{}', which {} does not have",
                        index.name, column, table.name));
                }
            }
        }

        // Navigations reach no schema, so nothing here can cause drift --
        // but every one of these mistakes would otherwise wait until someone
        // called include() and then throw from inside a query.
        for (const auto& nav : table.navigations) {
            const Table* target = find(nav.target);
            if (target == nullptr) {
                // Not a problem with the model. A navigation reaches no
                // schema, so a model that maps only one side of a
                // relationship is a perfectly ordinary narrow model -- the
                // missing entity costs nothing until something calls
                // include(), which says so there.
                continue;
            }

            // A collection hangs off the principal and its key lives on the
            // target; a reference is the other way round.
            const Table& dependent = nav.collection ? *target : table;
            const Table& principal = nav.collection ? table : *target;

            if (dependent.find_member(nav.foreign_key) == nullptr) {
                problems.push_back(detail::format(
                    "the foreign key behind navigation '{}' on '{}' is not mapped as a "
                    "column of '{}'; declare it with prop() first",
                    nav.name, table.name, dependent.name));
                continue;
            }

            if (principal.key_columns().size() != 1) {
                problems.push_back(detail::format(
                    "navigation '{}' on '{}' matches against '{}', whose primary key is "
                    "{} column(s); include() can only follow a single-column key",
                    nav.name, table.name, principal.name, principal.key_columns().size()));
            }
        }

        for (const auto& fk : table.foreign_keys) {
            if (fk.referenced_table.empty()) {
                problems.push_back(detail::format(
                    "table '{}' has a foreign key on '{}' whose target entity is not "
                    "registered; add it to the model",
                    table.name, fk.columns.empty() ? "?" : fk.columns.front()));
                continue;
            }
            if (const auto bad = identifier_problem(fk.name, dialect)) {
                problems.push_back(detail::format("foreign key '{}': {}", fk.name, *bad));
            }
            // A constraint name is unique across a whole schema on the MySQL
            // family, not within a table, and the second CREATE naming one is
            // refused (1826). SQLite keeps no name for a key at all.
            if (is_mysql_family(dialect) && !fk.name.empty()) {
                if (const auto [holder, fresh] =
                        foreign_key_owners.emplace(folded(fk.name), table.name);
                    !fresh) {
                    problems.push_back(detail::format(
                        "foreign key '{}' on '{}' has the name of one on '{}'; MySQL and "
                        "MariaDB keep a constraint name unique across the schema. Give one "
                        "of them another with constraint_name()",
                        fk.name, table.name, holder->second));
                }
            }

            const bool elsewhere = !fk.referenced_schema.empty();
            const auto target_name =
                elsewhere ? detail::format("{}.{}", fk.referenced_schema, fk.referenced_table)
                          : fk.referenced_table;

            if (elsewhere && dialect != Dialect::mysql) {
                // SQLite can reference a table in an attached database only by
                // an unqualified name, and enforces nothing across two files.
                // MariaDB would take the key; Schemata does not read or compare
                // one there yet, and a key it cannot compare drifts for ever.
                problems.push_back(detail::format(
                    "foreign key '{}' on '{}' references '{}' in schema '{}'; a key into "
                    "another schema is supported on MySQL only, and this model is being "
                    "checked for {}",
                    fk.name, table.name, fk.referenced_table, fk.referenced_schema,
                    to_string(dialect)));
            }

            if (fk.columns.empty()) {
                problems.push_back(
                    detail::format("foreign key '{}' on '{}' names no columns", fk.name, table.name));
            }
            for (const auto& name : fk.columns) {
                if (table.find_column(name) == nullptr) {
                    problems.push_back(detail::format(
                        "foreign key '{}' names column '{}', which {} does not have", fk.name,
                        name, table.name));
                }
            }

            if (fk.referenced_columns.empty()) {
                problems.push_back(
                    elsewhere
                        ? detail::format("foreign key '{}' references '{}' and names none of "
                                         "its columns",
                                         fk.name, target_name)
                        : detail::format("foreign key '{}' references '{}', which has no "
                                         "primary key",
                                         fk.name, fk.referenced_table));
            } else if (fk.columns.size() != fk.referenced_columns.size()) {
                problems.push_back(detail::format(
                    "foreign key '{}' has {} column(s) but references {} on '{}'; a key "
                    "needs one referenced column for each of its own",
                    fk.name, fk.columns.size(), fk.referenced_columns.size(), target_name));
            }

            // A key into this schema by name -- references() with no schema, or
            // a table built at run time -- has only the name to go on, so the
            // name has to be one of this model's tables. One from belongs_to
            // was resolved from the entity and cannot miss.
            // A key into a table another model owns (SCH-0054) has only the
            // live table to be checked against, which ensure_schema() does.
            // It must not be one of this model's tables, and is never into
            // another schema.
            // Folded as the differ folds table names: a folding server, or
            // SQLite, takes `Accounts` and `accounts` for one table.
            const auto same_name = [](std::string_view a, std::string_view b) {
                return a.size() == b.size() &&
                       std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                           const auto low = [](char c) {
                               return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a')
                                                           : c;
                           };
                           return low(x) == low(y);
                       });
            };
            if (fk.unowned) {
                if (elsewhere) {
                    problems.push_back(detail::format(
                        "foreign key '{}' on '{}' is declared unowned and names schema '{}'; "
                        "references_unowned() is for a table of this same database only",
                        fk.name, table.name, fk.referenced_schema));
                } else if (fk.referenced_table.empty()) {
                    problems.push_back(detail::format(
                        "foreign key '{}' on '{}' is declared unowned and names no table",
                        fk.name, table.name));
                } else if (std::ranges::any_of(tables_, [&](const Table& t) {
                               return same_name(t.name, fk.referenced_table);
                           })) {
                    problems.push_back(detail::format(
                        "foreign key '{}' on '{}' references '{}' as unowned, but this model "
                        "maps '{}'. Reference it with references() or belongs_to",
                        fk.name, table.name, fk.referenced_table, fk.referenced_table));
                } else if (std::ranges::any_of(retired_tables_, [&](const std::string& r) {
                               return same_name(r, fk.referenced_table);
                           })) {
                    problems.push_back(detail::format(
                        "foreign key '{}' on '{}' references '{}' as unowned, and this model "
                        "retires '{}'; a table another model owns is not this one's to drop",
                        fk.name, table.name, fk.referenced_table, fk.referenced_table));
                }
            } else if (!elsewhere) {
                if (const Table* target = find_table(fk.referenced_table); target == nullptr) {
                    problems.push_back(detail::format(
                        "foreign key '{}' on '{}' references table '{}', which this model "
                        "does not map. A key into another schema names it: "
                        "references(columns, \"<schema alias>\", \"{}\", ...)",
                        fk.name, table.name, fk.referenced_table, fk.referenced_table));
                } else {
                    for (const auto& name : fk.referenced_columns) {
                        if (target->find_column(name) == nullptr) {
                            problems.push_back(detail::format(
                                "foreign key '{}' references column '{}', which {} does not "
                                "have",
                                fk.name, name, target->name));
                        }
                    }
                }
            }

            // The two ends of a text key have to compare text the same way,
            // or the server refuses the key (3780) -- at CREATE TABLE, or
            // partway through a run that moves one of them. Judged from the
            // model: each column's own collation, or the model's default where
            // it names none. A column the model leaves to its table's default
            // is the server's to judge. A key into another schema is judged
            // against the model bound to it, where the caller passes one; see
            // `SchemaBinding::model`.
            if (is_mysql_family(dialect) && !elsewhere &&
                fk.columns.size() == fk.referenced_columns.size()) {
                if (const Table* target = find_table(fk.referenced_table); target != nullptr) {
                    for (std::size_t i = 0; i < fk.columns.size(); ++i) {
                        const Column* local  = table.find_column(fk.columns[i]);
                        const Column* remote = target->find_column(fk.referenced_columns[i]);
                        if (local == nullptr || remote == nullptr ||
                            local->type != ColumnType::text ||
                            remote->type != ColumnType::text) {
                            continue;
                        }
                        const auto mine =
                            detail::modelled_collation(*local, collations_, dialect);
                        const auto theirs =
                            detail::modelled_collation(*remote, collations_, dialect);
                        if (mine.empty() || theirs.empty() ||
                            detail::same_collation(mine, theirs)) {
                            continue;
                        }
                        problems.push_back(detail::format(
                            "foreign key '{}' pairs {}.{}, collated {}, with {}.{}, collated "
                            "{}; {} refuses a key whose two sides compare text differently "
                            "({}). Give both columns the same collation()",
                            fk.name, table.name, local->name, mine, target->name, remote->name,
                            theirs, dialect == Dialect::mysql ? "MySQL" : "MariaDB",
                            dialect == Dialect::mysql ? "3780" : "1005, errno 150"));
                    }
                }
            }

            if (is_mysql_family(dialect) &&
                (fk.on_delete == ReferentialAction::set_default ||
                 fk.on_update == ReferentialAction::set_default)) {
                // InnoDB parses SET DEFAULT and then rejects it, so the
                // CREATE TABLE fails outright. It is legal on SQLite.
                problems.push_back(detail::format(
                    "foreign key '{}' asks for SET DEFAULT, which InnoDB does not "
                    "support",
                    fk.name));
            }

            // SET NULL against a non-nullable column fails at write time, not
            // at migration time, which makes it worth catching here.
            if (fk.on_delete == ReferentialAction::set_null ||
                fk.on_update == ReferentialAction::set_null) {
                for (const auto& name : fk.columns) {
                    const Column* c = table.find_column(name);
                    if (c != nullptr && !c->nullable) {
                        problems.push_back(detail::format(
                            "foreign key '{}' uses SET NULL but {}.{} is not nullable; "
                            "declare the member as std::optional",
                            fk.name, table.name, name));
                    }
                }
            }
        }
    }

    // The table default, on the servers only: SQLite has no such thing. It
    // follows DEFAULT CHARSET=utf8mb4 in the statement, where a collation of
    // another character set is refused (1253).
    if (const auto& alias = collations_.table_default();
        !alias.empty() && is_mysql_family(dialect)) {
        const std::string* name = collations_.find(alias, dialect);
        if (name == nullptr) {
            problems.push_back(detail::format(
                "the model's default collation '{}' is not mapped for {}. Declare it with "
                "model.collation(\"{}\", Dialect::{}, \"<the engine's own name>\")",
                alias, to_string(dialect), alias, to_string(dialect)));
        } else if (!folded(*name).starts_with("utf8mb4_")) {
            problems.push_back(detail::format(
                "the model's default collation '{}' is '{}' on {}, which is not a utf8mb4 "
                "collation; every table is created DEFAULT CHARSET=utf8mb4, and the server "
                "refuses a collation of another character set beside it",
                alias, *name, to_string(dialect)));
        }
    }

    // The loud gap. Falling back to the engine's default here would be
    // Schemata deciding that NOCASE is close enough to utf8mb4_0900_ai_ci --
    // true for ASCII text, false for anything else, and not a claim a library
    // can make about someone else's data. One message per alias, naming a
    // column that wants it and the line that would answer it.
    for (const auto& [alias, gap] : missing_collations) {
        problems.push_back(detail::format(
            "collation '{}' is asked for by {} column(s), first {}, and this model does "
            "not map it for {}. Declare it with "
            "model.collation(\"{}\", Dialect::{}, \"<the engine's own name>\") -- "
            "Schemata will not guess one, because whether two engines' collations agree "
            "depends on what is in the column rather than on the engines",
            alias, gap.second, gap.first, to_string(dialect), alias, to_string(dialect)));
    }

    // Retired tables: each a name a table could have, retired once, and not
    // one the model still declares -- which would have it both built and
    // dropped. Folded, as table names are compared.
    std::map<std::string, std::string> retired;
    for (const auto& name : retired_tables_) {
        if (const auto bad = identifier_problem(name, dialect)) {
            problems.push_back(detail::format("retired table '{}': {}", name, *bad));
            continue;
        }
        if (const auto lowered = folded(name);
            lowered.starts_with("sqlite_") || lowered.starts_with("__schemata_")) {
            problems.push_back(detail::format(
                "retired table '{}': the prefixes 'sqlite_' and '__schemata_' are SQLite's "
                "and Schemata's own, and no table of theirs is a model's to drop",
                name));
            continue;
        }
        if (const auto [claimed, fresh] = retired.emplace(folded(name), name); !fresh) {
            const auto also = claimed->second == name
                                  ? std::string{}
                                  : detail::format(" (as '{}' too)", claimed->second);
            problems.push_back(
                detail::format("table '{}' is retired more than once{}", name, also));
            continue;
        }
        if (const auto declared = seen_tables.find(folded(name));
            declared != seen_tables.end()) {
            problems.push_back(detail::format(
                "table '{}' is retired and declared both: a retired table is dropped, and a "
                "declared one built. Remove one of the two",
                declared->second));
        }
    }

    validate_opted(tables_, options, problems);
    return problems;
}

} // namespace schemata
