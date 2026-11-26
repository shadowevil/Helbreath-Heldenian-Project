#include <schemata/schema/differ.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <iterator>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <utility>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>
#include <schemata/sql/ddl.h>

#include "core/format.h"
#include "differ_detail.h"
#include "model/collation_detail.h"
#include "sql/check_expr.h"
#include "sql/tokens.h"

namespace schemata {
namespace {

/// Every index the model implies for a table.
///
/// Includes the unique indexes implied by columns marked `unique()`, because
/// that is how the emitter writes them and how both engines report them back.
/// Comparing the two sets only works if both are built the same way.
[[nodiscard]] std::vector<Index> desired_indexes(const Table& table) {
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

/// The declared length as the snapshot would record it.
///
/// Several different lengths render as the same type: on the MySQL family
/// anything between `max_varchar_length` and `max_text_length` is plain
/// `TEXT`, which the reader can only report as unbounded, and a column with
/// `one_of()` renders as `ENUM` whatever length it asked for. Folding the
/// model the same way the reader folds the server is what keeps a column that
/// was rendered exactly right from being reported as drift.
///
/// Past the `VARCHAR`/`VARBINARY` cut-over the server keeps a size variant,
/// not the length that chose it, and the reader has exactly three answers:
/// no length for `TEXT` and `BLOB`, `max_mediumtext_length` for the medium
/// variants and `max_declarable_length` for the long ones. Both types fold
/// onto those three the same way. Covering only some of the ranges -- as this
/// once did, for a medium blob alone -- left every other length comparing a
/// number the reader can never report, and proposing a destructive `MODIFY`
/// to the type the column already had on every run.
[[nodiscard]] std::optional<int> comparable_length(const Column& column) {
    if (!column.allowed.empty()) {
        // An enumeration is its values: on the engines where a length is
        // compared at all this renders as ENUM, which declares none, so the
        // reader has none to report. A model that also asked for a length
        // would be comparing 16 against nothing on every run, and the
        // statement healing it rewrites the table without ever settling.
        return std::nullopt;
    }
    if (!column.max_length) {
        return std::nullopt;
    }

    const bool text = column.type == ColumnType::text;
    const bool blob = column.type == ColumnType::blob;
    if (!text && !blob) {
        return column.max_length;
    }

    const int length = *column.max_length;
    if (length <= (text ? max_varchar_length : max_varbinary_length)) {
        return length;  // VARCHAR(n) or VARBINARY(n), which report n
    }
    if (length <= max_text_length) {
        return std::nullopt;  // TEXT or BLOB, which declare no length
    }
    if (length <= max_mediumtext_length) {
        return max_mediumtext_length;  // MEDIUMTEXT or MEDIUMBLOB
    }
    return max_declarable_length;  // LONGTEXT or LONGBLOB
}

/// Whether a rendered column pads its values, as the snapshot would say.
///
/// Only `CHAR(n)` and `BINARY(n)` pad, and neither goes past
/// `max_fixed_length`; above it the renderer declares the varying type, which
/// reads back unpadded. The bound used to be the `VARCHAR` cut-over instead,
/// which compared a padding the server could never have made.
[[nodiscard]] bool comparable_fixed(const Column& column) {
    const auto length = comparable_length(column);
    return column.fixed_length && length.has_value() && *length <= max_fixed_length;
}

/// A column, index or trigger name folded the way the engines compare them.
///
/// All three compare those names without regard to ASCII case, and
/// `Model::validate` already refuses two that differ only in case for exactly
/// that reason. Matching them byte for byte here as well turned `name`
/// becoming `Name` into an `ADD COLUMN` every engine refuses as a duplicate,
/// beside a drop that loses nothing -- on every run. ASCII only, as
/// `validate` does it: that is the fold the engines agree on.
[[nodiscard]] std::string ascii_lower(std::string_view name) {
    std::string out(name);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

[[nodiscard]] bool same_name(std::string_view a, std::string_view b) {
    return a.size() == b.size() && ascii_lower(a) == ascii_lower(b);
}

[[nodiscard]] bool same_names(const std::vector<std::string>& a,
                              const std::vector<std::string>& b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(),
                      [](const std::string& x, const std::string& y) {
                          return same_name(x, y);
                      });
}

/// The character set a collation belongs to, as its name says: what comes
/// before the first underscore. Every character set on both servers is named
/// without one -- `utf8mb4`, `utf8mb3`, `latin1`, `binary` -- and every
/// collation after its set, so `utf8mb4_0900_ai_ci` is utf8mb4's. Empty for
/// no collation.
[[nodiscard]] std::string character_set_of(std::string_view collation) {
    return std::string(collation.substr(0, collation.find('_')));
}

/// The collation any statement rewriting this column must carry.
///
/// Either what the model asked for, resolved to this engine's own name, or
/// -- when the model says nothing about it -- whatever the database already
/// had. The second half is not a nicety. `MODIFY COLUMN` resets a column to
/// the table default whenever the statement omits the collation, and the
/// SQLite rebuild regenerates `CREATE TABLE` from the model, so a value the
/// model does not carry is a value the next unrelated change destroys.
///
/// The same reasoning the rebuild already applies to triggers: Schemata does
/// not model them, so it puts them back exactly as it found them.
[[nodiscard]] std::string collation_for(const Column& column, const SnapshotColumn* live,
                                        const Collations& aliases, Dialect dialect) {
    if (column.collation.empty()) {
        // Carried forward only where it still means something. A column the
        // model has retyped away from text has no collation on any engine
        // here, and carrying the old one emits `BIGINT COLLATE utf8mb4_bin`
        // or -- worse, because MySQL rejects it outright -- a BLOB collated
        // as anything but `binary`. `validate()` already refuses a *declared*
        // collation on such a column; this is the same rule on the path that
        // does not go through the model.
        if (live != nullptr && column.type == ColumnType::text) {
            return live->collation;
        }
        return {};
    }

    const std::string* name = aliases.find(column.collation, dialect);
    if (name == nullptr) {
        // `validate()` reports this properly, naming the column and what to
        // declare. Reaching here means a diff was asked for without it, and
        // falling back to the engine's default is the one thing this must not
        // do quietly.
        throw schema_error(detail::format(
            "schemata: column '{}' asks for collation '{}', which this model does not "
            "map for {}; declare it with model.collation(\"{}\", Dialect::{}, ...)",
            column.name, column.collation, to_string(dialect), column.collation,
            to_string(dialect)));
    }
    return *name;
}

/// The collation the model expects a column already there to have, and so
/// the one a statement rewriting it carries.
///
/// What `collation_for` gives, except for a text column that names no
/// collation of its own in a model that gives a default
/// (`Model::default_collation`), on the MySQL family: that column is expected
/// to have the default. The server records a collation on every text column,
/// so one created under an earlier table default keeps it when the table's
/// default moves, and a table healed to the model's default still held its
/// columns on the old one -- where a fresh build of the same model gives them
/// the new. Text is every column that carries a collation here: `CHAR`,
/// `VARCHAR`, the `TEXT` sizes and an `ENUM`.
///
/// A new table's columns and a new column are left to take the table's
/// default as they are created, so nothing new is spelled differently: see
/// `table_collations` and `diff_columns`.
///
/// The model's half is `detail::modelled_collation`, which `Model::validate`
/// holds the two ends of a foreign key to as well.
[[nodiscard]] std::string expected_collation(const Column& column, const SnapshotColumn* live,
                                             const Collations& aliases, Dialect dialect) {
    if (column.collation.empty()) {
        // A default the model does not map is validate()'s to refuse, as for
        // the table default, and resolves to nothing here.
        if (auto name = detail::modelled_collation(column, aliases, dialect); !name.empty()) {
            return name;
        }
    }
    return collation_for(column, live, aliases, dialect);
}

/// The same, for every column of a table at once.
[[nodiscard]] ColumnCollations table_collations(const Table&         table,
                                                const SnapshotTable* live,
                                                const Collations&    aliases,
                                                Dialect              dialect) {
    // collation_for rather than expected_collation: a column that names no
    // collation is created with none, and takes the table's default -- the
    // model's, where it gives one -- as the server creates it.
    ColumnCollations out;
    for (const auto& column : table.columns) {
        const SnapshotColumn* existing =
            live != nullptr ? live->find_column(column.name) : nullptr;
        auto name = collation_for(column, existing, aliases, dialect);
        if (!name.empty()) {
            out.set(column.name, name);
        }
    }
    return out;
}

/// True when the model speaks for this column's collation and disagrees with
/// what the database has.
///
/// `resolved` is `expected_collation`'s answer for the column. The model
/// speaks for a column that declares a collation, and on the MySQL family for
/// a text column under the model's default; for any other `resolved` is what
/// the database already has, or nothing, and so never differs. A column that
/// says nothing in a model that gives no default is never compared, which is
/// what keeps every model written before collations existed -- which is all
/// of them -- from drifting the moment they arrive.
[[nodiscard]] bool collation_differs(std::string_view resolved, const SnapshotColumn& actual,
                                     Dialect dialect) {
    return !resolved.empty() && comparable_collation(resolved, dialect) !=
                                    comparable_collation(actual.collation, dialect);
}

/// The canonical form of `<column> >= 0`, the CHECK SQLite uses to mean
/// unsigned.
[[nodiscard]] std::string non_negative_rule(std::string_view column) {
    return detail::normalise_check(quote_identifier(column, Dialect::sqlite) + " >= 0");
}

/// Whether the model holds a member to that rule itself, on the column or
/// over the row.
///
/// It is also a perfectly ordinary rule to write by hand on a signed member:
/// a duration, a count, a tick interval. The reader cannot tell the two apart
/// -- it has no model -- and reads such a CHECK on an INTEGER column back as
/// an unsigned type. So the model has to be the one to say which it was.
///
/// Any term, not only the whole: `x >= 0 AND x <= 10` refuses negatives just
/// as `x >= 0` does. See `detail::check_terms`.
[[nodiscard]] bool declares_non_negative(const Table& table, const Column& column) {
    const auto rule = non_negative_rule(column.name);
    const auto says = [&](std::string_view expression) {
        const auto terms = detail::check_terms(expression);
        return std::find(terms.begin(), terms.end(), rule) != terms.end();
    };
    return (column.check && says(*column.check)) ||
           std::any_of(table.checks.begin(), table.checks.end(),
                       [&](const TableCheck& check) { return says(check.expression); });
}

/// Whether a member is one SQLite is asked to keep non-negative.
///
/// The inline identity key goes without the CHECK (see
/// `column_definition_sql`), so the model's side of it is not asked for one.
[[nodiscard]] bool unsigned_by_model(const Column& column) {
    return is_unsigned(column.type) && !(column.identity && column.primary_key);
}

/// Whether the model and a SQLite column disagree about refusing negatives.
///
/// SQLite has no unsigned integer. What makes a column unsigned there is the
/// `CHECK (col >= 0)` the emitter writes beside it, which the reader recovers
/// as an unsigned type -- and every other integer difference folds away in
/// `comparable_type`, where this one cannot: one side refuses a negative value
/// and the other stores it. Left uncompared, a CHECK taken away out of band
/// attested clean, and one the model added never arrived until an unrelated
/// rebuild re-created it and failed on the rows already there, every run.
///
/// By the time this is asked, `with_model_signedness` has settled what the
/// reader could only guess at, so it compares the two types and nothing else.
[[nodiscard]] bool sqlite_signedness_differs(const Column& wanted, const SnapshotColumn& actual) {
    if (!is_integer(wanted.type) || !is_integer(actual.type)) {
        return false;
    }
    return unsigned_by_model(wanted) != is_unsigned(actual.type);
}

/// Whether the model's identity and the engine's agree.
///
/// On SQLite a rowid alias generates a key whether or not AUTOINCREMENT is
/// declared, and without the keyword it is also exactly what Schemata writes
/// for an integer key the application supplies. So a plain alias matches a
/// model either way, and a model asking for identity does not rebuild a table
/// to add the keyword: its promise never to reuse a key is not compared. What
/// does differ is AUTOINCREMENT under a model that asks for no identity at all.
[[nodiscard]] bool identity_matches(const Column& wanted, const SnapshotColumn& actual,
                                    Dialect dialect) {
    if (wanted.identity == actual.identity) {
        return true;
    }
    return !is_mysql_family(dialect) && actual.identity && !actual.autoincrement;
}

/// Whether the model's type and the live column's are the same type, whatever
/// each of them is called.
///
/// Both sides are collapsed through `comparable_type` first, so a difference
/// the engine cannot actually represent is not reported as drift.
///
/// Asked on its own as well as through `column_matches`, because a rebuild has
/// a second question about a type the two sides already agree on: which of the
/// two spellings to write back. See `carried_declared_type`.
[[nodiscard]] bool type_matches(const Column& wanted, const SnapshotColumn& actual,
                                Dialect dialect) {
    // Either reading of a SQLite column will do: its affinity, or what it was
    // declared as. A column the application declared DATETIME has NUMERIC
    // affinity, and the timestamp a scaffold maps it to is stored as TEXT --
    // held to the affinity alone, a model read from this very database drifted
    // against it, and the heal was a rebuild of somebody else's table.
    const auto wanted_type = comparable_type(wanted.type, dialect);
    if (wanted_type != comparable_type(actual.type, dialect) &&
        wanted_type != comparable_type(declared_column_type(actual, dialect), dialect)) {
        return false;
    }

    // Length is only meaningful where it is enforced. SQLite gives every
    // textual column TEXT affinity regardless of any declared length, so
    // comparing it there would propose a destructive table rebuild to change
    // something that has no effect.
    if (is_mysql_family(dialect) &&
        (wanted.type == ColumnType::text || wanted.type == ColumnType::blob)) {
        if (comparable_length(wanted) != actual.max_length) {
            return false;
        }
        if (comparable_fixed(wanted) != actual.fixed_length) {
            return false;
        }
    }

    if (wanted.type == ColumnType::decimal) {
        // Compared on both engines. SQLite does not enforce it, but it does
        // keep the declared text, so a mismatch here is a real difference
        // between what the schema says and what the model asks for.
        //
        // Through the defaults on both sides, because a model that left the
        // precision unsaid and a server reporting the value it chose for that
        // same column are saying the same thing.
        if (wanted.precision.value_or(default_decimal_precision) !=
                actual.precision.value_or(default_decimal_precision) ||
            wanted.scale.value_or(0) != actual.scale.value_or(0)) {
            return false;
        }
    }

    // Fractional-second digits, on the engines that have any. SQLite stores a
    // timestamp as text and writes all six whatever the column says, so there
    // is nothing there to compare and comparing anyway would report drift
    // that no DDL could ever fix.
    if (is_mysql_family(dialect) && wanted.type == ColumnType::timestamp) {
        if (wanted.precision.value_or(default_timestamp_precision) !=
            actual.precision.value_or(default_timestamp_precision)) {
            return false;
        }
    }

    return true;
}

/// True when the live column already matches what the model asks for.
[[nodiscard]] bool column_matches(const Column& wanted, const SnapshotColumn& actual,
                                  Dialect dialect, std::string_view resolved_collation) {
    if (!type_matches(wanted, actual, dialect)) {
        return false;
    }
    if (!is_mysql_family(dialect) && sqlite_signedness_differs(wanted, actual)) {
        return false;
    }
    if (wanted.nullable != actual.nullable) {
        return false;
    }
    if (!identity_matches(wanted, actual, dialect)) {
        return false;
    }

    // Only where the engine reports it. MySQL and MariaDB keep an
    // enumeration in the type itself, so COLUMN_TYPE says exactly which
    // values a column takes. SQLite carries it in a CHECK, which the reader
    // recovers from the stored DDL -- so both sides can be compared there
    // too, but a hand-written CHECK in some other shape reads as no
    // enumeration at all rather than as a wrong one.
    if (wanted.allowed != actual.allowed) {
        return false;
    }

    if (is_mysql_family(dialect) && wanted.on_update_now != actual.on_update_now) {
        return false;
    }

    if (collation_differs(resolved_collation, actual, dialect)) {
        return false;
    }

    return true;
}

/// Everything that differs about a column except its type, in words.
///
/// `alter column 'status_effects.display_id': text -> text` was the whole
/// report of a column that had become nullable: true, and no use to anyone
/// reading it -- the pilot asked what had changed, and the report did not
/// say. A type name carries a type and nothing else, so every other property
/// the differ compares says so itself, and the pair of type names is left out
/// where the type has not changed.
[[nodiscard]] std::vector<std::string> column_change_words(const Column&         wanted,
                                                           const SnapshotColumn& actual,
                                                           Dialect               dialect,
                                                           std::string_view resolved_collation) {
    const auto said_length = [](std::optional<int> length) {
        return length ? std::to_string(*length) : std::string("none");
    };

    std::vector<std::string> words;

    if (wanted.nullable != actual.nullable) {
        words.emplace_back(wanted.nullable ? "NOT NULL -> nullable" : "nullable -> NOT NULL");
    }

    if (!identity_matches(wanted, actual, dialect)) {
        words.emplace_back(wanted.identity ? "generated by the engine"
                                           : "no longer generated by the engine");
    }

    // The length and the padding, which are compared only where an engine
    // enforces them -- see `type_matches`, whose conditions these follow.
    if (is_mysql_family(dialect) &&
        (wanted.type == ColumnType::text || wanted.type == ColumnType::blob)) {
        if (comparable_length(wanted) != actual.max_length) {
            words.push_back(detail::format("length {} -> {}", said_length(actual.max_length),
                                           said_length(comparable_length(wanted))));
        }
        if (comparable_fixed(wanted) != actual.fixed_length) {
            words.emplace_back(comparable_fixed(wanted) ? "padded to its length"
                                                        : "no longer padded to its length");
        }
    }

    if (wanted.type == ColumnType::decimal &&
        (wanted.precision.value_or(default_decimal_precision) !=
             actual.precision.value_or(default_decimal_precision) ||
         wanted.scale.value_or(0) != actual.scale.value_or(0))) {
        words.push_back(detail::format("digits {},{} -> {},{}",
                                       actual.precision.value_or(default_decimal_precision),
                                       actual.scale.value_or(0),
                                       wanted.precision.value_or(default_decimal_precision),
                                       wanted.scale.value_or(0)));
    }

    if (is_mysql_family(dialect) && wanted.type == ColumnType::timestamp &&
        wanted.precision.value_or(default_timestamp_precision) !=
            actual.precision.value_or(default_timestamp_precision)) {
        words.push_back(
            detail::format("fractional digits {} -> {}",
                           actual.precision.value_or(default_timestamp_precision),
                           wanted.precision.value_or(default_timestamp_precision)));
    }

    if (wanted.allowed != actual.allowed) {
        words.emplace_back("the values it allows change");
    }

    if (is_mysql_family(dialect) && wanted.on_update_now != actual.on_update_now) {
        words.emplace_back(wanted.on_update_now ? "on update clause added"
                                                : "on update clause removed");
    }

    if (collation_differs(resolved_collation, actual, dialect)) {
        // MODIFY COLUMN rewrites the column under the new collation, and every
        // index over it is rebuilt with it. A collation names its character
        // set, so one that moves the column out of latin1 or utf8mb3 converts
        // every value too, and says so.
        const auto from_set = character_set_of(actual.collation);
        const auto to_set   = character_set_of(resolved_collation);
        words.push_back(detail::format(
            "collation {} -> {}{}, rebuilding every index over it",
            actual.collation.empty() ? "(none)" : actual.collation, resolved_collation,
            !from_set.empty() && !to_set.empty() && !same_name(from_set, to_set)
                ? detail::format(" and character set {} -> {}", from_set, to_set)
                : std::string{}));
    }

    // Signedness, which on SQLite is a CHECK rather than anything its one
    // integer type name would show.
    if (!is_mysql_family(dialect) && sqlite_signedness_differs(wanted, actual)) {
        words.emplace_back(is_unsigned(wanted.type) ? "adds the CHECK that keeps it unsigned"
                                                    : "drops the CHECK that kept it unsigned");
    }

    return words;
}

/// Classify a column change by what it can cost.
[[nodiscard]] Severity column_change_severity(const Column&         wanted,
                                              const SnapshotColumn& actual,
                                              Dialect               dialect,
                                              std::string_view      resolved_collation) {
    // `ON UPDATE CURRENT_TIMESTAMP` and nothing else. The clause decides what
    // a later UPDATE writes into the column and touches no value already
    // there, in either direction, so no row is at risk. First, because every
    // test below compares the type -- and a column whose type has not changed
    // fell all the way through to destructive, which refused a harmless heal
    // on a run that had not opted in.
    if (is_mysql_family(dialect) && wanted.on_update_now != actual.on_update_now) {
        SnapshotColumn without = actual;
        without.on_update_now  = wanted.on_update_now;
        if (column_matches(wanted, without, dialect, resolved_collation)) {
            return Severity::widening;
        }
    }

    if (collation_differs(resolved_collation, actual, dialect)) {
        // A move to another collation of the same character set, and nothing
        // else, keeps every value as it is: the MODIFY rewrites the column
        // and rebuilds every index over it, and no row changes. Additive --
        // except under a primary key or unique index, where two values the
        // old collation kept apart can be equal under the new, and the MODIFY
        // is refused. `diff_columns` asks the table about those. A move to
        // another character set converts every value, and anything else
        // changing with it is its own risk, so either is destructive.
        SnapshotColumn moved = actual;
        moved.collation      = std::string(resolved_collation);
        const bool alone     = column_matches(wanted, moved, dialect, resolved_collation);
        const bool same_set  = same_name(character_set_of(actual.collation),
                                         character_set_of(resolved_collation));
        return is_mysql_family(dialect) && alone && same_set ? Severity::additive
                                                             : Severity::destructive;
    }

    // Adding the unsigned CHECK can fail on rows already there; taking it
    // away loses nothing, and is classified with everything else below.
    const bool resigned = !is_mysql_family(dialect) && sqlite_signedness_differs(wanted, actual);
    if (resigned && is_unsigned(wanted.type)) {
        return Severity::destructive;
    }

    // Dropping NOT NULL is safe; adding it can fail on existing rows.
    if (wanted.nullable != actual.nullable) {
        return wanted.nullable ? Severity::widening : Severity::destructive;
    }

    const auto from = comparable_type(actual.type, dialect);
    const auto to   = comparable_type(wanted.type, dialect);

    if (from != to) {
        // A wider integer of the same signedness holds everything the
        // narrower one did. Crossing signedness never does, in either
        // direction: an unsigned column holds values the signed one cannot
        // and refuses values it could.
        const bool wider = is_integer(from) && is_integer(to) &&
                           is_unsigned(from) == is_unsigned(to) &&
                           integer_width(to) > integer_width(from);

        // A float fits in a double exactly; the reverse rounds.
        const bool promoted = from == ColumnType::real32 && to == ColumnType::real;

        return wider || promoted ? Severity::widening : Severity::destructive;
    }

    if (from == ColumnType::decimal) {
        // More digits either side is room; fewer of either truncates. Scale
        // has to be compared as digits before the point too, because
        // DECIMAL(5,2) holds three of those and DECIMAL(5,4) holds one.
        const int wanted_p = wanted.precision.value_or(10);
        const int wanted_s = wanted.scale.value_or(0);
        const int actual_p = actual.precision.value_or(10);
        const int actual_s = actual.scale.value_or(0);

        return wanted_s >= actual_s && (wanted_p - wanted_s) >= (actual_p - actual_s)
                   ? Severity::widening
                   : Severity::destructive;
    }

    if (wanted.max_length && actual.max_length) {
        return *wanted.max_length >= *actual.max_length ? Severity::widening
                                                        : Severity::destructive;
    }
    if (!wanted.max_length && actual.max_length) {
        return Severity::widening;  // bounded to unbounded
    }
    if (wanted.max_length && !actual.max_length) {
        return Severity::destructive;  // unbounded to bounded can truncate
    }

    if (resigned && identity_matches(wanted, actual, dialect)) {
        return Severity::widening;  // the unsigned CHECK taken away, and nothing else
    }

    return Severity::destructive;
}

/// The model's column of this name, under the same fold.
[[nodiscard]] const Column* model_column(const Table& table, std::string_view name) {
    const auto it = std::find_if(table.columns.begin(), table.columns.end(),
                                 [&](const Column& c) { return same_name(c.name, name); });
    return it == table.columns.end() ? nullptr : &*it;
}

[[nodiscard]] bool index_matches(const Index& wanted, const SnapshotIndex& actual) {
    if (wanted.unique != actual.unique || !same_names(wanted.columns, actual.columns)) {
        return false;
    }
    // Uniqueness under another collation is another rule. A model's unique
    // index compares its columns the way the columns do; one declared
    // `(name COLLATE BINARY)` over a NOCASE column lets 'Map' and 'map' both
    // in, and attested as the model's all the same. Only for a unique index:
    // on any other the collation decides which queries it serves, and is
    // carried across a rebuild rather than compared.
    if (wanted.unique) {
        return std::all_of(actual.collations.begin(), actual.collations.end(),
                           [](const std::string& collation) { return collation.empty(); });
    }
    return true;
}

/// A constraint the database already enforces that is what this index asks
/// for, under a name no model could have written.
///
/// SQLite names the index behind an inline `UNIQUE` column constraint itself
/// -- `sqlite_autoindex_accounts_1` -- and will not let it be dropped while
/// the constraint stands. A model declaring `unique()` on that column asks for
/// `UX_accounts_name`, so matched by name alone the differ found nothing,
/// proposed a second unique index over the same column, and classified it
/// destructive because a unique index can fail on duplicate rows. Against a
/// database whose uniqueness is spelled inline -- which is how nearly every
/// hand-written schema spells it -- that refused every run, and no model could
/// be written that served both a fresh database and an existing one.
///
/// The rebuild path already reasons this way about the same pair: a model's
/// unique index over the same columns is what replaces an inline UNIQUE, and
/// nothing else does. This is that rule asked in the other direction.
[[nodiscard]] const SnapshotIndex* constraint_already_enforcing(const SnapshotTable& actual,
                                                                const Index&         wanted) {
    if (!wanted.unique) {
        return nullptr;  // only uniqueness can stand in for uniqueness
    }
    const auto it = std::find_if(actual.indexes.begin(), actual.indexes.end(),
                                 [&](const SnapshotIndex& live) {
                                     return live.constraint_backed && index_matches(wanted, live);
                                 });
    return it == actual.indexes.end() ? nullptr : &*it;
}

/// Whether a model could declare this index at all.
///
/// Four shapes it could not: an index over an expression, one that indexes
/// only some rows, one over a prefix of a column, and one over a generated
/// column -- which is not modelled either. Every one of them read as an index
/// the model had dropped, which is a destructive drop, so an application that
/// had added an index of its own found every later change to that table
/// refused along with it: additive ones included, on every run, until it gave
/// the index up.
///
/// They are left out of the diff instead -- never proposed for dropping, never
/// counted as drift. That is not the same as pretending they do not exist: a
/// SQLite rebuild would still lose one, and says so rather than doing it.
[[nodiscard]] bool modellable_index(const SnapshotIndex& index, const SnapshotTable& table) {
    if (index.expression || index.partial || index.prefix) {
        return false;
    }
    return std::none_of(
        index.columns.begin(), index.columns.end(), [&](const std::string& column) {
            return std::any_of(table.generated_columns.begin(), table.generated_columns.end(),
                               [&](const std::string& generated) {
                                   return same_name(generated, column);
                               });
        });
}

/// The database's own spelling of a column's type, where it is worth keeping.
///
/// SQLite stores a declared type as the text it was given and hands that text
/// back to anything that asks: Python's `PARSE_DECLTYPES` turns a `DATE` column
/// into a `date` and a `NUMERIC(10,2)` into a `Decimal`. All three are the same
/// type to Schemata as `DECIMAL(10,0)` or `DECIMAL(10,2)` are, so a rebuild
/// that regenerated the model's spelling changed nothing this library compares
/// and everything those readers see.
///
/// Empty means "write the model's own", which is the answer whenever the two
/// sides do not already agree about the type -- a model that has changed a
/// type must be able to change it.
[[nodiscard]] std::string carried_declared_type(const Column&         wanted,
                                                const SnapshotColumn& actual,
                                                Dialect               dialect) {
    if (is_mysql_family(dialect) || actual.declared_type.empty()) {
        // The servers report the type they stored rather than the text they
        // were given, so there is no second spelling to keep.
        return {};
    }
    if (!type_matches(wanted, actual, dialect)) {
        return {};
    }
    // SQLite does not enforce a declared length and the differ does not
    // compare one there, so a model that changed `max_length` still matches
    // the live column -- and keeping the old spelling would make that change
    // impossible to apply. Compared here for that reason alone.
    if (wanted.max_length != actual.max_length) {
        return {};
    }
    return actual.declared_type;
}

/// Whether a declared key is the live one, as the server would judge it.
///
/// The referenced table goes through the snapshot's own name fold. A folding
/// server reports `REFERENCED_TABLE_NAME` lower-cased, so a key onto
/// `OrderHead` compared byte for byte read as a different key on a database
/// the call had just built: drift for ever, and a healing run refused whole
/// because the phantom recreate was destructive.
[[nodiscard]] bool foreign_key_matches(const ForeignKey&         wanted,
                                       const SnapshotForeignKey& actual,
                                       const SchemaSnapshot&     snapshot,
                                       Dialect                   dialect) {
    // Both sides go through comparable_action, never just the one read back:
    // folding the snapshot alone would trade MariaDB's phantom drift for a
    // permanent one on any model that declares RESTRICT explicitly.
    //
    // The schema as well: after binding both sides carry the server's name for
    // it, or nothing for this one, and a schema name folds with table names.
    return same_names(wanted.columns, actual.columns) &&
           snapshot.same_table_name(wanted.referenced_schema, actual.referenced_schema) &&
           snapshot.same_table_name(wanted.referenced_table, actual.referenced_table) &&
           same_names(wanted.referenced_columns, actual.referenced_columns) &&
           comparable_action(wanted.on_delete, dialect) ==
               comparable_action(actual.on_delete, dialect) &&
           comparable_action(wanted.on_update, dialect) ==
               comparable_action(actual.on_update, dialect);
}

/// One thing about a table that SQLite cannot change in place.
///
/// Collected rather than emitted, because a rebuild is a whole-table
/// operation: two column changes and a foreign key change are one rebuild,
/// not three, and emitting them separately would copy the table three times.
struct RebuildReason {
    std::string description;
    Severity    severity = Severity::destructive;

    /// See `SchemaOperation::needs_empty_table`.
    bool needs_empty_table = false;

    /// What to ask the table, where `severity` is destructive only because
    /// rows already there might break the change: with no such row, it costs
    /// nothing. See `SchemaOperation::probes`.
    std::vector<RowProbe> probes{};

    /// A foreign key the live table does not have, which this reason adds.
    /// See `SchemaOperation::new_foreign_keys`.
    std::string new_foreign_key{};

    /// A CHECK this reason adds that names a column the same run adds.
    /// See `SchemaOperation::arriving_checks`.
    std::string arriving_check{};

    /// Likewise a foreign key. See `SchemaOperation::arriving_foreign_keys`.
    std::string arriving_foreign_key{};
};

/// Whether SQLite would accept this default in an `ADD COLUMN`.
///
/// It takes only a constant there: a literal, or NULL. `CURRENT_TIME`,
/// `CURRENT_DATE`, `CURRENT_TIMESTAMP` and any parenthesised expression are
/// refused on a table that already has rows, because the column would have to
/// be given a value the statement cannot know row by row.
[[nodiscard]] bool constant_default(std::string_view sql) {
    while (!sql.empty() && (sql.front() == ' ' || sql.front() == '\t')) {
        sql.remove_prefix(1);
    }
    while (!sql.empty() && (sql.back() == ' ' || sql.back() == '\t')) {
        sql.remove_suffix(1);
    }
    if (sql.empty()) {
        return true;
    }
    if (sql.front() == '(') {
        return false;
    }

    // Upper-cased without std::toupper, for the locale reason given in the
    // reader: a library cannot control the global C locale its caller set.
    std::string folded;
    folded.reserve(sql.size());
    for (const char c : sql) {
        folded += (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    }

    // CURRENT_TIMESTAMP before CURRENT_TIME, which is a prefix of it. Each is
    // the whole default or is followed by its own parentheses; a column named
    // like one of them is not one of them.
    for (const std::string_view name : {"CURRENT_TIMESTAMP", "CURRENT_TIME", "CURRENT_DATE",
                                        "LOCALTIMESTAMP", "LOCALTIME", "NOW"}) {
        if (!folded.starts_with(name)) {
            continue;
        }
        const auto rest = std::string_view{folded}.substr(name.size());
        if (rest.empty() || rest.front() == '(') {
            return false;
        }
    }
    return true;
}

/// A table name as a single-quoted SQL literal.
///
/// Needed only for `sqlite_sequence`, which is keyed on the table's name as
/// text rather than by identifier. Quotes are doubled rather than trusted to
/// be absent: `Model::validate` refuses them, but `diff_schema` is reachable
/// without it through `verify_schema`.
[[nodiscard]] std::string sql_literal(std::string_view text) {
    std::string out = "'";
    for (const char c : text) {
        if (c == '\'') {
            out += '\'';
        }
        out += c;
    }
    out += '\'';
    return out;
}

[[nodiscard]] Severity worst(Severity a, Severity b) noexcept {
    return static_cast<int>(a) >= static_cast<int>(b) ? a : b;
}

/// A comma-separated list, for a description a person has to read.
[[nodiscard]] std::string comma_list(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& item : items) {
        out += out.empty() ? "" : ", ";
        out += item;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Row probes: the questions `ensure_schema()` puts to a table before an
// operation that only rows already there could break. See
// `SchemaOperation::probes`.
// ---------------------------------------------------------------------------

/// An expression's value as text, to name in a description.
[[nodiscard]] std::string as_text_sql(std::string_view expression, Dialect dialect) {
    return detail::format("CAST({} AS {})", expression,
                          is_mysql_family(dialect) ? "CHAR" : "TEXT");
}

/// Each of `columns` of the table aliased `alias`, quoted and joined by `, `,
/// each read as text.
[[nodiscard]] std::string texts_sql(std::string_view                alias,
                                    const std::vector<std::string>& columns, Dialect dialect) {
    std::string out;
    for (const auto& column : columns) {
        out += out.empty() ? "" : ", ";
        out += as_text_sql(detail::format("{}.{}", alias, quote_identifier(column, dialect)),
                           dialect);
    }
    return out;
}

/// The rows a new CHECK would refuse: those for which it is false. A row for
/// which it is NULL passes a CHECK, and `NOT (NULL)` is NULL, so `WHERE NOT`
/// counts exactly the rows the `ALTER` would stop at.
///
/// `asked` is the CHECK as it is put to the table, where that is not as the
/// model wrote it -- see `recollated_check` -- and `with` what the rows are
/// asked under then, for the description.
[[nodiscard]] RowProbe check_probe(const Table& wanted, std::string_view expression,
                                   Dialect dialect, std::string_view asked = {},
                                   std::string_view with = {}) {
    const auto table = quote_identifier(wanted.name, dialect);
    const auto where = detail::format("WHERE NOT ({})", asked.empty() ? expression : asked);

    RowProbe probe;
    probe.count_sql = detail::format("SELECT COUNT(*) FROM {} {}", table, where);
    probe.breaks    = detail::format("break CHECK ({}){}{}", expression,
                                     with.empty() ? "" : " with ", with);

    std::vector<std::string> keys;
    for (const Column* key : wanted.key_columns()) {
        keys.push_back(key->name);
    }
    if (!keys.empty()) {
        probe.example_sql = detail::format("SELECT {} FROM {} {} LIMIT 1",
                                           texts_sql(table, keys, dialect), table, where);
        probe.example_is  = detail::format("the first keyed ({})", comma_list(keys));
    }
    return probe;
}

/// The columns of `wanted` a CHECK names that the live table does not have
/// yet -- the ones this run adds -- each once, as the model spells them. Read
/// from its tokens as `Model::validate` reads them: a bare word or a quoted
/// identifier that is one of the table's columns, unless a parenthesis
/// follows and makes it a function.
///
/// Such a CHECK cannot be put to the rows: the servers refuse a column they do
/// not have, and SQLite reads a double-quoted name it has no column for as a
/// string, and would answer for the wrong rule.
[[nodiscard]] std::vector<std::string> arriving_columns(std::string_view     expression,
                                                        const Table&         wanted,
                                                        const SnapshotTable& actual,
                                                        bool                 escapes) {
    std::vector<std::string> out;
    const auto               tokens = detail::tokenize(expression, escapes);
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
        const Column* column = model_column(wanted, token.text);
        if (column == nullptr || actual.find_column(column->name) != nullptr ||
            std::any_of(out.begin(), out.end(),
                        [&](const std::string& c) { return same_name(c, column->name); })) {
            continue;
        }
        out.push_back(column->name);
    }
    return out;
}

/// The value a column this run adds gives every row already there: NULL for a
/// nullable column with no default or a default of NULL, or its default where
/// that is a plain integer of at most 18 digits (a conservative bound: past
/// INT64_MAX SQLite reads a literal as a REAL), TRUE or FALSE on a column holding numbers, or a plain
/// numeric literal (sign, digits, one point) on a decimal it fits or a double.
/// Such a literal may also be quoted ('0', '-1', '+1', '0.0000') on an integer,
/// decimal or double column, and counts as the bare one (SCH-0063).
///
/// Nothing for any other: a default that is an expression, a time, or a string
/// that is not such a quoted number (the column's collation or affinity would
/// read it otherwise than the rule does), a NOT NULL column with none, or an
/// identity column, which the engine numbers. As the default is written;
/// `arriving_sql` gives it as the rule is to read it.
[[nodiscard]] std::optional<std::string> arriving_value(const Column& column) {
    if (column.identity) {
        return std::nullopt;
    }
    if (!column.default_sql) {
        return column.nullable ? std::optional<std::string>("NULL") : std::nullopt;
    }
    const auto tokens = detail::tokenize(*column.default_sql);
    if (tokens.size() == 1 && detail::is_keyword(tokens[0], "NULL")) {
        return column.nullable ? std::optional<std::string>("NULL") : std::nullopt;
    }
    const bool numeric = column.type == ColumnType::decimal || column.type == ColumnType::real;
    if (!is_integer(column.type) && column.type != ColumnType::boolean && !numeric) {
        return std::nullopt;
    }
    if (!numeric && tokens.size() == 1 &&
        (detail::is_keyword(tokens[0], "TRUE") || detail::is_keyword(tokens[0], "FALSE"))) {
        return detail::upper(tokens[0].text);
    }
    // A quoted plain numeric literal ('0', '-1', '0.0000') is read as the bare
    // one on an integer, decimal or double column: the servers coerce it so.
    // Any other quoted string stays unknowable. Re-tokenised as the bare number.
    std::vector<detail::SqlToken> quoted;
    if (tokens.size() == 1 && tokens[0].kind == detail::SqlToken::Kind::string &&
        column.type != ColumnType::boolean) {
        std::string_view text = tokens[0].text;
        std::string      bare;
        if (!text.empty() && (text.front() == '-' || text.front() == '+')) {
            bare.push_back(text.front());
            text.remove_prefix(1);
        }
        if (text.empty() || !std::all_of(text.begin(), text.end(), [](char c) {
                return (c >= '0' && c <= '9') || c == '.';
            })) {
            return std::nullopt;
        }
        bare.append(text);
        quoted = detail::tokenize(bare);
    }
    const auto& literal = quoted.empty() ? tokens : quoted;
    const bool  signed_literal =
        literal.size() == 2 && (detail::is_symbol(literal[0], "-") ||
                                detail::is_symbol(literal[0], "+"));
    if (literal.size() != 1 && !signed_literal) {
        return std::nullopt;
    }
    const auto& number = literal.back();
    if (number.kind != detail::SqlToken::Kind::number || number.text.empty()) {
        return std::nullopt;
    }
    if (numeric) {
        // Digits with at most one point, a digit on each side of it; no
        // exponent. A decimal must also fit its precision and scale, as the
        // server would not round or refuse it otherwise.
        const auto&       text  = number.text;
        const auto        point = text.find('.');
        const std::size_t whole = point == std::string::npos ? text.size() : point;
        const std::size_t frac  = point == std::string::npos ? 0 : text.size() - point - 1;
        const auto        digit = [](char c) { return c >= '0' && c <= '9'; };
        if (whole == 0 || (point != std::string::npos && frac == 0) ||
            std::count(text.begin(), text.end(), '.') > 1 ||
            !std::all_of(text.begin(), text.end(),
                         [&](char c) { return digit(c) || c == '.'; })) {
            return std::nullopt;
        }
        if (column.type == ColumnType::decimal) {
            const int         precision = column.precision.value_or(default_decimal_precision);
            const int         scale     = column.scale.value_or(0);
            std::size_t       lead      = 0;
            while (lead + 1 < whole && text[lead] == '0') {
                ++lead;
            }
            const std::size_t integral = (whole - lead == 1 && text[lead] == '0') ? 0 : whole - lead;
            if (frac > static_cast<std::size_t>(scale) ||
                integral > static_cast<std::size_t>(std::max(0, precision - scale))) {
                return std::nullopt;
            }
            // Written to the column's scale, as the server stores it.
            std::string padded = text;
            if (scale > 0) {
                padded += point == std::string::npos ? "." : "";
                padded.append(static_cast<std::size_t>(scale) - frac, '0');
            }
            return signed_literal ? literal[0].text + padded : padded;
        }
    } else if (number.text.size() > 18 ||
               !std::all_of(number.text.begin(), number.text.end(),
                            [](char c) { return c >= '0' && c <= '9'; })) {
        // Over 18 digits SQLite reads the literal as a REAL, not an integer.
        return std::nullopt;
    }
    return signed_literal ? literal[0].text + number.text : number.text;
}

/// `arriving_value`'s answer for `column` as SQL to read in the column's place
/// in a rule asked of the rows, so the rule compares it as it compares what
/// the column holds. The servers read a number literal as they read an
/// integer column, `lvl <> '0'` and `(0) <> '0'` alike. SQLite gives a
/// literal no affinity, and an INTEGER column's: `lvl <> '0'` turns the
/// string into the number 0 and is false, where `(0) <> '0'` compares a
/// number with a string and is true. There the value is cast to the column's
/// declared type, whose affinity the cast carries. NULL is NULL everywhere.
/// A `real` column holds an IEEE double while a bare literal is an exact
/// decimal on the MySQL family (`0.1 * 3 = 0.3` is true on the literal, false
/// on the double), so there the value is multiplied by 1E0, which makes it a
/// double. Not CAST(... AS DOUBLE), which MySQL accepts only from 8.0.17 (the
/// idiom of the average in expr.cpp).
[[nodiscard]] std::string arriving_sql(const Column& column, const std::string& value,
                                       Dialect dialect) {
    if (value == "NULL") {
        return value;
    }
    if (is_mysql_family(dialect)) {
        return column.type == ColumnType::real ? detail::format("({} * 1E0)", value) : value;
    }
    return detail::format("CAST({} AS {})", value, column_type_sql(column, dialect, false));
}

/// A rule on columns this run adds, said of the operation adding it when the
/// rows already there cannot be asked about beforehand.
[[nodiscard]] std::string arriving_words(const std::vector<std::string>& arriving) {
    std::vector<std::string> named;
    for (const auto& column : arriving) {
        named.push_back(detail::format("'{}'", column));
    }
    return detail::format(
        ", on {} {} this run adds, which the rows already there take a value "
        "in that cannot be asked about beforehand",
        arriving.size() == 1 ? "column" : "columns", comma_list(named));
}

/// What a CHECK naming columns this run adds costs is how many rows are there
/// to take a value in them: none, and it breaks nothing.
[[nodiscard]] RowProbe rows_probe(const Table& wanted, Dialect dialect) {
    RowProbe probe;
    probe.count_sql =
        detail::format("SELECT COUNT(*) FROM {}", quote_identifier(wanted.name, dialect));
    probe.breaks = "are already there to take one";
    return probe;
}

/// Whether every row will hold NULL in one of the key's columns once the run
/// adds it: a column the table does not have yet, nullable and with no
/// default or a default of NULL (`arriving_value`). Such a key breaks no row,
/// however many there are -- a key with a NULL in it is not checked -- and
/// there is nothing to ask the table.
[[nodiscard]] bool arrives_null(const Table& wanted, const SnapshotTable& actual,
                                const ForeignKey& fk) {
    return std::any_of(fk.columns.begin(), fk.columns.end(), [&](const std::string& name) {
        const Column* column = model_column(wanted, name);
        return actual.find_column(name) == nullptr && column != nullptr &&
               arriving_value(*column) == std::optional<std::string>("NULL");
    });
}

/// The rows a new foreign key would refuse: every one whose key columns all
/// hold a value -- a NULL in any of them passes, as MATCH SIMPLE has it -- and
/// that no row of the referenced table matches. A referenced table this run
/// creates has no rows, so every such row is one.
///
/// `collations`, where given, holds the collation each pair of text columns
/// will compare under once the run is done, by the referencing column's
/// folded name: both sides are compared under it, so a key re-added around a
/// collation move is judged as the server will judge it.
///
/// Asked two ways, as each server answers it correctly and in one pass over
/// each table. On MariaDB, `(<child columns>) NOT IN (SELECT <parent columns>
/// ...)`, the parent's rows with a NULL in the key left out: the server
/// materializes the subquery once and looks each child row up in it. A
/// correlated `NOT EXISTS` there scanned the parent once per child row, and
/// its subquery cache keyed each answer on the child's value under the
/// column's collation as it stands rather than the one given here, so `'q1'`
/// took the answer cached for `'Q1'` and an orphan went uncounted -- the move
/// was then additive, and the key's re-add failed (1452) with the key dropped.
/// MySQL has no such cache and runs the `NOT EXISTS` as an anti-join over the
/// parent's rows materialized once, where it plans a `NOT IN` over more than
/// one column as a scan of the parent per child row; SQLite has neither
/// concern.
[[nodiscard]] RowProbe foreign_key_probe(const Table& wanted, const ForeignKey& fk,
                                         bool referenced_exists, Dialect dialect,
                                         const std::map<std::string, std::string>* collations =
                                             nullptr) {
    const auto child  = quote_identifier("schemata_child", dialect);
    const auto parent = quote_identifier("schemata_parent", dialect);

    std::string filled;         // every child column holds a value
    std::string parent_filled;  // and every parent column
    std::string mine_list;
    std::string theirs_list;
    std::string joined;
    std::size_t pairs = 0;
    for (std::size_t i = 0; i < fk.columns.size() && i < fk.referenced_columns.size(); ++i) {
        const auto mine =
            detail::format("{}.{}", child, quote_identifier(fk.columns[i], dialect));
        auto theirs = detail::format("{}.{}", parent,
                                     quote_identifier(fk.referenced_columns[i], dialect));
        const std::string_view also  = pairs == 0 ? "" : " AND ";
        const std::string_view comma = pairs == 0 ? "" : ", ";
        filled += detail::format("{}{} IS NOT NULL", also, mine);
        parent_filled += detail::format("{}{} IS NOT NULL", also, theirs);

        std::string under;
        if (collations != nullptr) {
            if (const auto it = collations->find(ascii_lower(fk.columns[i]));
                it != collations->end()) {
                under = detail::format(" COLLATE {}", it->second);
            }
        }
        joined += detail::format("{}{}{} = {}{}", also, theirs, under, mine, under);
        mine_list += detail::format("{}{}{}", comma, mine, under);
        theirs_list += detail::format("{}{}{}", comma, theirs, under);
        ++pairs;
    }

    const auto referenced =
        fk.referenced_schema.empty()
            ? quote_identifier(fk.referenced_table, dialect)
            : detail::format("{}.{}", quote_identifier(fk.referenced_schema, dialect),
                             quote_identifier(fk.referenced_table, dialect));
    const auto from =
        detail::format("{} AS {}", quote_identifier(wanted.name, dialect), child);
    std::string where;
    if (!referenced_exists) {
        where = detail::format("WHERE {}", filled);
    } else if (dialect == Dialect::mariadb) {
        where =
            detail::format("WHERE {} AND {} NOT IN (SELECT {} FROM {} AS {} WHERE {})", filled,
                           pairs > 1 ? detail::format("({})", mine_list) : mine_list,
                           theirs_list, referenced, parent, parent_filled);
    } else {
        where = detail::format("WHERE {} AND NOT EXISTS (SELECT 1 FROM {} AS {} WHERE {})",
                               filled, referenced, parent, joined);
    }

    RowProbe probe;
    probe.count_sql   = detail::format("SELECT COUNT(*) FROM {} {}", from, where);
    probe.example_sql = detail::format("SELECT {} FROM {} {} LIMIT 1",
                                       texts_sql(child, fk.columns, dialect), from, where);
    probe.breaks      = detail::format("reference no row of '{}' (foreign key '{}')",
                                       fk.referenced_schema.empty()
                                        ? fk.referenced_table
                                        : detail::format("{}.{}", fk.referenced_schema,
                                                         fk.referenced_table),
                                       fk.name);
    probe.example_is  = detail::format("the first ({})", comma_list(fk.columns));
    return probe;
}

/// The collation this run moves a text column of `table` to, where it moves it
/// to another: the one the model expects of it, which the column's MODIFY
/// carries. Empty for a column that stays where it is, is not text, or is not
/// in both the model and the live table.
[[nodiscard]] std::string moving_collation(const Table& table, const SnapshotTable& live,
                                           std::string_view name, const Collations& aliases,
                                           Dialect dialect) {
    const Column*         column = model_column(table, name);
    const SnapshotColumn* now    = live.find_column(name);
    if (column == nullptr || now == nullptr || column->type != ColumnType::text) {
        return {};
    }
    auto collation = expected_collation(*column, now, aliases, dialect);
    return collation_differs(collation, *now, dialect) ? collation : std::string{};
}

/// Every column of `wanted` this run moves to another collation, by folded
/// name, each to the one it moves to -- whatever else changes about it: what
/// `moved_key_collations` asks of a key's columns, asked of every column for
/// the table's new CHECKs, each added after its columns have moved and judged
/// under the collations they moved to.
[[nodiscard]] std::map<std::string, std::string> moving_collations(
    const Table& wanted, const SnapshotTable& actual, const Collations& aliases,
    Dialect dialect) {
    std::map<std::string, std::string> out;
    if (!is_mysql_family(dialect)) {
        return out;
    }
    for (const auto& column : wanted.columns) {
        if (auto collation = moving_collation(wanted, actual, column.name, aliases, dialect);
            !collation.empty()) {
            out.emplace(ascii_lower(column.name), std::move(collation));
        }
    }
    return out;
}

/// Every text column's collation once the run is done, by folded name: the
/// one the model expects of each column it keeps, and the live one of each
/// column it does not speak for. Empty on SQLite, where no CHECK is asked
/// under another collation.
[[nodiscard]] std::map<std::string, std::string> settled_collations(
    const Table& wanted, const SnapshotTable& actual, const Collations& aliases,
    Dialect dialect) {
    std::map<std::string, std::string> out;
    if (!is_mysql_family(dialect)) {
        return out;
    }
    for (const auto& live : actual.columns) {
        if (live.collation.empty()) {
            continue;  // not text
        }
        std::string   collation = live.collation;
        const Column* column    = model_column(wanted, live.name);
        if (column != nullptr) {
            if (column->type != ColumnType::text) {
                continue;  // retyped away from text
            }
            if (auto expected = expected_collation(*column, &live, aliases, dialect);
                !expected.empty()) {
                collation = std::move(expected);
            }
        }
        out.emplace(ascii_lower(live.name), std::move(collation));
    }
    return out;
}

/// The collations `foreign_key_probe` compares a key's text columns under:
/// for each pair of which the run moves either end to another collation, the
/// one the referencing column has once the run is done, by its folded name.
/// Empty where the run moves neither end of any pair, which is every key on
/// SQLite, and every pair then compares as the columns stand -- as they do
/// once the run is done.
///
/// For a key this run adds as for one it lifts around a move. Asked as the
/// columns stand, `'q1'` found its parent `'Q1'` under the case-insensitive
/// collation both ends were leaving, the key was additive, and its `ADD` failed
/// (1452) once the columns had moved, the run half made.
[[nodiscard]] std::map<std::string, std::string> moved_key_collations(
    const Table& holder, const ForeignKey& fk, const Model& desired,
    const SchemaSnapshot& actual, Dialect dialect) {
    std::map<std::string, std::string> under;
    if (!is_mysql_family(dialect)) {
        return under;
    }
    const auto& aliases = desired.collations();

    // The target in this schema only; one elsewhere does not move in this run.
    const bool           here   = fk.referenced_schema.empty();
    const Table*         target = here ? desired.find_table(fk.referenced_table) : nullptr;
    const SnapshotTable* live_target = here ? actual.find(fk.referenced_table) : nullptr;
    const SnapshotTable* live_holder = actual.find(holder.name);

    const auto moves = [&](const Table* table, const SnapshotTable* live,
                           std::string_view name) {
        return table != nullptr && live != nullptr &&
               !moving_collation(*table, *live, name, aliases, dialect).empty();
    };

    for (std::size_t i = 0; i < fk.columns.size() && i < fk.referenced_columns.size(); ++i) {
        const Column* column = model_column(holder, fk.columns[i]);
        if (column == nullptr || column->type != ColumnType::text ||
            (!moves(&holder, live_holder, fk.columns[i]) &&
             !moves(target, live_target, fk.referenced_columns[i]))) {
            continue;
        }
        const SnapshotColumn* now =
            live_holder != nullptr ? live_holder->find_column(fk.columns[i]) : nullptr;
        auto collation = expected_collation(*column, now, aliases, dialect);
        if (!collation.empty()) {
            under.emplace(ascii_lower(fk.columns[i]), std::move(collation));
        }
    }
    return under;
}

/// A table whose default collation is not the one the model gives.
///
/// The MySQL family only, and only where the model gives one. What moves is
/// the default a column that names no collation of its own is created with:
/// `ALTER TABLE ... COLLATE=` touches no column already there and no row,
/// so it is additive. The columns already there are `diff_columns`' business,
/// those that name no collation included: see `expected_collation`.
void diff_table_default(SchemaDiff& diff, const Table& wanted, const SnapshotTable& actual,
                        Dialect dialect, const Collations& aliases) {
    const auto& alias = aliases.table_default();
    if (alias.empty() || !is_mysql_family(dialect) || actual.collation.empty()) {
        return;
    }
    // Compared the way a column's collation is: the server reports the name
    // as it was given (MariaDB's UCA-14 names included), in whatever case.
    const std::string* name = aliases.find(alias, dialect);
    if (name == nullptr ||
        comparable_collation(actual.collation, dialect) == comparable_collation(*name, dialect)) {
        return;  // unmapped is validate()'s to refuse
    }
    SchemaOperation op;
    op.kind     = OperationKind::alter_table_collation;
    op.severity = Severity::additive;
    op.table    = wanted.name;
    op.object   = *name;
    op.statements.push_back(detail::format("ALTER TABLE {} DEFAULT CHARSET=utf8mb4 COLLATE={}",
                                           quote_identifier(wanted.name, dialect), *name));
    op.description =
        detail::format("set the default collation of '{}' to {} (it is {}); no column or row "
                       "changes",
                       wanted.name, *name, actual.collation);
    diff.operations.push_back(std::move(op));
}

void add_create_table(SchemaDiff& diff, const Table& table, Dialect dialect,
                      const Collations& aliases, bool include_foreign_keys) {
    // No live table to carry anything over from: a new table's collations are
    // whatever the model asked for, and nothing where it asked for nothing.
    auto collations = table_collations(table, nullptr, aliases, dialect);

    // And its default, where the model gives one. A table already there is
    // given it by `diff_table_default` instead.
    if (const auto& alias = aliases.table_default(); !alias.empty() && is_mysql_family(dialect)) {
        const std::string* name = aliases.find(alias, dialect);
        if (name == nullptr) {
            throw schema_error(detail::format(
                "schemata: the model's default collation '{}' is not mapped for {}; declare "
                "it with model.collation(\"{}\", Dialect::{}, ...)",
                alias, to_string(dialect), alias, to_string(dialect)));
        }
        collations.set_table_default(*name);
    }

    SchemaOperation op;
    op.kind        = OperationKind::create_table;
    op.severity    = Severity::additive;
    op.table       = table.name;
    op.description = detail::format("create table '{}'", table.name);

    // Indexes travel with the table so the two can never be applied apart.
    //
    // On the MySQL family that means inside the CREATE itself. Every DDL
    // statement there commits on its own, so a table and its indexes sent as
    // separate statements were separate commits: an index the server refused
    // left a table standing without it, and without the unique index a unique
    // column is not unique -- the next run found the table, proposed only the
    // index, and by then rows could already be breaking it. Declared inline,
    // the table arrives whole or not at all. SQLite has no inline index
    // syntax, and runs the whole diff in one transaction anyway.
    const bool inline_indexes = is_mysql_family(dialect);

    // No declared types to carry: there is no live table to carry one from,
    // and a new table is spelled the way the model spells it.
    if (include_foreign_keys) {
        op.statements.push_back(
            create_table_sql(table, dialect, collations, {}, inline_indexes));
    } else {
        // Part of a dependency cycle: create the table bare and attach its
        // foreign keys once every table exists.
        Table bare        = table;
        bare.foreign_keys.clear();
        op.statements.push_back(
            create_table_sql(bare, dialect, collations, {}, inline_indexes));
    }

    if (!inline_indexes) {
        for (auto& statement : table_index_statements(table, dialect)) {
            op.statements.push_back(std::move(statement));
        }
    }

    // So do the triggers standing in for a clause the engine does not have.
    for (auto& statement : table_trigger_statements(table, dialect)) {
        op.statements.push_back(std::move(statement));
    }

    diff.operations.push_back(std::move(op));
}

[[nodiscard]] std::vector<const SnapshotCheck*> retired_live_checks(
    const Table& wanted, const SnapshotTable& actual, Dialect dialect, bool session_escapes);
[[nodiscard]] bool model_escapes(Dialect dialect, bool session_escapes) noexcept;

/// A column this diff moves to another collation and changes in no other way.
struct CollationMove {
    std::size_t operation = 0;  // its index in the table's diff
    std::string column;
    std::string collation;      // the one it moves to
};

/// How `recollated_check` reads the CHECK it rewrites.
enum class CheckSource {
    /// As a server printed it back: every column it names a quoted
    /// identifier, and each string literal spelled with a backslash's escapes.
    server,

    /// As the model wrote it: a column named by a bare word or a quoted
    /// identifier, and each literal as the session the run sends it through
    /// reads one (see `model_escapes`).
    model,
};

/// What `recollated_check` rewrites in a CHECK, each map by folded column
/// name. A map left out rewrites nothing.
struct CheckRewrite {
    /// The collation each column the run moves goes to.
    const std::map<std::string, std::string>* recollated = nullptr;

    /// Every text column's collation once the run is done: see
    /// `settled_collations`.
    const std::map<std::string, std::string>* settled = nullptr;

    /// Every text column's collation as the table stands, where the CHECK is
    /// judged while the run's MODIFYs are made rather than after them: see
    /// `ask_about_collation_moves`.
    const std::map<std::string, std::string>* live = nullptr;

    /// The value, as SQL, each column the run adds gives the rows already
    /// there: see `arriving_value`. The model's CHECKs only.
    const std::map<std::string, std::string>* arriving = nullptr;
};

/// What `recollated_check` made of a CHECK.
struct Recollated {
    /// The CHECK to put to the table, or nothing where it cannot be written
    /// so with certainty.
    std::optional<std::string> sql;

    /// Whether it names the column asked about -- or, where none is, any
    /// column that moves.
    bool names_it = false;

    /// Each moving column it names, as it names it, with the collation it
    /// moves to.
    std::vector<std::pair<std::string, std::string>> moved{};

    /// A text column it names beside a moving one, that is under another
    /// collation once the run is done, or as the table stands where
    /// `CheckRewrite::live` is given; `sql` is then empty. See
    /// `recollated_check`.
    std::string apart{};

    /// And the collation it is under then.
    std::string apart_collation{};

    /// Whether that is the one it has until its own move, rather than the one
    /// it has once the run is done.
    bool apart_until_moved = false;

    /// And whether what it has until then is a retype away from text rather
    /// than a move.
    bool apart_retyped = false;

    /// And the moving column, in `moved`, it is named beside.
    std::size_t apart_of = 0;
};

/// A CHECK's expression, as SQL to put to the table before some of its
/// columns move: every reference to a column in `rewrite.recollated` read as
/// `(<column> COLLATE <new>)`, so the rule is evaluated as the server will
/// evaluate it after the MODIFY. Where the CHECK is the model's, every
/// reference to a column in `rewrite.arriving` is read as the value the run
/// gives the rows in it, so a rule on a column not there yet is asked as it
/// will stand.
///
/// Rewritten token by token. The servers print every column a CHECK names as
/// a quoted identifier, so in a CHECK read back from one a reference spelled
/// otherwise -- a bare word of the column's name -- is not one this can be
/// sure of; the model names a column either way. A reference qualified by its
/// table is not rewritten in either. Nothing is returned for either, and the
/// change stays destructive rather than ask the wrong question.
///
/// Nor where the CHECK names, beside a moving column, another text column
/// that is under another collation once the run is done (`rewrite.settled`),
/// which `apart` then names. The rewrite gives the moving column an explicit
/// collation, which wins any comparison; after the MODIFY its collation is
/// the column's own, as the other's is, and the server refuses to compare two
/// columns under different collations (1267) unless one is a `_bin` one --
/// refusing the MODIFY itself, on an empty table as well, while the question
/// asked found no row breaking the rule. Where `rewrite.live` is given the
/// other column is held to the collation it has as the table stands as well:
/// each move is a MODIFY of its own, and when the first is made a column
/// that moves later still has its old one.
///
/// The servers print each string literal with a backslash's escapes, whatever
/// the session reads (see `SchemaSnapshot::backslash_escapes`); a session
/// that reads none under `NO_BACKSLASH_ESCAPES` is given each literal of a
/// printed CHECK spelled without them, so it reads the value the server
/// printed. The model's literals are already as the session reads them.
[[nodiscard]] Recollated recollated_check(std::string_view expression,
                                          const CheckRewrite& rewrite, std::string_view column,
                                          bool session_escapes, Dialect dialect,
                                          CheckSource source = CheckSource::server) {
    const bool printed = source == CheckSource::server;
    const auto tokens =
        detail::tokenize(expression, printed || model_escapes(dialect, session_escapes));
    Recollated  result;
    std::string out;
    std::size_t at   = 0;
    bool        safe = true;

    // The text columns it names, as it names them, by folded name.
    std::map<std::string, std::string> texts;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const auto& token = tokens[i];
        if (token.kind == detail::SqlToken::Kind::string && printed && !session_escapes) {
            out += expression.substr(at, token.begin - at);
            out += '\'';
            for (const char c : token.text) {
                out += c;
                if (c == '\'') {
                    out += '\'';
                }
            }
            out += '\'';
            at = token.end;
            continue;
        }
        if (token.kind != detail::SqlToken::Kind::word &&
            token.kind != detail::SqlToken::Kind::identifier) {
            continue;
        }
        const bool call = token.kind == detail::SqlToken::Kind::word &&
                          i + 1 < tokens.size() && detail::is_symbol(tokens[i + 1], "(");
        if (call) {
            continue;
        }
        const auto folded = ascii_lower(token.text);
        const bool qualified =
            (i > 0 && detail::is_symbol(tokens[i - 1], ".")) ||
            (i + 1 < tokens.size() && detail::is_symbol(tokens[i + 1], "."));

        if (!printed && rewrite.arriving != nullptr) {
            if (const auto value = rewrite.arriving->find(folded);
                value != rewrite.arriving->end()) {
                if (qualified) {
                    safe = false;
                    continue;
                }
                out += expression.substr(at, token.begin - at);
                out += detail::format("({})", value->second);
                at = token.end;
                continue;
            }
        }
        if ((rewrite.settled != nullptr && rewrite.settled->contains(folded)) ||
            (rewrite.live != nullptr && rewrite.live->contains(folded))) {
            texts.emplace(folded, token.text);
        }
        if (rewrite.recollated == nullptr) {
            continue;
        }
        const auto found = rewrite.recollated->find(folded);
        if (found == rewrite.recollated->end()) {
            continue;
        }
        result.names_it = result.names_it || column.empty() || same_name(token.text, column);
        if (std::none_of(result.moved.begin(), result.moved.end(),
                         [&](const auto& m) { return same_name(m.first, token.text); })) {
            result.moved.emplace_back(token.text, found->second);
        }
        if ((printed && token.kind == detail::SqlToken::Kind::word) || qualified) {
            safe = false;
            continue;
        }
        out += expression.substr(at, token.begin - at);
        out += detail::format("({} COLLATE {})", quote_identifier(token.text, dialect),
                              found->second);
        at = token.end;
    }
    out += expression.substr(at);

    // The collation `other` is under in `under`, where that is not the one
    // given: empty where it is, or where `under` does not have it.
    const auto differs = [&](const std::map<std::string, std::string>* under,
                             const std::string& other,
                             const std::string& collation) -> std::string {
        if (under == nullptr) {
            return {};
        }
        const auto it = under->find(other);
        return it != under->end() && comparable_collation(it->second, dialect) !=
                                         comparable_collation(collation, dialect)
                   ? it->second
                   : std::string{};
    };
    for (std::size_t m = 0; m < result.moved.size() && result.apart.empty(); ++m) {
        const auto& [name, collation] = result.moved[m];
        for (const auto& [other, spelled] : texts) {
            if (other == ascii_lower(name)) {
                continue;
            }
            auto after = differs(rewrite.settled, other, collation);
            auto now = after.empty() ? differs(rewrite.live, other, collation) : std::string{};
            if (after.empty() && now.empty()) {
                continue;
            }
            result.apart             = spelled;
            result.apart_until_moved = after.empty();
            result.apart_retyped     = after.empty() && rewrite.settled != nullptr &&
                                       !rewrite.settled->contains(other);
            result.apart_collation   = after.empty() ? std::move(now) : std::move(after);
            result.apart_of          = m;
            break;
        }
    }
    if (safe && result.apart.empty()) {
        result.sql = std::move(out);
    }
    return result;
}

/// Why a CHECK `recollated_check` found naming a moving column beside a text
/// column under another collation cannot be asked about, `said` naming it.
[[nodiscard]] std::string apart_words(std::string_view said, const Recollated& rewritten,
                                      Dialect dialect) {
    const auto& [moving, collation] = rewritten.moved[rewritten.apart_of];
    return detail::format(
        "{} compares '{}' with '{}', which is under {} {}: {} refuses to compare two "
        "columns under different collations (1267) unless one is a _bin collation, the "
        "change itself included, and the rule cannot be asked beforehand whether a row "
        "breaks it under {}",
        said, moving, rewritten.apart, rewritten.apart_collation,
        !rewritten.apart_until_moved ? "once the run is done"
        : rewritten.apart_retyped    ? "until it is retyped"
                                     : "until its own move",
        dialect == Dialect::mariadb ? "MariaDB" : "MySQL", collation);
}

/// Ask the table about each collation move under a primary key or unique
/// index: are there rows the index kept apart that the new collation calls
/// equal? `'a'` and `'A'` are two keys under `utf8mb4_bin` and one under
/// `utf8mb4_0900_ai_ci`, and the MODIFY is refused (1062) with the table
/// unchanged. A move no such index covers costs nothing and is left additive.
///
/// The rows are grouped by the index's columns as they will compare -- every
/// moving column under its new collation, the rest as they are -- leaving out
/// a row with a NULL in any of them, which the index does not hold unique.
/// A unique index over part of a column, or over an expression, cannot be
/// asked that way, and a move under one stays destructive.
///
/// And about each CHECK the table holds over a moving column, which compares
/// the column's text under its collation too: `code IN ('a', 'b')` holds for
/// `'A'` case-insensitively and not under `utf8mb4_bin`. MySQL refuses the
/// MODIFY (3819); MariaDB makes it, and leaves the row breaking the rule the
/// table holds it to. The CHECK is asked as the server will evaluate it
/// once the columns have moved -- see `recollated_check` -- and one that
/// cannot be rewritten so keeps the move destructive, saying why. A CHECK the
/// run retires is gone before the column moves, and is not asked about.
/// `settled` is `settled_collations`' answer for the table.
///
/// Each move is a MODIFY of its own, so a CHECK is held to the collation
/// every other text column it names has as the table stands as well as to
/// the one it has once the run is done: `a <> b`, both moving from
/// `utf8mb4_general_ci` to `utf8mb4_unicode_ci`, settles under one
/// collation, but the MODIFY of `a` finds `b` still under the old one and is
/// refused (1267), the run half made. A new CHECK is added after every
/// MODIFY, and `diff_checks` holds it to the settled collations alone.
///
/// For the same reason a unique index or primary key over two or more
/// columns the run moves is not asked at all: the MODIFY of the first meets
/// the others under the collations they have until their own, a grouping no
/// single question describes. `UNIQUE (a, b)`, `a` under `utf8mb4_bin` and `b`
/// case-insensitive, rows `('A', 'x')` and `('a', 'X')`, the model swapping the
/// two: no two rows are equal once the run is done, and the MODIFY of `a`
/// was refused (1062), the run half made. Each such move stays destructive,
/// naming the index.
///
/// And a move on a table that has a generated column is not asked either. The
/// snapshot knows that a column is generated, not what it computes, and an
/// expression over a moving column can have the MODIFY refused (1267, for
/// `g AS (a <> b)`) or leave a stored value computed under the old
/// collation. Every move on such a table stays destructive, naming them.
void ask_about_collation_moves(SchemaDiff& diff, const std::vector<CollationMove>& moves,
                               const SnapshotTable&                      actual,
                               const std::vector<const SnapshotCheck*>&  retired,
                               const std::map<std::string, std::string>& settled,
                               Dialect dialect, bool session_escapes) {
    const auto moving_to = [&](std::string_view column) -> const std::string* {
        for (const auto& move : moves) {
            if (same_name(move.column, column)) {
                return &move.collation;
            }
        }
        return nullptr;
    };

    std::map<std::string, std::string> recollated;
    for (const auto& move : moves) {
        recollated.emplace(ascii_lower(move.column), move.collation);
    }
    std::map<std::string, std::string> standing;
    for (const auto& column : actual.columns) {
        if (!column.collation.empty()) {
            standing.emplace(ascii_lower(column.name), column.collation);
        }
    }
    std::vector<std::string> keys;
    std::vector<std::string> generated;
    for (const auto& column : actual.columns) {
        if (column.primary_key) {
            keys.push_back(column.name);
        }
        if (column.generated) {
            generated.push_back(detail::format("'{}'", column.name));
        }
    }
    for (const auto& move : moves) {
        auto&      op        = diff.operations[move.operation];
        const auto table     = quote_identifier(op.table, dialect);
        bool       unaskable = false;
        if (!generated.empty()) {
            op.severity = Severity::destructive;
            op.description += detail::format(
                " -- the table has generated column(s) {}, whose expressions are "
                "not read: one over the column can have the MODIFY refused, or "
                "keep a value computed under the old collation",
                comma_list(generated));
            continue;
        }
        for (const auto& index : actual.indexes) {
            if ((!index.unique && !index.primary) ||
                std::none_of(index.columns.begin(), index.columns.end(),
                             [&](const std::string& c) {
                                 return same_name(c, move.column);
                             })) {
                continue;
            }
            if (!modellable_index(index, actual)) {
                op.probes.clear();
                op.severity = Severity::destructive;
                op.description +=
                    detail::format(" -- unique index '{}' holds part of it or an expression "
                                   "over it, which cannot be asked whether the new collation "
                                   "calls two of its rows equal",
                                   index.name);
                unaskable = true;
                break;
            }
            std::vector<std::string> moving;
            for (const auto& column : index.columns) {
                if (moving_to(column) != nullptr) {
                    moving.push_back(detail::format("'{}'", column));
                }
            }
            if (moving.size() > 1) {
                op.probes.clear();
                op.severity = Severity::destructive;
                op.description += detail::format(
                    " -- {} holds {}, which this run moves each in an ALTER of its own: "
                    "between them it compares its rows under old and new collations at once, "
                    "and cannot be asked beforehand whether two of them collide",
                    index.primary ? std::string("the primary key")
                                  : detail::format("unique index '{}'", index.name),
                    comma_list(moving));
                unaskable = true;
                break;
            }

            std::string filled;
            std::string grouped;
            for (const auto& column : index.columns) {
                const auto quoted = quote_identifier(column, dialect);
                filled +=
                    detail::format("{}{} IS NOT NULL", filled.empty() ? "" : " AND ", quoted);
                grouped += grouped.empty() ? "" : ", ";
                grouped += quoted;
                if (const std::string* collation = moving_to(column)) {
                    grouped += detail::format(" COLLATE {}", *collation);
                }
            }

            RowProbe probe;
            probe.count_sql = detail::format(
                "SELECT COALESCE(SUM(schemata_equal), 0) FROM (SELECT COUNT(*) AS "
                "schemata_equal FROM {} WHERE {} GROUP BY {} HAVING COUNT(*) > 1) AS "
                "schemata_groups",
                table, filled, grouped);
            probe.breaks = detail::format(
                "hold a value another row holds under {}, in {} '{}'", move.collation,
                index.primary ? "the primary key" : "unique index",
                index.primary ? std::string("PRIMARY") : index.name);
            op.probes.push_back(std::move(probe));
        }

        for (const auto& check : actual.checks) {
            if (unaskable ||
                std::find(retired.begin(), retired.end(), &check) != retired.end()) {
                continue;
            }
            CheckRewrite rewrite;
            rewrite.recollated   = &recollated;
            rewrite.settled      = &settled;
            rewrite.live         = &standing;
            const auto rewritten = recollated_check(check.expression, rewrite, move.column,
                                                    session_escapes, dialect);
            if (!rewritten.names_it) {
                continue;
            }
            const auto said = detail::format("CHECK {}({})",
                                             check.name.empty()
                                              ? std::string{}
                                              : detail::format("'{}' ", check.name),
                                             check.expression);
            if (!rewritten.sql) {
                op.probes.clear();
                op.severity = Severity::destructive;
                op.description +=
                    rewritten.apart.empty()
                        ? detail::format(" -- {} names it other than by its name alone, and "
                                         "cannot be asked whether a row breaks it under {}",
                                         said, move.collation)
                        : detail::format(" -- {}", apart_words(said, rewritten, dialect));
                unaskable = true;
                break;
            }
            const auto where = detail::format("WHERE NOT ({})", *rewritten.sql);
            RowProbe   probe;
            probe.count_sql = detail::format("SELECT COUNT(*) FROM {} {}", table, where);
            probe.breaks    = detail::format("break {} under {}", said, move.collation);
            if (!keys.empty()) {
                probe.example_sql =
                    detail::format("SELECT {} FROM {} {} LIMIT 1",
                                   texts_sql(table, keys, dialect), table, where);
                probe.example_is  = detail::format("the first keyed ({})", comma_list(keys));
            }
            op.probes.push_back(std::move(probe));
        }

        if (!op.probes.empty()) {
            // What it costs until the table has answered.
            op.severity            = Severity::destructive;
            op.severity_when_clean = Severity::additive;
        }
    }
}

/// The column as an `ADD COLUMN` or a `MODIFY COLUMN` spells it on the MySQL
/// family: without its own CHECK, which `diff_checks` adds as a constraint
/// named as `CREATE TABLE` names it (`column_check_name`). Written beside the
/// column it took the server's name, and MySQL, which keeps a column's CHECK
/// as the table's, added another copy of it on every MODIFY.
///
/// On MariaDB a CHECK written beside a column belongs to the column, named
/// after it, and redefining the column without it drops it. So where the live
/// column holds one the run does not retire, the definition carries that one
/// -- as the server printed it, whatever the model says about the column. The
/// model's rule, where it is another, is `diff_checks`' to add beside it as a
/// constraint of its own, asked of the rows like any new CHECK: carried here
/// instead, a MODIFY replaced the live rule without a word, and dropped it
/// where the model had none. SQLite spells every column whole.
///
/// `retired` is `retired_live_checks`' answer for the table, and
/// `session_escapes` as for `recollated_check`.
[[nodiscard]] Column as_redefined(const Column& column, const SnapshotTable& actual,
                                  Dialect                                  dialect,
                                  const std::vector<const SnapshotCheck*>& retired,
                                  bool                                     session_escapes) {
    if (!is_mysql_family(dialect)) {
        return column;
    }
    Column bare = column;
    bare.check.reset();
    if (dialect != Dialect::mariadb) {
        return bare;
    }
    for (const auto& live : actual.checks) {
        if (!live.column_level || !same_name(live.name, column.name) ||
            std::find(retired.begin(), retired.end(), &live) != retired.end()) {
            continue;
        }
        bare.check = recollated_check(live.expression, CheckRewrite{}, {}, session_escapes,
                                      dialect)
                         .sql.value_or(live.expression);
        break;
    }
    return bare;
}

/// One column to move into the model's order: `AFTER` the model column before
/// it, or `FIRST` where `after` is empty.
struct OrderMove {
    const Column* column = nullptr;
    std::string   after;
};

/// The fewest columns to move to put `wanted`'s columns in the model's order,
/// in the model's order, each to go after the one the model puts before it.
///
/// The order compared is the one the table will have once the run's own
/// `ADD COLUMN`s are in: a column added in place sits after the model column
/// before it, and one in `appended` -- added last -- at the end. Only the
/// model's columns count; a live column the model has not got (a generated
/// one, or one about to be dropped) is passed over, and stays where it is
/// relative to the rest.
///
/// The columns already in order relative to each other are the longest run
/// of them that the model and the table order alike, and stay put; each other
/// column goes after its model predecessor, in model order, which by then is
/// where the model has it. One `MODIFY ... AFTER` a column moved, and none at
/// all where the order holds.
[[nodiscard]] std::vector<OrderMove> order_moves(const Table&                      wanted,
                                                 const SnapshotTable&              actual,
                                                 const std::vector<const Column*>& appended) {
    std::vector<const Column*> order;
    for (const auto& live : actual.columns) {
        if (const Column* column = model_column(wanted, live.name)) {
            order.push_back(column);
        }
    }
    for (std::size_t i = 0; i < wanted.columns.size(); ++i) {
        const Column* column = &wanted.columns[i];
        if (actual.find_column(column->name) != nullptr ||
            std::find(appended.begin(), appended.end(), column) != appended.end()) {
            continue;
        }
        const auto at = i == 0 ? order.begin()
                               : std::next(std::find(order.begin(), order.end(),
                                                     &wanted.columns[i - 1]));
        order.insert(at, column);
    }
    order.insert(order.end(), appended.begin(), appended.end());

    // Where each model column sits, in model order.
    std::vector<std::size_t> place;
    for (const auto& column : wanted.columns) {
        const auto it = std::find(order.begin(), order.end(), &column);
        if (it == order.end()) {
            return {};  // not a column this run makes: nothing to order against
        }
        place.push_back(static_cast<std::size_t>(std::distance(order.begin(), it)));
    }

    // The longest strictly increasing run of places, by patience sorting:
    // `tails[k]` is the model index ending the best run of length k + 1.
    std::vector<std::size_t> tails;
    std::vector<std::size_t> before(place.size(), place.size());
    for (std::size_t i = 0; i < place.size(); ++i) {
        const auto it = std::lower_bound(
            tails.begin(), tails.end(), place[i],
            [&](std::size_t tail, std::size_t value) { return place[tail] < value; });
        if (it != tails.begin()) {
            before[i] = *std::prev(it);
        }
        if (it == tails.end()) {
            tails.push_back(i);
        } else {
            *it = i;
        }
    }
    std::vector<bool> stays(place.size(), false);
    for (std::size_t i = tails.empty() ? place.size() : tails.back(); i < place.size();
         i     = before[i]) {
        stays[i] = true;
    }

    std::vector<OrderMove> moves;
    for (std::size_t i = 0; i < place.size(); ++i) {
        if (!stays[i]) {
            moves.push_back(OrderMove{&wanted.columns[i],
                                      i == 0 ? std::string{} : wanted.columns[i - 1].name});
        }
    }
    return moves;
}

/// `'email' after 'name', 'lead' first`.
[[nodiscard]] std::string describe_moves(const std::vector<OrderMove>& moves) {
    std::string out;
    for (const auto& move : moves) {
        out += out.empty() ? "" : ", ";
        out += move.after.empty()
                   ? detail::format("'{}' first", move.column->name)
                   : detail::format("'{}' after '{}'", move.column->name, move.after);
    }
    return out;
}

/// Whether a column of this table is computed by the server.
[[nodiscard]] bool holds_generated_column(const SnapshotTable& actual) {
    return std::any_of(actual.columns.begin(), actual.columns.end(),
                       [](const SnapshotColumn& column) { return column.generated; });
}

void diff_columns(SchemaDiff& diff, const Table& wanted, const SnapshotTable& actual,
                  Dialect dialect, const Collations& aliases,
                  std::vector<RebuildReason>* rebuild, bool drops_in_place,
                  bool session_escapes, bool reorder_columns) {
    const auto retired = retired_live_checks(wanted, actual, dialect, session_escapes);
    std::vector<CollationMove> moves;

    // A new column goes in at its place in the model, `AFTER` the model column
    // before it or `FIRST`, which both servers do in place (ALGORITHM=INSTANT,
    // probed on MySQL 8.4 and MariaDB 12.3) -- except MariaDB, on a table
    // holding a generated column, where only a column added last is instant:
    // placing one anywhere else, or moving one past a virtual column, copies
    // the table. There it goes last, and its place is a notice. SQLite cannot
    // place a column at all.
    const bool copies_to_move = dialect == Dialect::mariadb && holds_generated_column(actual);
    const bool place_new      = is_mysql_family(dialect) && !copies_to_move;
    std::vector<const Column*> appended;

    for (std::size_t at = 0; at < wanted.columns.size(); ++at) {
        const Column&         column = wanted.columns[at];
        const SnapshotColumn* live   = actual.find_column(column.name);

        if (live == nullptr) {
            // Added as it is spelled today: a column that names no collation
            // names none, and takes the table's default -- the model's, which
            // `diff_table_default` puts in place in an earlier phase.
            const auto collation = collation_for(column, live, aliases, dialect);

            // SQLite refuses ADD COLUMN outright when the default is not a
            // constant -- on a table that has rows, and on any table at all
            // before 3.35. The column was classified additive and the
            // statement emitted anyway, so a model that gave a new column
            // `CURRENT_TIMESTAMP` had every ensure_schema() fail on the
            // engine's own message with nothing to do about it. The rebuild
            // gives every existing row the default, which is what the
            // statement would have done.
            if (rebuild != nullptr && column.default_sql &&
                !constant_default(*column.default_sql)) {
                rebuild->push_back(RebuildReason{
                    detail::format("add column '{}.{}', whose default is not a constant, so "
                                   "SQLite cannot add it to a table that has rows",
                                   wanted.name, column.name),
                    Severity::widening});  // the rows are copied, and keep every value
                continue;
            }

            // A NOT NULL column with no default has nothing to give the rows
            // already there. SQLite refuses the ADD COLUMN outright, rows or
            // none, so it goes in by a rebuild -- which carries every row and
            // loses nothing, and which ensure_schema() lets run only on an
            // empty table.
            //
            // An identity column is the exception: the engine numbers the rows.
            const bool unfillable = !column.nullable && !column.default_sql && !column.identity;
            if (rebuild != nullptr && unfillable) {
                rebuild->push_back(RebuildReason{
                    detail::format(
                        "add column '{}.{}', NOT NULL with no default, which SQLite "
                        "can add only by a rebuild and only to an empty table",
                        wanted.name, column.name),
                    Severity::destructive, true});
                continue;
            }

            SchemaOperation op;
            op.kind     = OperationKind::add_column;
            op.table    = wanted.name;
            op.object   = column.name;
            // On the MySQL family the server would fill the rows with the
            // type's zero value, which is a value nobody chose.
            op.severity            = unfillable ? Severity::destructive : Severity::additive;
            op.needs_empty_table   = unfillable;
            op.severity_when_empty = Severity::additive;
            // Spelled for the table as it is. A STRICT one refuses VARCHAR(n)
            // outright, whether or not the model knows the table is STRICT.
            std::optional<std::string> after;
            if (place_new) {
                after = at == 0 ? std::string{} : wanted.columns[at - 1].name;
            } else {
                appended.push_back(&column);
            }
            op.statements.push_back(add_column_sql(
                wanted.name, as_redefined(column, actual, dialect, retired, session_escapes),
                dialect, collation, actual.strict, after));
            op.description = detail::format("add column '{}.{}'", wanted.name, column.name);
            if (!after && at + 1 < wanted.columns.size()) {
                op.description += is_mysql_family(dialect)
                                      ? " (last: MariaDB copies a table holding a "
                                        "generated column to add one anywhere else)"
                                      : " (last: SQLite cannot place a column)";
            }
            diff.operations.push_back(std::move(op));
            continue;
        }

        // A text column under the model's default is expected to have it, so
        // one created under an earlier default is drift like any other
        // collation change, and healed the same way.
        const auto collation = expected_collation(column, live, aliases, dialect);
        if (column_matches(column, *live, dialect, collation)) {
            continue;
        }

        SchemaOperation op;
        op.table    = wanted.name;
        op.object   = column.name;
        op.severity = column_change_severity(column, *live, dialect, collation);

        // The type names carry a change of type and nothing else, so the rest
        // of what was compared says so itself.
        const auto words = column_change_words(column, *live, dialect, collation);

        op.description = detail::format("alter column '{}.{}': ", wanted.name, column.name);
        if (to_string(live->type) != to_string(column.type) || words.empty()) {
            op.description +=
                detail::format("{} -> {}", to_string(live->type), to_string(column.type));
            for (const auto& word : words) {
                op.description += detail::format(" ({})", word);
            }
        } else {
            for (std::size_t i = 0; i < words.size(); ++i) {
                op.description += (i == 0 ? "" : ", ") + words[i];
            }
        }

        if (rebuild != nullptr) {
            // SQLite has no ALTER COLUMN at all, so any change to an existing
            // column means rebuilding the table around it.
            rebuild->push_back(RebuildReason{std::move(op.description), op.severity});
            continue;
        }

        op.kind = OperationKind::alter_column;
        op.statements.push_back(modify_column_sql(
            wanted.name, as_redefined(column, actual, dialect, retired, session_escapes),
            dialect, collation));
        if (op.severity == Severity::additive &&
            collation_differs(collation, *live, dialect)) {
            moves.push_back(CollationMove{diff.operations.size(), column.name, collation});
        }
        diff.operations.push_back(std::move(op));
    }

    if (!moves.empty()) {
        ask_about_collation_moves(diff, moves, actual, retired,
                                  settled_collations(wanted, actual, aliases, dialect),
                                  dialect, session_escapes);
    }

    for (const auto& live : actual.columns) {
        if (model_column(wanted, live.name) != nullptr) {
            continue;
        }
        // A column the server computes is not the model's to drop. A model
        // cannot map one -- there is no read-only column -- so every model of
        // its table leaves it out, and proposing its drop made the whole diff
        // destructive for ever. SQLite does not report such columns at all.
        if (live.generated) {
            continue;
        }
        // Always reported so verify_schema() shows the drift; whether it is
        // applied is decided by the caller's opt-in, not here.
        auto description =
            detail::format("drop column '{}.{}' (not in the model)", wanted.name, live.name);

        if (rebuild != nullptr && !drops_in_place) {
            // An SQLite without DROP COLUMN. The rebuild leaves behind every
            // column the model does not have, which is the drop.
            rebuild->push_back(RebuildReason{std::move(description), Severity::destructive});
            continue;
        }

        SchemaOperation op;
        op.kind        = OperationKind::drop_column;
        op.severity    = Severity::destructive;
        op.table       = wanted.name;
        op.object      = live.name;
        op.statements.push_back(drop_column_sql(wanted.name, live.name, dialect));
        op.description = std::move(description);
        diff.operations.push_back(std::move(op));
    }

    // The order of the columns the table keeps. SQLite's is decided with the
    // rest of its rebuild, in `diff_schema`.
    if (rebuild != nullptr || !is_mysql_family(dialect)) {
        return;
    }
    const auto order = order_moves(wanted, actual, appended);
    if (order.empty()) {
        return;
    }
    const auto said = detail::format("columns of '{}' out of the model's order: {}",
                                     wanted.name, describe_moves(order));
    if (actual.system_versioned) {
        diff.notices.push_back(detail::format(
            "{} -- left as they are: MariaDB will not redefine a column of a "
            "system-versioned table (4119)",
            said));
        return;
    }
    // MariaDB moves a column in place, but for past a generated column; MySQL
    // rebuilds the table to (all probed). A move that is not instant is made
    // only when asked.
    const bool instant = !reorder_columns && dialect == Dialect::mariadb && !copies_to_move;
    if (!reorder_columns && !instant) {
        diff.notices.push_back(detail::format(
            "{} -- left as they are: {} to move a column; set DiffOptions::reorder_columns "
            "for the run that should",
            said,
            copies_to_move ? "MariaDB copies a table holding a generated column"
                           : "MySQL rebuilds the table"));
        return;
    }

    std::vector<ColumnMove> statement;
    for (const auto& move : order) {
        const SnapshotColumn* live = actual.find_column(move.column->name);
        statement.push_back(ColumnMove{
            as_redefined(*move.column, actual, dialect, retired, session_escapes),
            live != nullptr ? expected_collation(*move.column, live, aliases, dialect)
                            : collation_for(*move.column, nullptr, aliases, dialect),
            move.after});
    }
    SchemaOperation op;
    op.kind     = OperationKind::reorder_columns;
    op.severity = Severity::widening;  // every row keeps every value
    op.table    = wanted.name;
    op.statements.push_back(reorder_columns_sql(wanted.name, statement, dialect, instant));
    op.column_moves      = std::move(statement);
    op.notice_if_refused = instant;
    op.description =
        instant ? detail::format("{} -- moved in place (ALGORITHM=INSTANT)", said)
        : dialect == Dialect::mysql
            ? detail::format("{} -- moved, which rebuilds the table", said)
            : detail::format("{} -- moved, in place where MariaDB can and by copying the "
                             "table where it cannot",
                             said);
    diff.operations.push_back(std::move(op));
}

/// One CHECK the model asks for, with everything needed to place it.
struct DesiredCheck {
    /// What to call it when it has to be added by ALTER. A column's own is
    /// `column_check_name()`, the name its table's CREATE TABLE gives it on
    /// the MySQL family too, so a table built in one run and one grown over
    /// several read back alike; a name somebody can read beats `t_chk_2`. A
    /// table already there under the server's names is matched all the same:
    /// by what each CHECK says, never by its name -- but one under this name
    /// that says something else is this one redefined (`redefined_by_model`).
    std::string name;

    /// As the model wrote it, which is what gets emitted.
    std::string expression;

    /// And as it is compared. See `detail::normalise_check`.
    std::string normalised;

    /// The column the model declared it on, or empty for a table constraint.
    std::string column;

    /// The rules it enforces, one per top-level AND. What is actually compared.
    std::vector<std::string> terms;
};

/// Whether the server's print of a CHECK on this engine reads a backslash in a
/// string literal as an escape, as the MySQL family's does, whatever the
/// session's `sql_mode`, and SQLite's does not.
[[nodiscard]] bool check_escapes(Dialect dialect) noexcept {
    return is_mysql_family(dialect);
}

/// Whether the model's CHECKs are read so: they are SQL for the session the
/// run sends them through, which on the MySQL family reads a backslash's
/// escapes unless its `sql_mode` holds `NO_BACKSLASH_ESCAPES`. See
/// `SchemaSnapshot::backslash_escapes`.
[[nodiscard]] bool model_escapes(Dialect dialect, bool session_escapes) noexcept {
    return check_escapes(dialect) && session_escapes;
}

/// The model's CHECKs. Each is compared as the server printed it where the run
/// asked the server (`SnapshotTable::canonical_checks`), and as the model
/// writes it otherwise.
[[nodiscard]] std::vector<DesiredCheck> desired_checks(const Table& table, Dialect dialect,
                                                       bool                 session_escapes,
                                                       const SnapshotTable* actual = nullptr) {
    const bool escapes = model_escapes(dialect, session_escapes);
    const bool mysql   = is_mysql_family(dialect);
    const auto desired = [&](std::string name, const std::string& expression,
                             std::string column) {
        std::string_view compared = expression;
        bool             read     = escapes;
        if (actual != nullptr) {
            for (const auto& print : actual->canonical_checks) {
                if (print.expression == expression && !print.printed.empty()) {
                    compared = print.printed;
                    read     = check_escapes(dialect);
                    break;
                }
            }
        }
        return DesiredCheck{std::move(name), expression,
                            detail::normalise_check(compared, read, mysql), std::move(column),
                            detail::check_terms(compared, read, mysql)};
    };
    std::vector<DesiredCheck> out;
    for (const auto& column : table.columns) {
        if (column.check) {
            out.push_back(desired(column_check_name(table.name, column.name), *column.check,
                                  column.name));
        }
    }
    for (const auto& check : table.checks) {
        out.push_back(desired(check.name, check.expression, {}));
    }
    return out;
}

/// Every rule the table's CHECKs enforce, one per top-level AND.
///
/// A set, and the whole table's, rather than per constraint or per column.
/// Per constraint, `CHECK (x >= 0) CHECK (x <= 10)` was not the model's
/// `x >= 0 AND x <= 10`, and the table was rebuilt to say the same thing in
/// one clause. Per column, nothing a server reads back would ever be found:
/// neither records which column a constraint was written beside.
///
/// On SQLite, `<column> >= 0` on an INTEGER is read back as the column being
/// unsigned and never reaches `checks` at all. It is still enforced, and is
/// put back here.
[[nodiscard]] std::set<std::string> enforced_terms(
    const SnapshotTable& actual, Dialect dialect,
    const std::vector<const SnapshotCheck*>& dropping = {}) {
    std::set<std::string> out;
    for (const auto& check : actual.checks) {
        if (std::find(dropping.begin(), dropping.end(), &check) != dropping.end()) {
            continue;
        }
        for (auto& term : detail::check_terms(check.expression, check_escapes(dialect),
                                              is_mysql_family(dialect))) {
            out.insert(std::move(term));
        }
    }
    if (!is_mysql_family(dialect)) {
        for (const auto& column : actual.columns) {
            if (is_integer(column.type) && is_unsigned(column.type)) {
                out.insert(non_negative_rule(column.name));
            }
        }
    }
    return out;
}

/// Whether the table already enforces everything this CHECK says, under
/// whatever names and in however many clauses.
[[nodiscard]] bool already_checked(const std::set<std::string>& enforced,
                                   const DesiredCheck&          wanted) {
    return std::all_of(wanted.terms.begin(), wanted.terms.end(),
                       [&](const std::string& term) { return enforced.contains(term); });
}

/// Every rule the model's table enforces, one per top-level AND: its CHECKs,
/// and the `>= 0` an unsigned integer carries where the engine has no unsigned
/// type. What a regenerated table would hold.
[[nodiscard]] std::set<std::string> declared_terms(const Table& wanted, Dialect dialect,
                                                   bool                 session_escapes,
                                                   const SnapshotTable* actual = nullptr) {
    std::set<std::string> declared;
    for (auto& check : desired_checks(wanted, dialect, session_escapes, actual)) {
        declared.insert(check.terms.begin(), check.terms.end());
    }
    for (const auto& column : wanted.columns) {
        if (is_integer(column.type) && unsigned_by_model(column)) {
            declared.insert(non_negative_rule(column.name));
        }
    }
    return declared;
}

/// The model's CHECK that redefines this live one, or nothing: one under its
/// name that says something else, compared term by term.
///
/// Matched by name, without regard to ASCII case, as the servers match one.
/// Two other places a CHECK of the model's own stands without its name:
///
///   - MariaDB, a CHECK written beside a column (`LEVEL = 'Column'`), which
///     the server names after the column -- what Schemata wrote for a
///     column's CHECK before rc.12. It is that column's CHECK.
///   - SQLite, which keeps a column's CHECK unnamed beside the column. It is
///     that column's CHECK only where it is the one unnamed CHECK there, and
///     redefined only where the model no longer declares every rule in it: a
///     second one beside it is the database's own, and stays.
///
/// Helbreath's HB-0451. Such a CHECK was left where it was, as one the model
/// does not declare, and the model's added beside it under the same name:
/// the server refused the duplicate (MySQL 3822, MariaDB 1826), and a SQLite
/// rebuild counted the old rule as a loss and was destructive for a CHECK
/// only loosened. It goes as a retired one does, and the model's is added.
[[nodiscard]] const DesiredCheck* redefined_by_model(
    const SnapshotCheck& live, const SnapshotTable& actual,
    const std::vector<DesiredCheck>& desired, const std::set<std::string>& declared,
    Dialect dialect) {
    const auto terms =
        detail::check_terms(live.expression, check_escapes(dialect), is_mysql_family(dialect));
    const std::set<std::string> said(terms.begin(), terms.end());
    const auto says_else = [&](const DesiredCheck& check) -> const DesiredCheck* {
        const std::set<std::string> says(check.terms.begin(), check.terms.end());
        return says != said ? &check : nullptr;
    };
    if (live.column_level) {
        for (const auto& check : desired) {
            if (!check.column.empty() && same_name(check.column, live.name)) {
                return says_else(check);
            }
        }
    }
    if (!live.name.empty()) {
        for (const auto& check : desired) {
            if (same_name(check.name, live.name)) {
                return says_else(check);
            }
        }
        return nullptr;
    }
    if (live.column.empty() ||
        std::count_if(actual.checks.begin(), actual.checks.end(), [&](const SnapshotCheck& c) {
            return c.name.empty() && same_name(c.column, live.column);
        }) != 1) {
        return nullptr;
    }
    for (const auto& check : desired) {
        if (!check.column.empty() && same_name(check.column, live.column)) {
            const bool kept = std::all_of(said.begin(), said.end(), [&](const std::string& t) {
                return declared.contains(t);
            });
            return kept ? nullptr : &check;
        }
    }
    return nullptr;
}

/// The live CHECKs that go: those the model retired and does not still
/// declare, and those it redefines (`redefined_by_model`).
///
/// Retired by name, as the server spells it, or by expression, compared as
/// every CHECK here is: term by term, after the engine's rewriting is undone.
/// A live CHECK every term of which the model still declares is not retired,
/// whatever the entry says -- the model's own rule wins.
[[nodiscard]] std::vector<const SnapshotCheck*> retired_live_checks(
    const Table& wanted, const SnapshotTable& actual, Dialect dialect, bool session_escapes) {
    std::vector<const SnapshotCheck*> out;
    const bool escapes  = check_escapes(dialect);
    const bool modelled = model_escapes(dialect, session_escapes);
    const bool mysql    = is_mysql_family(dialect);
    const auto declared = declared_terms(wanted, dialect, session_escapes, &actual);
    const auto desired  = desired_checks(wanted, dialect, session_escapes, &actual);
    for (const auto& live : actual.checks) {
        if (redefined_by_model(live, actual, desired, declared, dialect) != nullptr) {
            out.push_back(&live);
            continue;
        }
        const auto terms     = detail::check_terms(live.expression, escapes, mysql);
        const auto live_rule = detail::normalise_check(live.expression, escapes, mysql);
        const bool retired =
            std::any_of(wanted.retired_checks.begin(), wanted.retired_checks.end(),
                        [&](const std::string& entry) {
                            if (!live.name.empty() && same_name(live.name, entry)) {
                                return true;
                            }
                            if (detail::normalise_check(entry, modelled, mysql) ==
                                live_rule) {
                                return true;
                            }
                            const auto entry_terms =
                                detail::check_terms(entry, modelled, mysql);
                            return std::set<std::string>(entry_terms.begin(),
                                                         entry_terms.end()) ==
                                   std::set<std::string>(terms.begin(), terms.end());
                        });
        const bool still_declared =
            std::all_of(terms.begin(), terms.end(),
                        [&](const std::string& t) { return declared.contains(t); });
        if (retired && !still_declared) {
            out.push_back(&live);
        }
    }
    return out;
}

/// What a CHECK the model redefines says where the server could not print the
/// model's rule (`SnapshotCheckPrint::unprinted`): it was compared as the
/// model writes it, and may be the live rule spelled another way -- drift
/// that is not there, and a replacement on every run. Empty otherwise.
[[nodiscard]] std::string unprinted_note(const SnapshotTable& actual, const DesiredCheck& by) {
    for (const auto& print : actual.canonical_checks) {
        if (print.expression == by.expression && !print.unprinted.empty()) {
            return detail::format(
                " -- the server could not print the model's rule ({}), so it is compared as "
                "written",
                print.unprinted);
        }
    }
    return {};
}

/// Whether this run's work on the table's columns reaches a column
/// `expression` names: one it adds, drops or changes -- a retype, a collation
/// move -- in `diff`, or one joining or leaving the primary key. Read from the
/// expression's tokens as `arriving_columns` reads them.
[[nodiscard]] bool touches_columns(const SchemaDiff& diff, const Table& wanted,
                                   const SnapshotTable& actual, std::string_view expression,
                                   bool escapes) {
    std::vector<std::string> wanted_key;
    for (const Column* column : wanted.key_columns()) {
        wanted_key.push_back(column->name);
    }
    std::vector<std::string> live_key;
    for (const SnapshotColumn* column : actual.key_columns()) {
        live_key.push_back(column->name);
    }
    const auto keyed = [](const std::vector<std::string>& key, std::string_view name) {
        return std::any_of(key.begin(), key.end(),
                           [&](const std::string& k) { return same_name(k, name); });
    };

    const auto tokens = detail::tokenize(expression, escapes);
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const auto& token = tokens[i];
        if ((token.kind != detail::SqlToken::Kind::word &&
             token.kind != detail::SqlToken::Kind::identifier) ||
            (token.kind == detail::SqlToken::Kind::word && i + 1 < tokens.size() &&
             detail::is_symbol(tokens[i + 1], "("))) {
            continue;
        }
        const std::string& name = token.text;
        if (model_column(wanted, name) == nullptr && actual.find_column(name) == nullptr) {
            continue;
        }
        if (keyed(wanted_key, name) != keyed(live_key, name)) {
            return true;
        }
        for (const auto& op : diff.operations) {
            const bool column_work = op.kind == OperationKind::add_column ||
                                     op.kind == OperationKind::drop_column ||
                                     op.kind == OperationKind::alter_column;
            if (column_work && same_name(op.object, name)) {
                return true;
            }
        }
    }
    return false;
}

/// The CHECKs the model declares and the table does not have.
///
/// Only that direction, but for a CHECK the model retires or redefines under
/// its own name. Any other the database has and the model does not is left
/// exactly where it is and never proposed for dropping -- the same
/// stance the differ takes towards a trigger, a view or a table it did not
/// write, and the reason a model may adopt a database that enforces more than
/// it says. Where a rebuild would destroy one anyway, `rebuild_losses` names
/// it, which is the only place one of these ever goes quietly.
void diff_checks(SchemaDiff& diff, const Table& wanted, const SnapshotTable& actual,
                 Dialect dialect, const Collations& aliases,
                 std::vector<RebuildReason>* rebuild, bool session_escapes) {
    // The two ways a live CHECK goes: retired by the model, or redefined by
    // it under the same name. Relaxing a rule keeps every row valid, so it is
    // widening; the model's rule in its place is added below, asked of the
    // rows like any new one.
    //
    // A redefined one is replaced in the statement that adds the model's:
    // `DROP CHECK n, ADD CONSTRAINT n CHECK (...)`, which both servers make
    // whole or not at all, so a row the new rule refuses leaves the old one
    // standing. Added beside it, the model's was refused as a duplicate name
    // (3822, 1826); dropped in a statement of its own, a failed ADD left the
    // table with no CHECK. It goes in the teardown instead, ahead of the
    // ADD, only where this run's column work reaches a column either rule
    // names: a column it drops, which the old CHECK would hold up, a retype or
    // a collation move the old CHECK would be held to.
    //
    // What goes no longer counts as enforced below, so a rule the model
    // declares that only the retired CHECK held -- one clause of a compound
    // one -- is added back.
    const bool escapes  = model_escapes(dialect, session_escapes);
    const auto retired  = retired_live_checks(wanted, actual, dialect, session_escapes);
    const auto desired  = desired_checks(wanted, dialect, session_escapes, &actual);
    const auto declares = declared_terms(wanted, dialect, session_escapes, &actual);

    // The statement that takes `live` away: its DROP, or on MariaDB, for one
    // written beside its column, the MODIFY that redefines the column without
    // it. Empty where the column goes, and the CHECK with it.
    const auto taking_away = [&](const SnapshotCheck& live) -> std::string {
        if (dialect != Dialect::mariadb || !live.column_level) {
            return drop_check_sql(wanted.name, live.name, dialect);
        }
        // Named after its column, and only redefining the column drops it.
        // The model's definition goes without any CHECK: the model's own rule
        // for the column, if it has one, is added below as a constraint of its
        // own, as it is beside a column CHECK kept.
        const Column* column = model_column(wanted, live.name);
        if (column == nullptr) {
            return {};
        }
        return modify_column_sql(
            wanted.name, as_redefined(*column, actual, dialect, retired, session_escapes),
            dialect,
            expected_collation(*column, actual.find_column(column->name), aliases, dialect));
    };
    const auto drop = [&](const SnapshotCheck& live, std::string description) {
        auto statement = taking_away(live);
        if (statement.empty()) {
            return;
        }
        SchemaOperation op;
        op.kind     = OperationKind::drop_check;
        op.severity = Severity::widening;
        op.table    = wanted.name;
        op.object   = live.name;
        op.statements.push_back(std::move(statement));
        op.description = std::move(description);
        diff.operations.push_back(std::move(op));
    };

    struct InPlace {
        const SnapshotCheck* live;
        const DesiredCheck*  by;
        std::string          description;
        std::string          note;
        bool                 done = false;
    };
    std::vector<InPlace> in_place;
    for (const SnapshotCheck* live : retired) {
        const DesiredCheck* by =
            redefined_by_model(*live, actual, desired, declares, dialect);
        const auto note = by == nullptr ? std::string{} : unprinted_note(actual, *by);
        auto description =
            by == nullptr
                ? detail::format("drop retired CHECK ({}) from '{}'", live->expression,
                                 wanted.name)
                : detail::format(
                      "drop CHECK {}({}) from '{}', which the model redefines{}",
                      live->name.empty() ? std::string{} : detail::format("'{}' ", live->name),
                      live->expression, wanted.name, note);
        if (rebuild != nullptr) {
            rebuild->push_back(RebuildReason{std::move(description), Severity::widening});
            continue;
        }
        if (by != nullptr &&
            !touches_columns(diff, wanted, actual, live->expression, check_escapes(dialect)) &&
            !touches_columns(diff, wanted, actual, by->expression, escapes)) {
            in_place.push_back(InPlace{live, by, std::move(description), note});
            continue;
        }
        drop(*live, std::move(description));
    }

    // A model CHECK that takes the place of a live one under its name. Never
    // held back from a run (`SchemaOperation::arriving_checks`): the live one
    // would go without it.
    std::set<const DesiredCheck*> redefining;
    for (const SnapshotCheck* live : retired) {
        if (const DesiredCheck* by =
                redefined_by_model(*live, actual, desired, declares, dialect)) {
            redefining.insert(by);
        }
    }

    const auto enforced = enforced_terms(actual, dialect, retired);
    // What the table enforces now, retired CHECKs included: a rule it already
    // holds every row to cannot fail on one, however it is re-added.
    const auto held    = enforced_terms(actual, dialect);
    const auto moving  = moving_collations(wanted, actual, aliases, dialect);
    const auto settled = settled_collations(wanted, actual, aliases, dialect);
    for (const auto& check : desired) {
        if (already_checked(enforced, check)) {
            continue;
        }
        // Rows already there may break a new rule, and then the ALTER fails
        // with the table unchanged. So the table is asked: a rule no row
        // breaks costs nothing, and one some row breaks is a decision, not a
        // detail, and says how many.
        const auto added =
            detail::format("add CHECK ({}) to '{}'", check.expression, wanted.name);
        auto description = added;

        // A column the same run adds is not there to be asked about, but
        // every row already there takes one value in it: NULL, or its
        // default. Where that is a value the rule reads as the column holds
        // it (`arriving_value`), the rule is asked with it in the column's
        // place (`arriving_sql`). Where it is not, the table is asked whether
        // it has rows at all: on an empty one the rule breaks nothing, as a
        // NOT NULL column with no default costs nothing there.
        auto arriving = arriving_columns(check.expression, wanted, actual, escapes);
        std::map<std::string, std::string> values;
        std::vector<std::string>           given;
        bool                               valued = true;
        for (const auto& column : arriving) {
            const Column* declared = model_column(wanted, column);
            const auto    value =
                declared != nullptr ? arriving_value(*declared) : std::nullopt;
            if (!value) {
                valued = false;
                break;
            }
            given.push_back(detail::format("'{}' = {}", column, *value));
            values.emplace(ascii_lower(column), arriving_sql(*declared, *value, dialect));
        }
        // A column's own CHECK that does not name its column is not asked
        // about the column at all.
        if (!check.column.empty() && actual.find_column(check.column) == nullptr &&
            std::none_of(arriving.begin(), arriving.end(),
                         [&](const std::string& c) { return same_name(c, check.column); })) {
            arriving.insert(arriving.begin(), check.column);
        }

        // It is added after the run has moved its columns to their new
        // collations, and judged under them: asked as the columns stand, a
        // row `'A'` met `code IN ('a', 'b')` case-insensitively, the rule was
        // additive, and its ADD failed (3819, 4025) once `code` had moved
        // to `utf8mb4_bin`, the run half made. See `recollated_check`.
        std::optional<Recollated> asked;
        if (valued) {
            CheckRewrite rewrite;
            rewrite.recollated = &moving;
            rewrite.settled    = &settled;
            rewrite.arriving   = &values;
            asked = recollated_check(check.expression, rewrite, {}, session_escapes, dialect,
                                     CheckSource::model);
        }

        // A rule the table already holds every row to cannot fail on one --
        // unless a column it names moves, and the rule is judged under the
        // new collation: a compound live CHECK retired and the model
        // declaring part of it, `code` moving to `utf8mb4_bin` and a row
        // `'A'` breaking the ADD once the MODIFY had committed.
        const bool held_already =
            already_checked(held, check) && (!asked || asked->moved.empty());
        const Severity severity = held_already ? Severity::additive : Severity::destructive;

        // A column moving to another character set cannot be asked under its
        // new collation as it stands: the server refuses the collation for
        // the column's character set (1253). One retyped to text from a type
        // that has none is not moving between two, and its retype is
        // destructive already.
        std::string recharset;
        if (asked) {
            for (const auto& [name, collation] : asked->moved) {
                const SnapshotColumn* now = actual.find_column(name);
                if (now != nullptr && !now->collation.empty() &&
                    !same_name(character_set_of(now->collation),
                               character_set_of(collation))) {
                    recharset = detail::format(
                        "'{}', which this run moves to another character "
                        "set ({} -> {})",
                        name, character_set_of(now->collation), character_set_of(collation));
                    break;
                }
            }
        }

        std::vector<RowProbe> probes;
        if (!held_already) {
            if (!recharset.empty()) {
                description += detail::format(
                    " -- it names {}, and cannot be asked beforehand "
                    "whether a row breaks it once the column has moved",
                    recharset);
            } else if (asked && asked->sql) {
                for (const auto& [name, collation] : asked->moved) {
                    given.push_back(detail::format("'{}' under {}", name, collation));
                }
                if (!arriving.empty()) {
                    std::vector<std::string> named;
                    for (const auto& column : arriving) {
                        named.push_back(detail::format("'{}'", column));
                    }
                    description +=
                        detail::format(", on {} {} this run adds",
                                       arriving.size() == 1 ? "column" : "columns",
                                       comma_list(named));
                }
                probes.push_back(check_probe(wanted, check.expression, dialect, *asked->sql,
                                             comma_list(given)));
            } else if (asked && !asked->apart.empty()) {
                description += detail::format(" -- {}", apart_words("it", *asked, dialect));
            } else if (arriving.empty()) {
                description +=
                    " -- it names a column this run moves to another collation qualified by "
                    "its table, and cannot be asked beforehand whether a row breaks it once "
                    "the column has moved";
            } else {
                description += arriving_words(arriving);
                probes.push_back(rows_probe(wanted, dialect));
            }
        }

        // A new rule on a column this run adds, which the rows may yet be
        // made to keep: `ensure_schema()` may hold it back for an
        // after_columns migration to backfill first (SCH-0044).
        const bool arrives =
            severity == Severity::destructive && !arriving.empty() && !redefining.contains(&check);

        if (rebuild != nullptr) {
            // SQLite has no ALTER for a constraint: the table is built again
            // with the CHECK in its CREATE TABLE -- which copies every row
            // into it, and fails on the first that breaks it.
            RebuildReason reason{std::move(description), severity, false, std::move(probes)};
            if (arrives) {
                reason.arriving_check = check.name;
            }
            rebuild->push_back(std::move(reason));
            continue;
        }

        SchemaOperation op;
        op.kind     = OperationKind::add_check;
        op.severity = severity;
        op.probes   = std::move(probes);
        op.table    = wanted.name;
        op.object   = check.name;

        const auto replacing =
            std::find_if(in_place.begin(), in_place.end(),
                         [&](const InPlace& r) { return !r.done && r.by == &check; });
        if (replacing == in_place.end()) {
            op.statements.push_back(
                add_check_sql(wanted.name, check.name, check.expression, dialect));
            if (arrives) {
                op.arriving_checks.push_back(ArrivingConstraint{check.name, op.probes});
            }
        } else {
            // One statement: the DROP, or MariaDB's MODIFY, then the ADD.
            replacing->done = true;
            const auto& live = *replacing->live;
            op.statements.push_back(
                dialect == Dialect::mariadb && live.column_level
                    ? detail::format("{}, ADD CONSTRAINT {} CHECK ({})", taking_away(live),
                                     quote_identifier(check.name, dialect), check.expression)
                    : replace_check_sql(wanted.name, live.name, check.name, check.expression,
                                        dialect));
            description = detail::format(
                "replace CHECK '{}' ({}) on '{}' with ({}){}{}", live.name, live.expression,
                wanted.name, check.expression, replacing->note,
                std::string_view(description).substr(added.size()));
        }
        op.description = std::move(description);
        diff.operations.push_back(std::move(op));
    }

    // Redefined, and the model's rule already enforced by another CHECK: the
    // old one goes on its own.
    for (auto& replaced : in_place) {
        if (!replaced.done) {
            drop(*replaced.live, std::move(replaced.description));
        }
    }
}

/// Whether an index over `columns` leads with a foreign key's columns, which
/// is all InnoDB asks of the index a key rests on.
[[nodiscard]] bool leads_with_key(const std::vector<std::string>& columns,
                                  const std::vector<std::string>& key) {
    return !key.empty() && key.size() <= columns.size() &&
           std::equal(key.begin(), key.end(), columns.begin(),
                      [](const std::string& a, const std::string& b) {
                          return same_name(a, b);
                      });
}

/// Whether the model covers a foreign key: its primary key or one of the
/// indexes it declares leads with the key's columns. InnoDB rests the key on
/// that one and makes none of its own, so a fresh build has no index under
/// the key's name.
[[nodiscard]] bool model_covers(const Table& wanted, const std::vector<Index>& indexes,
                                const std::vector<std::string>& key) {
    std::vector<std::string> primary;
    for (const Column* column : wanted.key_columns()) {
        primary.push_back(column->name);
    }
    return leads_with_key(primary, key) ||
           std::any_of(indexes.begin(), indexes.end(),
                       [&](const Index& i) { return leads_with_key(i.columns, key); });
}

/// The index standing under a foreign key's name that the model has made
/// redundant, and what takes the key over from it.
struct CoveredBackingIndex {
    const SnapshotIndex* own = nullptr;

    /// The declared index the key rests on from here on. Empty for the
    /// primary key.
    std::string cover;

    /// Where the cover comes from, which decides the statement the index
    /// goes in: one already there lets it go at once, and one this run makes
    /// -- a declared index it creates, or the primary key it moves -- takes
    /// it away in the statement that makes it.
    enum class From { live, created, primary_moved };
    From from = From::live;
};

/// MySQL family. The index under the name of live key `live_name`, which
/// model key `fk` is or is being renamed from, where the model covers the
/// key -- or nothing, and the index is the key's own, left alone.
///
/// InnoDB makes that index only while nothing else leads with the key's
/// columns, and removes it by itself the moment something does: the statement
/// that creates the declared index takes InnoDB's away. So a plan that then
/// renamed it with the key named an index that was gone (1176), and the first
/// run of a model that both covered a key and renamed it failed. Not always:
/// a schema restored from a dump has the same index as an ordinary `KEY`,
/// which stays -- beside the declared one, for ever, since it is read as the
/// constraint's own and compared with nothing. Nothing the server reports
/// tells the two apart, so one rule serves both: once the model covers the
/// key, the index under its name is neither renamed nor kept.
///
/// Only an index of the shape InnoDB makes -- not unique, over exactly the
/// key's columns -- and only where the model declares none under that name.
/// Anything else under a key's name is somebody's own, and stays hidden.
///
/// Which cover matters to the order, and they are asked in the order the
/// plan runs them. One already live lets the index go at once, with the other
/// index drops. Failing that, a primary key this run moves to lead with the
/// key's columns: `DROP PRIMARY KEY, ADD PRIMARY KEY` takes InnoDB's index
/// away exactly as a CREATE INDEX does, and leaves a dump's standing, so the
/// index goes in that statement. Failing that, a declared index this run
/// creates, which comes after the key has moved: in the creating statement.
///
/// A live cover has to be one InnoDB can rest a key on. An index over a
/// prefix of a column matches a declared index of its name and columns, and
/// backs no key: counted as the cover, it had the drop refused (1553) on
/// every run.
[[nodiscard]] std::optional<CoveredBackingIndex> covered_backing_index(
    const Table& wanted, const SnapshotTable& actual, const ForeignKey& fk,
    std::string_view live_name) {
    const SnapshotIndex* own = actual.find_index(live_name);
    if (own == nullptr || !own->constraint_backed || own->primary || own->unique ||
        !modellable_index(*own, actual) || !same_names(own->columns, fk.columns)) {
        return std::nullopt;
    }
    const auto declared = desired_indexes(wanted);
    if (std::any_of(declared.begin(), declared.end(),
                    [&](const Index& d) { return same_name(d.name, own->name); })) {
        return std::nullopt;
    }

    // The primary key as the server has it, in the key's own column order,
    // and only where the model keeps it as it is.
    const auto primary = std::find_if(actual.indexes.begin(), actual.indexes.end(),
                                      [](const SnapshotIndex& i) { return i.primary; });
    const auto kept    = wanted.key_columns();
    const bool same_primary =
        primary != actual.indexes.end() && kept.size() == primary->columns.size() &&
        std::all_of(kept.begin(), kept.end(), [&](const Column* column) {
            return std::any_of(primary->columns.begin(), primary->columns.end(),
                               [&](const std::string& name) {
                                   return same_name(name, column->name);
                               });
        });
    using From = CoveredBackingIndex::From;
    if (same_primary && modellable_index(*primary, actual) &&
        leads_with_key(primary->columns, fk.columns)) {
        return CoveredBackingIndex{own, {}, From::live};
    }

    // Matched means what diff_indexes means by it: there under the model's
    // name and matching it, so nothing is proposed for it. Standing is that,
    // and an index a key can rest on.
    const auto matched = [&](const Index& d) {
        const SnapshotIndex* there = actual.find_index(d.name);
        return there != nullptr && index_matches(d, *there);
    };
    const auto standing = [&](const Index& d) {
        return matched(d) && modellable_index(*actual.find_index(d.name), actual);
    };
    for (const auto& d : declared) {
        if (leads_with_key(d.columns, fk.columns) && standing(d)) {
            return CoveredBackingIndex{own, d.name, From::live};
        }
    }

    // The key the run moves the primary key to, in the order the ALTER
    // writes it: the model's columns as they stand in the table.
    if (!same_primary && model_covers(wanted, {}, fk.columns)) {
        return CoveredBackingIndex{own, {}, From::primary_moved};
    }

    for (const auto& d : declared) {
        if (!leads_with_key(d.columns, fk.columns) || matched(d)) {
            continue;
        }
        if (actual.find_index(d.name) == nullptr &&
            constraint_already_enforcing(actual, d) != nullptr) {
            continue;  // diff_indexes creates nothing for this one
        }
        return CoveredBackingIndex{own, d.name, From::created};
    }
    return std::nullopt;
}

/// Add a clause to the statement that creates a declared index, MySQL
/// family: `CREATE INDEX i ON t (...)` becomes `ALTER TABLE t ADD INDEX i
/// (...), <clause>`, and one already in that form takes the clause after the
/// others. For an index that has to go the moment this one is there, and not
/// a statement sooner or later.
void fold_into_create(SchemaOperation& create, const Table& wanted, const Index& index,
                      Dialect dialect, std::string_view clause) {
    const std::string head =
        detail::format("ALTER TABLE {} ", quote_identifier(wanted.name, dialect));
    if (create.statements.size() != 1 || !create.statements.front().starts_with(head)) {
        std::string columns;
        for (const auto& column : index.columns) {
            columns += columns.empty() ? "" : ", ";
            columns += quote_identifier(column, dialect);
        }
        create.statements = {detail::format("{}ADD {}INDEX {} ({})", head,
                                            index.unique ? "UNIQUE " : "",
                                            quote_identifier(index.name, dialect), columns)};
    }
    create.statements.front() += detail::format(", {}", clause);
}

void diff_indexes(SchemaDiff& diff, const Table& wanted, const SnapshotTable& actual,
                  Dialect dialect) {
    const auto indexes = desired_indexes(wanted);

    for (const auto& index : indexes) {
        const SnapshotIndex* live = actual.find_index(index.name);
        if (live != nullptr && index_matches(index, *live)) {
            continue;
        }

        // Nothing under the model's name, but the uniqueness it asks for is
        // already enforced by a constraint the model cannot name or drop.
        if (live == nullptr && constraint_already_enforcing(actual, index) != nullptr) {
            continue;
        }

        // A unique index may fail on duplicate rows.
        const Severity severity = index.unique ? Severity::destructive : Severity::additive;

        if (live != nullptr) {
            // Shape changed, so the old definition has to go -- and it goes as
            // teardown in its own right. Carried inside the create, the DROP
            // ran in the build-up phase, after the table's column work, and
            // SQLite refuses to drop a column an index still names: narrowing
            // an index under its own name while dropping one of its columns
            // failed on every run.
            //
            // Both halves keep the recreate's severity and both say what they
            // are part of. Splitting it changes the order and nothing else, so
            // a recreate that applied without the destructive opt-in still
            // does.
            SchemaOperation drop;
            drop.kind     = OperationKind::drop_index;
            drop.severity = severity;
            drop.table    = wanted.name;
            drop.object   = live->name;
            drop.statements.push_back(drop_index_sql(wanted.name, live->name, dialect));
            drop.description = detail::format(
                "recreate index '{}' on '{}': drop the old definition", index.name,
                wanted.name);
            diff.operations.push_back(std::move(drop));
        }

        SchemaOperation op;
        op.kind     = OperationKind::create_index;
        op.severity = severity;
        op.table    = wanted.name;
        op.object   = index.name;
        op.statements.push_back(create_index_sql(wanted.name, index, dialect));
        op.description =
            live != nullptr
                ? detail::format("recreate index '{}' on '{}': create the new definition",
                                 index.name, wanted.name)
                : detail::format("create index '{}' on '{}'", index.name, wanted.name);
        diff.operations.push_back(std::move(op));
    }

    for (const auto& live : actual.indexes) {
        // Neither the primary key's index nor one an engine created to back
        // a constraint is a separate object. Both are reported like ordinary
        // indexes, appear in no model, and cannot be dropped while what they
        // back still stands -- or, for a foreign key's, until the model
        // covers the key: see `drop_covered_backing_indexes`, which runs
        // once the keys have been matched.
        if (live.primary || live.constraint_backed || !modellable_index(live, actual)) {
            continue;
        }
        const bool in_model =
            std::any_of(indexes.begin(), indexes.end(),
                        [&](const Index& i) { return same_name(i.name, live.name); });
        if (in_model) {
            continue;
        }

        // The index InnoDB made for a key of the model's, left standing by a
        // DROP FOREIGN KEY -- the order a collation move across schemas asks
        // for takes a key off by hand. The model's key goes back under that
        // name, over those columns, and rests on it again: it is the index a
        // fresh build has, not one to drop. Only where nothing the model
        // declares leads with the key's columns: a fresh build has no such
        // index then, InnoDB resting the key on the declared one, and one
        // standing there is redundant however it is named.
        const auto covered = [&](const std::vector<std::string>& key) {
            return model_covers(wanted, indexes, key);
        };
        const bool keys_own =
            is_mysql_family(dialect) && !live.unique &&
            std::any_of(wanted.foreign_keys.begin(), wanted.foreign_keys.end(),
                        [&](const ForeignKey& fk) {
                            return same_name(fk.name, live.name) &&
                                   same_names(fk.columns, live.columns) &&
                                   !covered(fk.columns);
                        });
        if (keys_own) {
            continue;
        }

        SchemaOperation op;
        op.kind     = OperationKind::drop_index;
        op.severity = Severity::destructive;
        op.table    = wanted.name;
        op.object   = live.name;
        op.statements.push_back(drop_index_sql(wanted.name, live.name, dialect));
        op.description = detail::format("drop index '{}' on '{}' (not in the model)",
                                        live.name, wanted.name);
        diff.operations.push_back(std::move(op));
    }
}

/// Keep a foreign key covered while the index it stands on is dropped.
///
/// InnoDB backs a foreign key with any index that leads with the key's
/// columns, and creates one of its own -- named after the constraint -- only
/// when there is none. So an index the user declared over a key column is the
/// one InnoDB is using, and removing `indexed()` or `unique()` from that
/// column is a `DROP INDEX` the server refuses (1553) for as long as the key
/// stands. The key is staying, so no ordering of the diff gets past it.
///
/// One statement does: `DROP INDEX x, ADD INDEX <constraint name> (...)` in a
/// single ALTER never leaves the key uncovered, and what it leaves behind is
/// exactly the index InnoDB would have made for itself -- which the reader
/// already recognises by that name as the constraint's own, not as drift.
///
/// Only where nothing else still covers the key. An index that merely leads
/// with the same columns is dropped plainly when another index stays behind to
/// do the job, and a key that is itself coming off needs nothing at all.
///
/// And not where this run creates a declared index that covers the key. The
/// replacement would stand beside it afterwards under the key's name -- the
/// redundant index `covered_backing_index` exists to take away, made by the
/// plan itself, and reported as drift by the verify that followed a clean
/// ensure. The key goes straight from the one index to the other instead:
/// `ADD INDEX <declared> (...), DROP INDEX x` in the creating statement, the
/// drop's own operation folded into the create with its severity and its
/// reason. That holds the drop back until after the table's column work, so
/// it is done only where nothing in that work touches the index's columns
/// and no key from elsewhere references the table, whose refusals are judged
/// from the drop as an operation. Nor where the run creates another index
/// under the dropped one's name, which cannot be created while the dropped
/// one still holds the name (1061). Otherwise the replacement is made as
/// before, for the column work to run under, and goes in the creating
/// statement in its turn -- or in the statement that moves the primary key,
/// where that is what arrives to cover the key.
///
/// A replacement that stays is named for the key as the model has it. A key
/// the same run renames is renamed by a statement that names no index, there
/// being none under its old name; a replacement made under that old name was
/// left under a name no key carried, read as an index nobody declared, and
/// proposed for a destructive drop the server then refused (1553). Under the
/// new name it is the key's own from the moment the rename runs, and should
/// the run stop between the two it is the index left by a key of the model's,
/// which `diff_indexes` already leaves alone. One that goes again in the same
/// run keeps the live name: stopped halfway it is then still read as the
/// live key's own, and taken away as one.
[[nodiscard]] const SnapshotForeignKey* renamed_foreign_key(const ForeignKey&     fk,
                                                            const Table&          wanted,
                                                            const SnapshotTable&  actual,
                                                            const SchemaSnapshot& snapshot,
                                                            Dialect               dialect,
                                                            std::string* ambiguous = nullptr);

void rest_foreign_keys_on_replacements(SchemaDiff& table_diff, const Table& wanted,
                                       const SnapshotTable& live,
                                       const SchemaSnapshot& snapshot, Dialect dialect) {
    if (!is_mysql_family(dialect)) {
        return;  // SQLite needs no index behind a foreign key
    }

    std::set<std::string> dropped_indexes;
    std::set<std::string> dropped_keys;
    for (const auto& op : table_diff.operations) {
        if (op.kind == OperationKind::drop_index) {
            dropped_indexes.insert(ascii_lower(op.object));
        } else if (op.kind == OperationKind::drop_foreign_key) {
            dropped_keys.insert(ascii_lower(op.object));
        }
    }
    if (dropped_indexes.empty()) {
        return;
    }

    // Column lists of every index still there once the drops have run, the
    // primary key and InnoDB's own included.
    std::vector<std::vector<std::string>> standing;
    for (const auto& index : live.indexes) {
        if (!dropped_indexes.contains(ascii_lower(index.name))) {
            standing.push_back(index.columns);
        }
    }

    const auto leads_with = [](const std::vector<std::string>& columns,
                               const std::vector<std::string>& key) {
        if (key.empty() || key.size() > columns.size()) {
            return false;
        }
        return std::equal(key.begin(), key.end(), columns.begin(),
                          [](const std::string& a, const std::string& b) {
                              return same_name(a, b);
                          });
    };
    const auto covered = [&](const std::vector<std::string>& key) {
        return std::any_of(standing.begin(), standing.end(),
                           [&](const std::vector<std::string>& columns) {
                               return leads_with(columns, key);
                           });
    };

    // The declared indexes this run creates, and whether the drop of an
    // index can wait for one: see above.
    const auto declared = desired_indexes(wanted);
    const auto arriving = [&](const std::vector<std::string>& key) -> const Index* {
        for (const auto& candidate : table_diff.operations) {
            if (candidate.kind != OperationKind::create_index) {
                continue;
            }
            const auto it =
                std::find_if(declared.begin(), declared.end(), [&](const Index& d) {
                    return same_name(d.name, candidate.object);
                });
            if (it != declared.end() && leads_with(it->columns, key)) {
                return &*it;
            }
        }
        return nullptr;
    };
    const auto create_of = [&](const Index& index) {
        return std::find_if(table_diff.operations.begin(), table_diff.operations.end(),
                            [&](const SchemaOperation& candidate) {
                                return candidate.kind == OperationKind::create_index &&
                                       same_name(candidate.object, index.name);
                            });
    };
    const auto can_wait = [&](const SnapshotIndex& index, const Index& cover) {
        if (!live.referenced_from.empty()) {
            return false;
        }
        return std::none_of(
            table_diff.operations.begin(), table_diff.operations.end(),
            [&](const SchemaOperation& other) {
                if (other.kind == OperationKind::alter_primary_key) {
                    return true;  // it carries column work of its own
                }
                if (other.kind == OperationKind::create_index &&
                    same_name(other.object, index.name) &&
                    !same_name(other.object, cover.name)) {
                    return true;  // the name has to be free before that create
                }
                const bool column_work = other.kind == OperationKind::add_column ||
                                         other.kind == OperationKind::alter_column ||
                                         other.kind == OperationKind::drop_column;
                return column_work &&
                       std::any_of(index.columns.begin(), index.columns.end(),
                                   [&](const std::string& column) {
                                       return same_name(column, other.object);
                                   });
            });
    };

    // The statement moving the primary key, where it moves to lead with a
    // key's columns: the other cover a run can make.
    const auto primary_move =
        std::find_if(table_diff.operations.begin(), table_diff.operations.end(),
                     [](const SchemaOperation& candidate) {
                         return candidate.kind == OperationKind::alter_primary_key &&
                                candidate.statements.size() == 1;
                     });
    const auto primary_arrives = [&](const std::vector<std::string>& key) {
        return primary_move != table_diff.operations.end() && model_covers(wanted, {}, key);
    };

    // What a replacement that stays is called: the model's name for the key
    // where the run renames it, and nothing else holds or takes that name.
    const auto lasting_name = [&](const SnapshotForeignKey& key, const SnapshotIndex& going) {
        for (const auto& fk : wanted.foreign_keys) {
            if (renamed_foreign_key(fk, wanted, live, snapshot, dialect) != &key) {
                continue;
            }
            const SnapshotIndex* held = live.find_index(fk.name);
            const bool taken =
                (held != nullptr && held != &going) ||
                std::any_of(declared.begin(), declared.end(),
                            [&](const Index& d) { return same_name(d.name, fk.name); });
            return taken ? key.name : fk.name;
        }
        return key.name;
    };

    std::vector<std::string> folded;  // folded names of the drops a create took
    for (auto& op : table_diff.operations) {
        if (op.kind != OperationKind::drop_index) {
            continue;
        }
        const SnapshotIndex* index = live.find_index(op.object);
        if (index == nullptr) {
            continue;
        }

        std::vector<const SnapshotForeignKey*> resting;
        for (const auto& fk : live.foreign_keys) {
            if (dropped_keys.contains(ascii_lower(fk.name))) {
                continue;
            }
            if (leads_with(index->columns, fk.columns) && !covered(fk.columns)) {
                resting.push_back(&fk);
            }
        }
        if (resting.empty()) {
            continue;
        }

        // Widest first, so that when one replacement also covers a narrower
        // key it is the only one made.
        std::stable_sort(resting.begin(), resting.end(),
                         [](const SnapshotForeignKey* a, const SnapshotForeignKey* b) {
                             return a->columns.size() > b->columns.size();
                         });

        // The widest key a declared index is arriving for takes the narrower
        // ones with it: each leads the index being dropped, so each leads
        // whatever leads the widest.
        if (const Index* cover = arriving(resting.front()->columns);
            cover != nullptr && can_wait(*index, *cover)) {
            const auto create = create_of(*cover);
            fold_into_create(
                *create, wanted, *cover, dialect,
                detail::format("DROP INDEX {}", quote_identifier(index->name, dialect)));
            create->severity = worst(create->severity, op.severity);
            create->description += detail::format(
                "; {} -- in the same statement, since foreign key '{}' rests on it until "
                "this one is there",
                op.description, resting.front()->name);
            folded.push_back(ascii_lower(op.object));
            continue;
        }

        std::string additions;
        std::string names;
        for (const SnapshotForeignKey* fk : resting) {
            if (covered(fk->columns)) {
                continue;
            }
            std::string name = fk->name;
            if (primary_arrives(fk->columns)) {
                // Made for the key to rest on until the primary key has
                // moved, which runs before any create, and gone with it.
                primary_move->statements.front() +=
                    detail::format(", DROP INDEX {}", quote_identifier(name, dialect));
                primary_move->description += detail::format(
                    "; with index '{}' dropped in the same statement: it was made to keep "
                    "foreign key '{}' enforced until the primary key is there",
                    name, fk->name);
            } else if (const Index* cover = arriving(fk->columns)) {
                // Made for the column work to run under, and gone again the
                // moment the declared index is there to take the key.
                const auto create = create_of(*cover);
                fold_into_create(
                    *create, wanted, *cover, dialect,
                    detail::format("DROP INDEX {}", quote_identifier(name, dialect)));
                create->description += detail::format(
                    " -- with index '{}' dropped in the same statement: it was made to "
                    "keep foreign key '{}' enforced until this one is there",
                    name, fk->name);
            } else {
                name = lasting_name(*fk, *index);
            }
            std::string columns;
            for (const auto& column : fk->columns) {
                columns += columns.empty() ? "" : ", ";
                columns += quote_identifier(column, dialect);
            }
            additions += detail::format(", ADD INDEX {} ({})", quote_identifier(name, dialect),
                                        columns);
            names += names.empty() ? "" : "', '";
            names += name;
            standing.push_back(fk->columns);
        }

        op.statements = {detail::format("ALTER TABLE {} DROP INDEX {}{}",
                                        quote_identifier(op.table, dialect),
                                        quote_identifier(index->name, dialect), additions)};
        op.description += detail::format(
            " -- replaced in the same statement by an index named after foreign key '{}', "
            "which InnoDB needs in order to go on enforcing it",
            names);
    }

    std::erase_if(table_diff.operations, [&](const SchemaOperation& op) {
        return op.kind == OperationKind::drop_index &&
               std::find(folded.begin(), folded.end(), ascii_lower(op.object)) != folded.end();
    });
}

/// Create, replace or drop the trigger standing in for `on_update_now` on
/// SQLite.
///
/// A separate object there, so it is compared as one rather than folded into
/// the column: a table rebuild to add or remove a trigger would be a great
/// deal of machinery for something DROP TRIGGER already does, and on the
/// MySQL family the clause is part of the column definition and is compared
/// with it.
///
/// Walked from both sides on purpose. The model's columns say what should
/// exist; the snapshot's triggers say what does, including the ones no model
/// column can account for -- a trigger left behind by a dropped column, and a
/// trigger whose name is the library's but whose body is not.
void diff_triggers(SchemaDiff& diff, const Table& wanted, const SnapshotTable& actual,
                   Dialect dialect) {
    if (is_mysql_family(dialect)) {
        return;  // said in the column definition, and compared there
    }

    // Trigger names are compared as SQLite compares them, without regard to
    // ASCII case.
    const auto live_trigger = [&](std::string_view name) -> const SnapshotTrigger* {
        for (const auto& trigger : actual.triggers) {
            if (same_name(trigger.name, name)) {
                return &trigger;
            }
        }
        return nullptr;
    };

    const auto drop = [&](std::string_view name, std::string description,
                          Severity severity = Severity::destructive) {
        SchemaOperation op;
        op.kind        = OperationKind::drop_trigger;
        op.severity    = severity;
        op.table       = wanted.name;
        op.object      = std::string(name);
        op.description = std::move(description);
        op.statements.push_back(drop_trigger_sql(name, dialect));
        diff.operations.push_back(std::move(op));
    };

    // Folded names the model asks for.
    std::set<std::string> declared;

    for (const auto& column : wanted.columns) {
        if (!column.on_update_now) {
            continue;
        }

        const SnapshotColumn* live = actual.find_column(column.name);

        // Named, and written, after the table and column as the database has
        // them rather than as the model spells them. The two can differ in
        // case and still be the same objects, and the reader recognises the
        // trigger by the name and body generated from the live names -- so a
        // trigger generated from the model's spelling would read back as
        // somebody else's on the very next run.
        Column current = column;
        if (live != nullptr) {
            current.name = live->name;
        }

        const auto name = on_update_trigger_name(actual.name, current.name);
        declared.insert(ascii_lower(name));

        // A column being added in this very run has no live counterpart --
        // and no trigger either, which is exactly the state a declared clause
        // has to change. Skipping it left the column arriving without the
        // clause it was declared with: ensure_schema reported success, and a
        // verify_schema immediately afterwards -- the documented deploy gate
        // -- reported drift on a schema that had just been applied.
        //
        // The ordering already holds. An add_column runs in the column phase
        // and a create_trigger in the last one, so the column the trigger
        // body names exists by the time it is created.
        if (live != nullptr && live->on_update_now) {
            continue;  // there, and doing what the model says
        }

        // The name may be taken on this very table by a trigger whose body is
        // not the generated one. The reader reports that as no clause at all,
        // deliberately: a trigger that does something else is not this clause,
        // whatever it is called. But CREATE TRIGGER will not take a name that
        // is in use, so it has to go first.
        const SnapshotTrigger* held = live_trigger(name);
        if (held != nullptr && held->outdated) {
            // Not a hijack: this library's own trigger, in the text a release
            // before this one wrote. Replacing it is a heal -- the same clause,
            // keyed on the primary key instead of on rowid -- so it must not
            // need the destructive opt-in, or the databases that need healing
            // are exactly the ones that never get it.
            drop(
                name,
                detail::format("replace trigger '{}' on '{}': an older release wrote it keyed "
                               "on rowid, so it left a column holding NULL alone and failed "
                               "outright on a table without a rowid",
                               name, wanted.name),
                Severity::additive);
        } else if (held != nullptr) {
            drop(name, detail::format(
                           "drop trigger '{}' on '{}': it has the name the model's "
                           "on_update_now uses and a body that does something else, so "
                           "the column was not updating itself",
                           name, wanted.name));
        }

        SchemaOperation op;
        op.kind     = OperationKind::create_trigger;
        op.severity = Severity::additive;
        op.table    = wanted.name;
        op.object   = name;
        op.description =
            held == nullptr
                ? detail::format("create trigger '{}' so '{}.{}' updates itself", name,
                                 wanted.name, column.name)
            : held->outdated
                ? detail::format("create trigger '{}' so '{}.{}' updates itself, in this "
                                 "release's text",
                                 name, wanted.name, column.name)
                : detail::format("create trigger '{}' so '{}.{}' updates itself, replacing "
                                 "the one that held its name",
                                 name, wanted.name, column.name);

        // The trigger stamps its row by primary key, so the statement is
        // generated from a table carrying the key columns as well -- as the
        // database has them, in declaration order. The reader regenerates this
        // same text to recognise the trigger, and builds it the same way.
        Table one;
        one.name    = actual.name;
        bool placed = false;
        for (const auto& live_column : actual.columns) {
            const bool stamped = same_name(live_column.name, current.name);
            if (!live_column.primary_key && !stamped) {
                continue;
            }
            Column key;
            key.name          = live_column.name;
            key.primary_key   = live_column.primary_key;
            key.on_update_now = stamped;
            one.columns.push_back(std::move(key));
            placed = placed || stamped;
        }
        if (!placed) {
            // A column this very run adds, which has no live counterpart yet.
            one.columns.push_back(std::move(current));
        }

        for (auto& statement : table_trigger_statements(one, dialect)) {
            op.statements.push_back(std::move(statement));
        }

        diff.operations.push_back(std::move(op));
    }

    // Everything in the library's own namespace that the model does not ask
    // for. Three cases arrive here and the loop above can see none of them:
    // a column that has stopped declaring the clause, a column the model has
    // dropped entirely, and a trigger wearing the library's name for a column
    // that never declared it.
    //
    // The dropped-column case is not optional. The trigger body names
    // NEW.<column>, and SQLite refuses to drop a column any trigger still
    // mentions, so without this the drop fails and keeps failing: there is no
    // option and no retry that gets past it.
    //
    // Read from both sides of the snapshot, because either one alone misses
    // something. A live column carrying the clause names a trigger that must
    // go even where no trigger was recorded against it; a trigger in the
    // library's namespace must go even where no live column claims it, which
    // is exactly the hijacked case -- the reader reports no clause there, so
    // there is no column to find it by.
    //
    // A fourth arrives by body rather than by name: the library's trigger
    // carried across an out-of-band RENAME TO or RENAME COLUMN. SQLite
    // rewrites the body for the new names and keeps the old trigger name, so
    // the reader marks it modelled by what it does -- and it goes here,
    // whether or not the model still declares the clause, because the name it
    // wears is not the one the model generates. Left alone, it was a second
    // trigger doing the declared one's job, or the only trigger doing a job
    // the model no longer asks for, and either way verify_schema() read clean.
    //
    // Folded name to the spelling to drop it by.
    std::map<std::string, std::string> unwanted;

    for (const auto& live : actual.columns) {
        if (!live.on_update_now) {
            continue;
        }
        const auto* column = model_column(wanted, live.name);
        if (column != nullptr && column->on_update_now) {
            continue;
        }
        const auto name = on_update_trigger_name(actual.name, live.name);
        unwanted.emplace(ascii_lower(name), name);
    }

    for (const auto& trigger : actual.triggers) {
        if (trigger.modelled) {
            unwanted.emplace(ascii_lower(trigger.name), trigger.name);
        }
    }

    for (const auto& [folded, name] : unwanted) {
        if (declared.contains(folded)) {
            continue;
        }
        drop(name, detail::format("drop trigger '{}' on '{}' (not in the model)", name,
                                  wanted.name));
    }
}

/// Find the live counterpart of a declared foreign key.
///
/// By name on the MySQL family, where constraints are named objects the
/// server reports back. SQLite reports no name at all, so the reader
/// synthesises one; a model that set its own with constraint_name() would
/// then never match, and the diff would ask for a table rebuild on every
/// run. Matching on what SQLite does report -- the columns and the target --
/// is the only form of identity that actually exists there.
[[nodiscard]] const SnapshotForeignKey* find_live_foreign_key(const ForeignKey&     fk,
                                                              const SnapshotTable&  actual,
                                                              const SchemaSnapshot& snapshot,
                                                              Dialect               dialect) {
    if (is_mysql_family(dialect)) {
        // Under the snapshot's table-name fold, which is the server's. A
        // generated key name carries both table names, so renaming a table by
        // case renames its keys by case, and a folding server goes on
        // reporting them as first spelled. Matched byte for byte, every such
        // key read as dropped and re-added -- destructive, so a run that had
        // not opted in was refused whole. Only where table names fold: at
        // lower_case_table_names=0 names are compared as written, and the
        // exact spelling is still preferred wherever it exists.
        if (const auto* exact = actual.find_foreign_key(fk.name)) {
            return exact;
        }
        for (const auto& live : actual.foreign_keys) {
            if (snapshot.same_table_name(live.name, fk.name)) {
                return &live;
            }
        }
        return nullptr;
    }
    // The target through the snapshot's fold, for the same reason as in
    // foreign_key_matches: SQLite compares table names without regard to case.
    for (const auto& live : actual.foreign_keys) {
        if (same_names(live.columns, fk.columns) &&
            snapshot.same_table_name(live.referenced_schema, fk.referenced_schema) &&
            snapshot.same_table_name(live.referenced_table, fk.referenced_table) &&
            same_names(live.referenced_columns, fk.referenced_columns)) {
            return &live;
        }
    }
    return nullptr;
}

/// What a declared key found under no name of its own was called, MySQL
/// family only: the one live key of exactly its shape -- columns, target and
/// actions, as `foreign_key_matches` judges them -- that no key the table
/// declares names. Renaming a key is then one additive statement where it was
/// a destructive drop and an add that read every row again.
///
/// Matched by name first, and only failing that by shape, so a model that
/// names its keys keeps them apart however alike they are. Where the shape
/// does not pick out one live key -- two live keys have it, or another
/// declared key found under no name has it as well -- nothing is taken for a
/// rename and `ambiguous` names the live keys, so the key is added and the
/// others reported as they were before.
[[nodiscard]] const SnapshotForeignKey* renamed_foreign_key(const ForeignKey&     fk,
                                                            const Table&          wanted,
                                                            const SnapshotTable&  actual,
                                                            const SchemaSnapshot& snapshot,
                                                            Dialect               dialect,
                                                            std::string*          ambiguous) {
    if (!is_mysql_family(dialect) || fk.referenced_table.empty() ||
        find_live_foreign_key(fk, actual, snapshot, dialect) != nullptr) {
        return nullptr;
    }
    const auto named = [&](const SnapshotForeignKey& live) {
        return std::any_of(wanted.foreign_keys.begin(), wanted.foreign_keys.end(),
                           [&](const ForeignKey& other) {
                               return !other.referenced_table.empty() &&
                                      find_live_foreign_key(other, actual, snapshot,
                                                            dialect) == &live;
                           });
    };

    std::vector<const SnapshotForeignKey*> shaped;
    for (const auto& live : actual.foreign_keys) {
        if (!named(live) && foreign_key_matches(fk, live, snapshot, dialect)) {
            shaped.push_back(&live);
        }
    }
    if (shaped.empty()) {
        return nullptr;
    }

    // Another declared key without a live one of its name, of the same shape.
    const bool twin = std::any_of(
        wanted.foreign_keys.begin(), wanted.foreign_keys.end(), [&](const ForeignKey& other) {
            return &other != &fk && !other.referenced_table.empty() &&
                   find_live_foreign_key(other, actual, snapshot, dialect) == nullptr &&
                   foreign_key_matches(other, *shaped.front(), snapshot, dialect);
        });
    if (shaped.size() == 1 && !twin) {
        return shaped.front();
    }
    if (ambiguous != nullptr) {
        std::vector<std::string> names;
        for (const auto* live : shaped) {
            names.push_back(detail::format("'{}'", live->name));
        }
        *ambiguous = comma_list(names);
    }
    return nullptr;
}

/// The index to rename with key `fk`, renamed from `from`: InnoDB's own for
/// it, under the key's old name, where the model declares no index of that
/// name and none already has the new one. Empty where there is nothing to
/// rename -- and where the model covers the key, since that index does not
/// live to be renamed: see `covered_backing_index`.
[[nodiscard]] std::string backing_index_to_rename(const Table&         wanted,
                                                  const SnapshotTable& actual,
                                                  const ForeignKey&    fk,
                                                  std::string_view     from) {
    const SnapshotIndex* own = actual.find_index(from);
    if (own == nullptr || !own->constraint_backed || own->primary ||
        actual.find_index(fk.name) != nullptr) {
        return {};
    }
    const auto declared = desired_indexes(wanted);
    if (std::any_of(declared.begin(), declared.end(), [&](const Index& d) {
            return same_name(d.name, from) || same_name(d.name, fk.name);
        })) {
        return {};
    }
    if (covered_backing_index(wanted, actual, fk, from)) {
        return {};
    }
    return own->name;
}

/// Take away the index under a foreign key's name once the model covers the
/// key. MySQL family; see `covered_backing_index` for which index, and why.
///
/// Where the cover is live, a plain `DROP INDEX`: the server lets it go, the
/// key resting on the other. Where this run creates the cover, `ADD INDEX
/// <declared>, DROP INDEX <key's name>` in one ALTER, in place of the CREATE
/// INDEX -- the mirror of `rest_foreign_keys_on_replacements`. The index is
/// there when that statement starts, whether InnoDB made it or a dump wrote
/// it out, and the key is covered when it ends; a CREATE INDEX on its own
/// leaves one of the two gone and the other standing, and the plan cannot
/// know which. Where the cover is the primary key this run moves, the same
/// clause on the statement that moves it, for the same reason.
///
/// Run once the table's primary key change has its operation, which is what
/// the last of those rewrites.
///
/// The plain drop is widening, not destructive, though it is a drop. No row,
/// constraint or query result rests on the index: the key stays enforced on
/// the declared one, which serves every lookup this one did, and a fresh
/// build never had it. So `ensure_schema()` brings an upgraded schema to the
/// fresh shape without being asked to destroy anything, and `verify_schema()`
/// reports the index until it has. A folded drop is no operation of its own:
/// it goes at the severity of the operation it rides. Either way a query that
/// names the index (`FORCE INDEX`, `USE INDEX`) fails once it is gone.
void drop_covered_backing_indexes(SchemaDiff& diff, const Table& wanted,
                                  const SnapshotTable& actual, const SchemaSnapshot& snapshot,
                                  Dialect dialect) {
    if (!is_mysql_family(dialect)) {
        return;  // SQLite keeps no index for a foreign key
    }

    const auto            declared = desired_indexes(wanted);
    std::set<std::string> gone;  // folded names of the indexes dealt with
    for (const auto& fk : wanted.foreign_keys) {
        if (fk.referenced_table.empty()) {
            continue;  // unresolved; Model::validate reports it
        }
        // The live key this one is, or is being renamed from. One being
        // recreated under its own name counts: its index outlives the DROP
        // FOREIGN KEY, and is as redundant after the ADD as before.
        const SnapshotForeignKey* live = find_live_foreign_key(fk, actual, snapshot, dialect);
        if (live == nullptr) {
            live = renamed_foreign_key(fk, wanted, actual, snapshot, dialect);
        }
        if (live == nullptr) {
            continue;
        }
        const auto covered = covered_backing_index(wanted, actual, fk, live->name);
        if (!covered || !gone.insert(ascii_lower(covered->own->name)).second) {
            continue;
        }
        const std::string& own = covered->own->name;

        using From = CoveredBackingIndex::From;
        if (covered->from == From::live) {
            SchemaOperation op;
            op.kind     = OperationKind::drop_index;
            op.severity = Severity::widening;
            op.table    = wanted.name;
            op.object   = own;
            op.statements.push_back(drop_index_sql(wanted.name, own, dialect));
            op.description = detail::format(
                "drop index '{}' on '{}', which stands under the name of foreign key '{}' "
                "as InnoDB's own for it: {} covers the key, so nothing rests on it and a "
                "fresh build has none",
                own, wanted.name, live->name,
                covered->cover.empty() ? std::string("the primary key")
                                       : detail::format("index '{}'", covered->cover));
            diff.operations.push_back(std::move(op));
            continue;
        }

        if (covered->from == From::primary_moved) {
            // The one statement `alter_primary_key` wrote for this table.
            const auto move =
                std::find_if(diff.operations.begin(), diff.operations.end(),
                             [](const SchemaOperation& op) {
                                 return op.kind == OperationKind::alter_primary_key;
                             });
            if (move == diff.operations.end() || move->statements.size() != 1) {
                continue;
            }
            move->statements.front() +=
                detail::format(", DROP INDEX {}", quote_identifier(own, dialect));
            move->description += detail::format(
                "; with index '{}' dropped in the same statement: it stands under the name "
                "of foreign key '{}' as InnoDB's own for it, and the key rests on the "
                "primary key from here on",
                own, live->name);
            continue;
        }

        // diff_indexes proposes a create for every index covered_backing_index
        // names as arriving: the two ask the same questions of it.
        const auto create =
            std::find_if(diff.operations.begin(), diff.operations.end(),
                         [&](const SchemaOperation& op) {
                             return op.kind == OperationKind::create_index &&
                                    same_name(op.object, covered->cover);
                         });
        const auto index = std::find_if(declared.begin(), declared.end(), [&](const Index& d) {
            return same_name(d.name, covered->cover);
        });
        if (create == diff.operations.end() || index == declared.end()) {
            continue;
        }
        fold_into_create(*create, wanted, *index, dialect,
                         detail::format("DROP INDEX {}", quote_identifier(own, dialect)));
        create->description += detail::format(
            " -- with index '{}' dropped in the same statement: it stands under the name of "
            "foreign key '{}' as InnoDB's own for it, and the key rests on this one from "
            "here on",
            own, live->name);
    }
}

void diff_foreign_keys(SchemaDiff& diff, const Table& wanted, const SnapshotTable& actual,
                       const SchemaSnapshot& snapshot, const Model& desired, Dialect dialect,
                       std::vector<RebuildReason>* rebuild) {
    for (const auto& fk : wanted.foreign_keys) {
        if (fk.referenced_table.empty()) {
            continue;  // unresolved; Model::validate reports it
        }
        const SnapshotForeignKey* live = find_live_foreign_key(fk, actual, snapshot, dialect);
        if (live != nullptr && foreign_key_matches(fk, *live, snapshot, dialect)) {
            continue;
        }

        // The same key under another name: renamed in one statement, with the
        // index InnoDB made for it, reading no row. The rows met the key a
        // moment earlier, as the live one, so enforcement is off while it runs.
        std::string ambiguous;
        if (const auto* from =
                renamed_foreign_key(fk, wanted, actual, snapshot, dialect, &ambiguous)) {
            SchemaOperation op;
            op.kind                  = OperationKind::add_foreign_key;
            op.severity              = Severity::additive;
            op.table                 = wanted.name;
            op.object                = fk.name;
            op.suspends_foreign_keys = true;
            op.statements.push_back(rename_foreign_key_sql(
                wanted.name, from->name, fk, dialect,
                backing_index_to_rename(wanted, actual, fk, from->name)));
            op.description = detail::format("rename foreign key '{}' on '{}' to '{}'",
                                            from->name, wanted.name, fk.name);
            diff.operations.push_back(std::move(op));
            continue;
        }

        // A new key can fail on rows already there that reference nothing, so
        // the table is asked for them -- under the collations the run moves
        // its columns to, which is how the ADD will judge them. A changed one
        // stays destructive: what it replaces goes as well.
        //
        // A key on a column the same run adds cannot be put to the rows: the
        // column is not there to read, and the question failed on the
        // server's own "Unknown column". Every row takes the column's default
        // in it, so the table is asked whether it has rows at all, as for a
        // CHECK on such a column.
        std::vector<RowProbe> probes;
        Severity              severity = Severity::destructive;
        std::string           arriving_note;
        // A new key on a column this run adds, which every row would break at
        // the default: `ensure_schema()` may hold it back for an after_columns
        // backfill (SCH-0044).
        bool arrives = false;
        if (live == nullptr) {
            std::vector<std::string> arriving;
            for (const auto& column : fk.columns) {
                if (actual.find_column(column) == nullptr) {
                    arriving.push_back(column);
                }
            }
            if (arrives_null(wanted, actual, fk)) {
                severity = Severity::additive;  // every row holds NULL in the key
            } else if (!arriving.empty()) {
                arriving_note = arriving_words(arriving);
                probes.push_back(rows_probe(wanted, dialect));
                arrives = true;
            } else {
                const bool referenced_exists = !fk.referenced_schema.empty() ||
                                               snapshot.find(fk.referenced_table) != nullptr;
                const auto under =
                    moved_key_collations(wanted, fk, desired, snapshot, dialect);
                probes.push_back(foreign_key_probe(wanted, fk, referenced_exists, dialect,
                                                   under.empty() ? nullptr : &under));
            }
        }

        if (rebuild != nullptr) {
            // SQLite cannot add or drop a constraint on an existing table.
            RebuildReason reason{
                detail::format("{} foreign key '{}'{}", live != nullptr ? "change" : "add",
                               fk.name, arriving_note),
                severity, false, std::move(probes), live != nullptr ? std::string{} : fk.name};
            if (arrives) {
                reason.arriving_foreign_key = fk.name;
            }
            rebuild->push_back(std::move(reason));
            continue;
        }

        if (live != nullptr) {
            // The old definition comes off as teardown of its own, for the
            // same reason an index's does. Carried inside the add, the DROP
            // FOREIGN KEY ran after the table's column work -- so a key that
            // kept its constraint_name() while moving to a new column had its
            // old column dropped first, and InnoDB refuses that drop while the
            // key stands ("needed in a foreign key constraint"), on every run.
            SchemaOperation drop;
            drop.kind     = OperationKind::drop_foreign_key;
            drop.severity = Severity::destructive;  // the recreate's own severity
            drop.table    = wanted.name;
            drop.object   = live->name;
            drop.statements.push_back(drop_foreign_key_sql(wanted.name, live->name, dialect));
            drop.description = detail::format(
                "recreate foreign key '{}' on '{}': drop the old definition", fk.name,
                wanted.name);
            diff.operations.push_back(std::move(drop));
        }

        SchemaOperation op;
        op.kind     = OperationKind::add_foreign_key;
        op.severity = severity;  // can fail on existing orphan rows
        op.probes   = std::move(probes);
        op.table    = wanted.name;
        op.object   = fk.name;
        op.statements.push_back(add_foreign_key_sql(wanted.name, fk, dialect));
        if (live == nullptr) {
            op.new_foreign_keys.push_back(fk.name);
        }
        if (arrives) {
            op.arriving_foreign_keys.push_back(ArrivingConstraint{fk.name, op.probes});
        }
        op.description =
            live != nullptr
                ? detail::format("recreate foreign key '{}' on '{}': add the new definition",
                                 fk.name, wanted.name)
                : detail::format("add foreign key '{}' on '{}'{}", fk.name, wanted.name,
                                 arriving_note);
        if (!ambiguous.empty()) {
            op.description += detail::format(
                " (not taken for a rename: live keys {} all have its shape, and which one "
                "it was cannot be told)",
                ambiguous);
        }
        diff.operations.push_back(std::move(op));
    }

    // Keys the database has and the model does not. Reported rather than
    // ignored: a constraint nobody declared still refuses writes, and
    // attesting to a schema means saying so.
    //
    // Each live key is claimed by at most one model key. Asking "does any
    // model key resolve to this one" instead would let two model keys of the
    // same shape both resolve to the first live key -- SQLite matches by
    // shape, having no names to match by -- leaving the second live key
    // permanently unclaimed and the table rebuilt on every single run.
    //
    // An unresolved key stops the reporting for the whole table. It has no
    // target and no name -- both are filled in by resolve_references -- so
    // there is nothing to match it to a live key by, and guessing would
    // propose dropping a constraint the model does declare. Model::validate
    // already names the real problem, which is the unregistered entity.
    const bool unresolved =
        std::any_of(wanted.foreign_keys.begin(), wanted.foreign_keys.end(),
                    [](const ForeignKey& fk) { return fk.referenced_table.empty(); });
    if (unresolved) {
        return;
    }

    std::vector<bool> claimed(actual.foreign_keys.size(), false);
    for (const auto& fk : wanted.foreign_keys) {
        const SnapshotForeignKey* renamed =
            renamed_foreign_key(fk, wanted, actual, snapshot, dialect);
        for (std::size_t i = 0; i < actual.foreign_keys.size(); ++i) {
            if (claimed[i]) {
                continue;
            }
            if (find_live_foreign_key(fk, actual, snapshot, dialect) == &actual.foreign_keys[i] ||
                renamed == &actual.foreign_keys[i] ||
                (is_mysql_family(dialect) &&
                 snapshot.same_table_name(actual.foreign_keys[i].name, fk.name))) {
                claimed[i] = true;
                break;
            }
        }
    }

    for (std::size_t i = 0; i < actual.foreign_keys.size(); ++i) {
        if (claimed[i]) {
            continue;
        }
        const auto& live = actual.foreign_keys[i];

        if (rebuild != nullptr) {
            rebuild->push_back(RebuildReason{
                detail::format("drop foreign key '{}' (not in the model)", live.name),
                Severity::destructive});
            continue;
        }

        SchemaOperation op;
        op.kind     = OperationKind::drop_foreign_key;
        op.severity = Severity::destructive;
        op.table    = wanted.name;
        op.object   = live.name;
        op.statements.push_back(drop_foreign_key_sql(wanted.name, live.name, dialect));
        op.description = detail::format("drop foreign key '{}' on '{}' (not in the model)",
                                        live.name, wanted.name);
        diff.operations.push_back(std::move(op));

        // The index InnoDB made for the key outlives it: DROP FOREIGN KEY
        // leaves it standing, under the key's name. Read as the constraint's
        // own while the key stood, it became an index nobody declared the
        // moment the key went -- so healing a hand-added key took two runs,
        // the second dropping what the first had left. It goes with the key.
        if (!is_mysql_family(dialect)) {
            continue;
        }
        const SnapshotIndex* own = actual.find_index(live.name);
        if (own == nullptr || !own->constraint_backed || own->primary) {
            continue;
        }
        const auto declared = desired_indexes(wanted);
        if (std::any_of(declared.begin(), declared.end(),
                        [&](const Index& d) { return same_name(d.name, own->name); })) {
            continue;
        }
        SchemaOperation index;
        index.kind     = OperationKind::drop_index;
        index.severity = Severity::destructive;
        index.table    = wanted.name;
        index.object   = own->name;
        index.statements.push_back(drop_index_sql(wanted.name, own->name, dialect));
        index.description = detail::format(
            "drop index '{}' on '{}', which InnoDB made for foreign key '{}' and which "
            "outlives it",
            own->name, wanted.name, live.name);
        diff.operations.push_back(std::move(index));
    }
}

/// Everything the live table says that a regenerated `CREATE TABLE` would not.
///
/// The rebuild builds the table again from the model, so anything the model
/// cannot express is gone when it finishes -- and the model cannot express
/// most of what a table Schemata did not write says. A CHECK of the
/// application's own, a UNIQUE constraint, a generated column, DEFERRABLE,
/// WITHOUT ROWID, a STRICT the model does not ask for, ON CONFLICT, an index
/// no model can declare: all of it went quietly, on a run whose only column
/// change was widening, and verify_schema() then attested the result.
///
/// Naming them is what turns that into a decision. A rebuild that would lose
/// any of this is destructive whatever the column changes were, so it takes
/// `allow_destructive` -- against a description that says what is being given
/// up, one clause at a time.
///
/// The library's own CHECKs are not here: `one_of` and the unsigned constraint
/// are read back into the column and regenerated from the model with it.
[[nodiscard]] std::vector<std::string> rebuild_losses(const Table&         wanted,
                                                      const SnapshotTable& actual) {
    std::vector<std::string> lost;

    // A CHECK the model declares is not a loss: the regenerated CREATE TABLE
    // carries it. Only the ones nothing in the model accounts for are.
    // Term by term: a live CHECK is kept when the regenerated table enforces
    // every rule in it, however the model groups them -- including the `>= 0`
    // the table will carry for an unsigned member.
    const auto declared = declared_terms(wanted, Dialect::sqlite, false);
    // Nor is one the model retired or redefines: going is what was asked of it.
    const auto retired = retired_live_checks(wanted, actual, Dialect::sqlite, false);
    for (const auto& check : actual.checks) {
        if (std::find(retired.begin(), retired.end(), &check) != retired.end()) {
            continue;
        }
        const auto terms = detail::check_terms(check.expression);
        const bool kept  = std::all_of(terms.begin(), terms.end(), [&](const std::string& t) {
            return declared.contains(t);
        });
        if (!kept) {
            lost.push_back(detail::format("CHECK ({})", check.expression));
        }
    }
    for (const auto& column : actual.generated_columns) {
        lost.push_back(detail::format("generated column '{}'", column));
    }
    for (const auto& clause : actual.conflict_clauses) {
        lost.push_back(clause);
    }
    if (actual.without_rowid) {
        lost.push_back("WITHOUT ROWID");
    }
    if (actual.strict && !wanted.strict) {
        lost.push_back("STRICT");
    }
    for (const auto& fk : actual.foreign_keys) {
        if (fk.deferred) {
            lost.push_back(detail::format("DEFERRABLE INITIALLY DEFERRED on the foreign key "
                                          "over ({})",
                                          comma_list(fk.columns)));
        }
    }

    const auto indexes = desired_indexes(wanted);

    for (const auto& live : actual.indexes) {
        if (live.primary) {
            continue;  // regenerated with the table
        }
        if (live.constraint_backed) {
            // An inline UNIQUE. The rebuild writes no constraint, so what
            // replaces it is a unique index of the model's over the same
            // columns -- and nothing else does.
            const bool replaced =
                std::any_of(indexes.begin(), indexes.end(), [&](const Index& index) {
                    return index.unique && same_names(index.columns, live.columns);
                });
            if (!replaced) {
                lost.push_back(detail::format("UNIQUE ({})", comma_list(live.columns)));
            }
            continue;
        }
        if (modellable_index(live, actual)) {
            continue;  // an ordinary index: in the model, or dropped in the open
        }
        lost.push_back(live.expression ? detail::format("expression index '{}'", live.name)
                       : live.partial  ? detail::format("partial index '{}'", live.name)
                                       : detail::format("index '{}' over a generated column",
                                                        live.name));
    }

    return lost;
}

/// `CREATE INDEX`, keeping the sort order and collation the live index has.
///
/// A model says neither, and `pragma_index_list` reports neither, so an index
/// carrying them matched the model exactly -- and was quietly rebuilt
/// ascending and BINARY by the first rebuild of its table, which is a
/// different index to every query that used it.
///
/// Only for an index that is otherwise exactly the model's. Anything else is
/// the model's own change to that index, or a loss `rebuild_losses` names.
[[nodiscard]] std::string decorated_index_sql(std::string_view table, const Index& index,
                                              const SnapshotIndex& live, Dialect dialect) {
    std::string columns;
    for (std::size_t i = 0; i < index.columns.size(); ++i) {
        columns += columns.empty() ? "" : ", ";
        columns += quote_identifier(index.columns[i], dialect);

        // The collation is a name that came off a live database rather than
        // out of a model, and nothing downstream of here can quote it -- the
        // same check `column_definition_sql` makes for the same reason.
        const std::string collation =
            i < live.collations.size() ? live.collations[i] : std::string{};
        if (!collation.empty()) {
            if (const auto bad = collation_problem(collation)) {
                throw schema_error(detail::format("schemata: index '{}' on '{}': {}",
                                                  index.name, table, *bad));
            }
            columns += detail::format(" COLLATE {}", collation);
        }

        if (i < live.descending.size() && live.descending[i]) {
            columns += " DESC";
        }
    }

    return detail::format("CREATE {}INDEX {} ON {} ({})", index.unique ? "UNIQUE " : "",
                          quote_identifier(index.name, dialect),
                          quote_identifier(table, dialect), columns);
}

/// The twelve-step table rebuild, as the statements it is made of.
///
/// SQLite's only table alterations are RENAME, ADD COLUMN and DROP COLUMN.
/// Anything else -- a type, a nullability, a key, a constraint -- means
/// building the table again beside the old one, copying the rows across and
/// swapping them over. The scaffolding that has to sit outside a transaction
/// -- foreign_keys off, foreign_key_check, foreign_keys back on -- belongs to
/// whoever applies this, because a PRAGMA that changes foreign key
/// enforcement is a no-op inside one.
[[nodiscard]] SchemaOperation rebuild_operation(const Table&                      wanted,
                                                const SnapshotTable&              actual,
                                                Dialect                           dialect,
                                                const Collations&                 aliases,
                                                const std::vector<RebuildReason>& reasons,
                                                const SchemaDiff&                 superseded,
                                                const std::set<std::string>& reclaimed,
                                                bool keep_live_defaults) {
    SchemaOperation op;
    op.kind     = OperationKind::rebuild_table;
    op.table    = wanted.name;
    op.severity = Severity::additive;

    // The table is dropped and recreated, which live enforcement would either
    // refuse or answer by cascading the rows away.
    op.suspends_foreign_keys = true;

    // What it costs on an empty table leaves out the reasons that need one,
    // which cost nothing there, and the ones only rows could break; and what
    // it costs once the table has said no row breaks anything leaves out the
    // second kind. Everything else counts in both.
    Severity    when_empty = Severity::additive;
    Severity    when_clean = Severity::additive;
    std::string detail;
    for (const auto& reason : reasons) {
        op.severity          = worst(op.severity, reason.severity);
        op.needs_empty_table = op.needs_empty_table || reason.needs_empty_table;
        if (!reason.needs_empty_table && reason.probes.empty()) {
            when_empty = worst(when_empty, reason.severity);
        }
        if (reason.probes.empty()) {
            when_clean = worst(when_clean, reason.severity);
        }
        op.probes.insert(op.probes.end(), reason.probes.begin(), reason.probes.end());
        if (!reason.new_foreign_key.empty()) {
            op.new_foreign_keys.push_back(reason.new_foreign_key);
        }
        // Each with its own reason's probes: the rebuild as a whole may be
        // destructive for something else.
        if (!reason.arriving_check.empty()) {
            op.arriving_checks.push_back(ArrivingConstraint{reason.arriving_check, reason.probes});
        }
        if (!reason.arriving_foreign_key.empty()) {
            op.arriving_foreign_keys.push_back(
                ArrivingConstraint{reason.arriving_foreign_key, reason.probes});
        }
        detail += detail.empty() ? "" : "; ";
        detail += reason.description;
    }
    // Everything the rebuild absorbs counts towards how dangerous it is: a
    // rebuild that also drops a column is as destructive as the drop.
    for (const auto& other : superseded.operations) {
        op.severity = worst(op.severity, other.severity);
        when_empty  = worst(when_empty, other.severity);
        when_clean  = worst(when_clean, other.severity);
        detail += "; " + other.description;
    }
    op.description = detail::format("rebuild table '{}' ({})", wanted.name, detail);

    // What the regenerated statement could not say. Destructive even when
    // every reason above was widening: the rows survive and a rule the
    // database has been keeping does not.
    const auto lost = rebuild_losses(wanted, actual);
    op.severity_when_empty = when_empty;
    op.severity_when_clean = when_clean;
    if (!lost.empty()) {
        op.severity            = Severity::destructive;
        op.severity_when_empty = Severity::destructive;
        op.severity_when_clean = Severity::destructive;
        op.description += detail::format(" -- it would lose what the model cannot declare: {}",
                                         comma_list(lost));
    }

    // A name in Schemata's reserved space, so it cannot collide with anything
    // a user schema contains and the leftovers of a rebuild that died halfway
    // are recognisable for what they are.
    const std::string staging = detail::format("{}rebuild_{}", internal_table_prefix,
                                               wanted.name);

    // Leftovers are rare -- the whole rebuild is one transaction -- but they
    // are invisible to the snapshot, which filters the internal prefix out,
    // so without this a crashed rebuild would leave the next one failing on
    // a bare "table already exists" with nothing able to see why.
    op.statements.push_back(detail::format("DROP TABLE IF EXISTS {}",
                                           quote_identifier(staging, dialect)));

    Table staged = wanted;
    staged.name  = staging;

    // AUTOINCREMENT comes from the live table, not the model.
    //
    // The keyword is not compared -- a model matches a key with or without it
    // -- so a model that never mentions it is the ordinary case for a table
    // that has it, and regenerating CREATE TABLE from that model alone would
    // quietly take it away. What it promises is that a key is never handed
    // out twice, which is exactly the promise a rebuild is otherwise at pains
    // to keep: the sqlite_sequence mark is put back further down for the same
    // reason. Losing the keyword would make that restoration pointless.
    for (Column& column : staged.columns) {
        const SnapshotColumn* live = actual.find_column(column.name);
        if (live != nullptr && live->autoincrement) {
            column.autoincrement = true;
        }
        // A rebuild made only to move columns changes their place and nothing
        // else. Defaults are not compared, so the live one is kept as SQLite
        // holds it, where any other rebuild writes the model's.
        if (live != nullptr && keep_live_defaults) {
            column.default_sql = live->default_sql;
        }
    }

    // Declared types come from the live table wherever the two sides already
    // agree about the type, so a column written as NUMERIC(10,2), DATE or
    // TIMESTAMP goes back as that -- SQLite keeps the text, and other readers
    // go by it.
    //
    // Not across a change of STRICT. Into a STRICT table, VARCHAR(32) and
    // DATETIME are refused; out of one, REAL is what a decimal was stored as
    // there and not what it should be declared as anywhere else.
    ColumnTypes types;
    for (const auto& column : wanted.columns) {
        const SnapshotColumn* live = actual.find_column(column.name);
        if (live == nullptr || wanted.strict != actual.strict) {
            continue;
        }
        auto declared = carried_declared_type(column, *live, dialect);
        if (!declared.empty()) {
            types.set(column.name, declared);
        }
    }

    // Collations come from the live table where the model does not speak for
    // them. Without this the rebuild silently re-collates every such column
    // to the database default, because it regenerates CREATE TABLE from a
    // model that never knew.
    op.statements.push_back(create_table_sql(
        staged, dialect, table_collations(wanted, &actual, aliases, dialect), types));

    // Only the columns both sides have can be carried over. A column the
    // model adds arrives at its default, and one the model dropped is left
    // behind -- which is exactly what the superseded add and drop operations
    // would have done.
    std::string carried;
    for (const auto& column : wanted.columns) {
        if (actual.find_column(column.name) == nullptr) {
            continue;
        }
        carried += carried.empty() ? "" : ", ";
        carried += quote_identifier(column.name, dialect);
    }
    if (!carried.empty()) {
        op.statements.push_back(detail::format("INSERT INTO {} ({}) SELECT {} FROM {}",
                                               quote_identifier(staging, dialect), carried,
                                               carried,
                                               quote_identifier(wanted.name, dialect)));
    } else if (!actual.columns.empty()) {
        // Nothing in common, so there is nothing to bring across and the
        // table comes back empty. Said out loud rather than left for the
        // reader to infer from a missing statement, and destructive whatever
        // the individual differences were.
        op.severity            = Severity::destructive;
        op.severity_when_clean = Severity::destructive;
        op.description += " -- no column survives the change, so every row is discarded";
    }

    op.statements.push_back(drop_table_sql(wanted.name, dialect));
    op.statements.push_back(rename_table_sql(staging, wanted.name, dialect));

    // DROP TABLE took the AUTOINCREMENT high-water mark with it, and the copy
    // re-derived it from the rows that survived. Put the old one back, or the
    // next insert reuses an id a deleted row once had -- which is the only
    // thing AUTOINCREMENT buys over a plain rowid alias. Two statements
    // because the row exists only if something was copied.
    if (actual.identity_sequence) {
        const auto name = sql_literal(wanted.name);
        op.statements.push_back(detail::format(
            "INSERT INTO sqlite_sequence (name, seq) SELECT {}, {} "
            "WHERE NOT EXISTS (SELECT 1 FROM sqlite_sequence WHERE name = {})",
            name, *actual.identity_sequence, name));
        op.statements.push_back(detail::format(
            "UPDATE sqlite_sequence SET seq = {} WHERE name = {} AND seq < {}",
            *actual.identity_sequence, name, *actual.identity_sequence));
    }

    // Indexes go in after the rename, under the real table name: index names
    // are unique across the whole schema, so they cannot be created while the
    // old table still holds them.
    //
    // An index that is already exactly the model's keeps the sort order and
    // collation it has, which the model cannot say and the rebuild would
    // otherwise drop. One the model has changed is written the model's way,
    // and one no model can declare at all is named in the description above
    // rather than regenerated from nothing.
    for (const auto& index : desired_indexes(wanted)) {
        const SnapshotIndex* live = actual.find_index(index.name);
        op.statements.push_back(live != nullptr && index_matches(index, *live)
                                    ? decorated_index_sql(wanted.name, index, *live, dialect)
                                    : create_index_sql(wanted.name, index, dialect));
    }

    // DROP TABLE took the triggers with it. The one standing in for
    // on_update_now is modelled, so it is regenerated from the model like an
    // index; the rest are not, and go back exactly as they were found.
    for (auto& statement : table_trigger_statements(wanted, dialect)) {
        op.statements.push_back(std::move(statement));
    }
    for (const auto& trigger : actual.triggers) {
        if (trigger.modelled) {
            continue;  // regenerated above, from the model's current column
        }
        if (reclaimed.contains(trigger.name)) {
            // Another table needs this name and the diff has already dropped
            // it. Putting it back here would hand the name straight back and
            // leave the CREATE TRIGGER that wanted it failing again.
            continue;
        }
        op.statements.push_back(trigger.sql);
    }

    return op;
}

} // namespace

// ---------------------------------------------------------------------------

std::string_view to_string(OperationKind kind) noexcept {
    switch (kind) {
        case OperationKind::create_table:     return "create_table";
        case OperationKind::drop_table:       return "drop_table";
        case OperationKind::add_column:       return "add_column";
        case OperationKind::drop_column:      return "drop_column";
        case OperationKind::alter_column:     return "alter_column";
        case OperationKind::create_index:     return "create_index";
        case OperationKind::drop_index:       return "drop_index";
        case OperationKind::add_foreign_key:  return "add_foreign_key";
        case OperationKind::drop_foreign_key: return "drop_foreign_key";
        case OperationKind::add_check:        return "add_check";
        case OperationKind::create_trigger:   return "create_trigger";
        case OperationKind::drop_trigger:     return "drop_trigger";
        case OperationKind::rebuild_table:    return "rebuild_table";
        case OperationKind::alter_primary_key: return "alter_primary_key";
        case OperationKind::drop_check:       return "drop_check";
        case OperationKind::alter_table_collation: return "alter_table_collation";
        case OperationKind::reorder_columns:  return "reorder_columns";
        case OperationKind::rename_column:    return "rename_column";
    }
    return "unknown";
}

std::string_view to_string(Severity severity) noexcept {
    switch (severity) {
        case Severity::additive:    return "additive";
        case Severity::widening:    return "widening";
        case Severity::destructive: return "destructive";
    }
    return "unknown";
}

bool SchemaDiff::has_destructive() const noexcept {
    return std::any_of(operations.begin(), operations.end(), [](const SchemaOperation& op) {
        return op.severity == Severity::destructive;
    });
}

std::vector<const SchemaOperation*> SchemaDiff::destructive() const {
    std::vector<const SchemaOperation*> out;
    for (const auto& op : operations) {
        if (op.severity == Severity::destructive) {
            out.push_back(&op);
        }
    }
    return out;
}

std::vector<std::string> SchemaDiff::statements() const {
    std::vector<std::string> out;
    for (const auto& op : operations) {
        out.insert(out.end(), op.statements.begin(), op.statements.end());
    }
    return out;
}

std::string SchemaDiff::report() const {
    std::string notes;
    for (const auto& notice : notices) {
        notes += detail::format("  [     notice] {}\n", notice);
    }
    if (operations.empty()) {
        return notes.empty() ? std::string("schema matches the model\n")
                             : "schema matches the model, with notices:\n" + notes;
    }

    std::string out = detail::format("{} difference(s) between the model and the database:\n",
                                     operations.size());
    for (const auto& op : operations) {
        out += detail::format("  [{:>11}] {}\n", to_string(op.severity), op.description);
    }

    const auto risky = destructive();
    if (!risky.empty()) {
        out += detail::format(
            "\n{} of these are destructive and will not be applied without an explicit "
            "opt-in.\n",
            risky.size());
    }
    if (!notes.empty()) {
        out += "\nNotices, which are not drift:\n" + notes;
    }
    return out;
}

// ---------------------------------------------------------------------------

std::vector<const Table*> creation_order(const Model&              model,
                                         std::vector<std::string>* cyclic) {
    // Kahn's algorithm over "table A must exist before table B" edges.
    std::map<std::string, const Table*>      by_name;
    std::map<std::string, std::set<std::string>> depends_on;
    std::map<std::string, std::set<std::string>> required_by;

    for (const auto& table : model.tables()) {
        by_name[table.name] = &table;
        depends_on[table.name];
    }

    for (const auto& table : model.tables()) {
        for (const auto& fk : table.foreign_keys) {
            // A self-reference is satisfied by the table's own creation, and
            // a key into another schema by that schema's: it orders nothing
            // here, whatever its table happens to be called.
            if (fk.referenced_table.empty() || !fk.referenced_schema.empty() ||
                fk.referenced_table == table.name) {
                continue;
            }
            if (!by_name.contains(fk.referenced_table)) {
                continue;  // outside the model; validate() reports it
            }
            depends_on[table.name].insert(fk.referenced_table);
            required_by[fk.referenced_table].insert(table.name);
        }
    }

    std::vector<const Table*> ordered;
    std::set<std::string>     ready;
    for (const auto& [name, deps] : depends_on) {
        if (deps.empty()) {
            ready.insert(name);
        }
    }

    auto remaining = depends_on;
    while (!ready.empty()) {
        // Alphabetical within a level, so the order is reproducible.
        const std::string name = *ready.begin();
        ready.erase(ready.begin());
        ordered.push_back(by_name[name]);

        for (const auto& dependent : required_by[name]) {
            auto& deps = remaining[dependent];
            deps.erase(name);
            if (deps.empty()) {
                ready.insert(dependent);
            }
        }
        remaining.erase(name);
    }

    if (cyclic != nullptr) {
        cyclic->clear();
        for (const auto& [name, deps] : remaining) {
            if (!deps.empty()) {
                cyclic->push_back(name);
            }
        }
    }

    // Anything left is in a cycle. It still has to be created, just without
    // its foreign keys until every table exists.
    for (const auto& [name, deps] : remaining) {
        if (!deps.empty()) {
            ordered.push_back(by_name[name]);
        }
    }

    return ordered;
}

/// Where an operation has to sit relative to the others on its table.
///
/// Dependencies all run one way. An index, a foreign key and a trigger each
/// name columns, so everything that references a column has to be torn down
/// before the column work and built back up after it.
///
/// Emitting them in the order they are discovered -- columns, then indexes,
/// then triggers, then keys -- puts the drops in exactly the wrong order, and
/// the engines say so: SQLite refuses to drop a column an index or a trigger
/// still mentions, and InnoDB refuses to drop one a foreign key needs. On
/// SQLite that is unrecoverable, because the same diff is proposed again on
/// every run and fails the same way.
///
/// The phases are ordered across the whole diff, not just within a table: see
/// `diff_rank`, which is what actually places each operation.
[[nodiscard]] int operation_phase(OperationKind kind) noexcept {
    switch (kind) {
        // Teardown, outermost first: a foreign key can rest on an index, so
        // the key comes off before the index backing it.
        case OperationKind::drop_trigger:
            return 0;
        case OperationKind::drop_foreign_key:
            return 1;
        case OperationKind::drop_index:
        case OperationKind::drop_check:  // before a column it names can go
        case OperationKind::alter_table_collation:  // before a column takes it up
            return 2;

        // The column work itself, and table-level work, which never shares a
        // diff with column-level work anyway.
        case OperationKind::add_column:
        case OperationKind::alter_column:
        case OperationKind::drop_column:
        case OperationKind::create_table:
        case OperationKind::drop_table:
        case OperationKind::rebuild_table:
        case OperationKind::alter_primary_key:
        case OperationKind::reorder_columns:  // after the table's adds and alters
        case OperationKind::rename_column:    // placed by its own rank: see diff_schema
            return 3;

        // Buildup, mirroring the teardown: a new index may well cover a
        // column added moments earlier.
        case OperationKind::create_index:
        case OperationKind::add_check:
            return 4;
        case OperationKind::add_foreign_key:
            return 5;
        case OperationKind::create_trigger:
            return 6;
    }
    return 3;
}

/// Where an operation sits in the whole diff.
///
/// One order for every table at once, because the dependencies cross tables.
/// A leftover table holding a foreign key onto a column the model drops
/// blocks that column's teardown, and while every drop_table was appended
/// after all the kept tables' work, InnoDB refused the kept table's DROP INDEX
/// (1553) because of the one table scheduled last.
///
/// So, from first to last:
///
///   - a trigger name another table is holding, which blocks a CREATE;
///   - the kept tables' triggers and foreign keys, including their keys onto
///     leftover tables, which would otherwise hold those tables up;
///   - the leftover tables, and first the keys that tie some of them into a
///     reference cycle. Dropping a table never needs anything else gone
///     first, and it frees the names and the references it held;
///   - the kept tables' indexes, which a leftover's key might have needed;
///   - new tables, before anything on an existing table can reference them;
///   - the kept tables' column work, then everything built back up.
[[nodiscard]] int diff_rank_for_existing(OperationKind kind) noexcept {
    const int phase = operation_phase(kind);
    if (phase < 2) {
        return 10 + phase;  // 10 triggers, 11 foreign keys
    }
    if (phase == 2) {
        return 30;  // indexes
    }
    return 50 + phase;  // 53 columns and rebuilds, 54 indexes, 55 keys, 56 triggers
}

inline constexpr int reclaim_rank         = 0;
inline constexpr int rename_column_rank   = 5;
inline constexpr int extra_key_rank       = 20;
inline constexpr int extra_table_rank     = 21;
inline constexpr int create_table_rank    = 40;

namespace {

/// The leftover tables, in an order they can be dropped in.
struct ExtraTables {
    std::vector<const SnapshotTable*> tables;

    /// Tables no order can drop, because each is referenced by another.
    std::set<const SnapshotTable*> cyclic;

    /// The keys between those tables, which have to come off before any of
    /// them can go.
    std::vector<std::pair<const SnapshotTable*, const SnapshotForeignKey*>> cycle_keys;
};

} // namespace

/// Whether the model declares this live table.
///
/// The mirror of `SchemaSnapshot::find`, and it has to fold the same way.
/// Asking the model for `orderline` when it declares `OrderLine` says no,
/// and on a folding server that answer turns a table the model owns into one
/// it does not -- proposed for dropping, on a `drop_extra_tables` run.
[[nodiscard]] bool model_declares(const Model& desired, const SchemaSnapshot& actual,
                                  std::string_view live) {
    if (!actual.folds_table_names) {
        return desired.find_table(live) != nullptr;
    }
    for (const auto& table : desired.tables()) {
        if (actual.same_table_name(table.name, live)) {
            return true;
        }
    }
    return false;
}

/// Whether the model retires this live table (`Model::retire_table`),
/// compared as the server compares table names.
[[nodiscard]] bool model_retires(const Model& desired, const SchemaSnapshot& actual,
                                 std::string_view live) {
    const auto& retired = desired.retired_tables();
    return std::any_of(retired.begin(), retired.end(), [&](const std::string& name) {
        return actual.same_table_name(name, live);
    });
}

/// Whether a run drops this live table: one the model does not declare, and
/// either retires or -- on a `drop_extra_tables` run -- leaves out. Never a
/// SQLite shadow table, which goes with the virtual table owning it, nor a
/// virtual table the model has not retired by name.
[[nodiscard]] bool run_drops(const Model& desired, const SchemaSnapshot& actual,
                             const SnapshotTable& live, bool extras) {
    if (model_declares(desired, actual, live.name) || !live.shadow_of.empty()) {
        return false;
    }
    // A table another model owns, which a key of this one references
    // (SCH-0054): never this model's to drop, extras or not.
    for (const auto& table : desired.tables()) {
        for (const auto& fk : table.foreign_keys) {
            if (fk.unowned && actual.same_table_name(fk.referenced_table, live.name)) {
                return false;
            }
        }
    }
    if (model_retires(desired, actual, live.name)) {
        return true;
    }
    return extras && !live.virtual_table;
}

/// Refuse a run that would drop a retired table while a table it leaves
/// standing, and does not declare, holds a key onto it: the DROP would fail
/// partway through the plan -- MySQL refuses it (3730), SQLite refuses the
/// rows the key protects -- and the key is not the model's to drop. A key
/// from a table the model keeps is the model's, and comes off first.
void refuse_keys_into_retired(const Model& desired, const SchemaSnapshot& actual,
                              bool extras) {
    std::string held;
    for (const auto& live : actual.tables) {
        if (model_declares(desired, actual, live.name) ||
            run_drops(desired, actual, live, extras)) {
            continue;
        }
        for (const auto& fk : live.foreign_keys) {
            if (!fk.referenced_schema.empty() ||
                actual.same_table_name(fk.referenced_table, live.name) ||
                !model_retires(desired, actual, fk.referenced_table) ||
                actual.find(fk.referenced_table) == nullptr) {
                continue;
            }
            // SQLite reports no key's name, and the one its snapshot holds is
            // made up: such a key is named by its columns.
            std::string key;
            if (is_mysql_family(actual.dialect) && !fk.name.empty()) {
                key = detail::format("foreign key '{}'", fk.name);
            } else {
                key = fk.name.empty() ? "an unnamed foreign key (" : "the foreign key (";
                for (std::size_t i = 0; i < fk.columns.size(); ++i) {
                    key += (i == 0 ? "" : ", ") + fk.columns[i];
                }
                key += ")";
            }
            held += detail::format("  - {} on '{}', onto '{}'\n", key, live.name,
                                   fk.referenced_table);
        }
    }
    if (!held.empty()) {
        throw schema_error(detail::format(
            "schemata: the model retires a table that a table it does not declare still "
            "references, and dropping it would fail partway through the run:\n{}"
            "Those keys are not the model's to drop. Drop them first, or declare or retire "
            "the tables holding them.",
            held));
    }
}

/// The order extra tables can actually be dropped in.
///
/// A parent cannot go while a child still references it, so this is the
/// reverse of the order they would be created in. `creation_order()` does the
/// same sort over the model; this one has only the snapshot to go on, which
/// is the whole point -- these tables are not in the model at all.
///
/// Only references between tables that are *both* going are considered. A
/// table that is staying and references one that is going has that key taken
/// off as its own teardown, which runs first.
///
/// A cycle among them has no order: MySQL refuses the first DROP outright
/// and MariaDB and SQLite refuse it as soon as a row on the other side points
/// at it. That used to be emitted as it stood, for the server to refuse on
/// every run -- a wedge for tables the caller had asked to be rid of, when the
/// snapshot holds every constraint that makes the cycle. So the cycle is
/// reported, and the caller breaks it: the MySQL family drops those keys
/// first, and SQLite, which cannot drop a constraint, drops the tables with
/// enforcement off.
[[nodiscard]] ExtraTables drop_order(const SchemaSnapshot& actual, const Model& desired,
                                     bool extras) {
    std::vector<const SnapshotTable*> remaining;
    for (const auto& live : actual.tables) {
        // A virtual table is not something a model can declare, so it is not
        // the model's to drop unless it retires it by name -- and neither are
        // the ordinary tables its module keeps its data in. Every model of
        // such a database read as having dropped all six of an FTS5 table's
        // tables, and dropping a shadow table leaves the virtual table that
        // owns it with its index gone and its own definition still in place:
        // the next query against it fails inside the module, on a database
        // nothing else had touched.
        //
        // Left out of the diff like an index no model could express, rather
        // than reported as drift nobody can heal. `run_drops()` says which
        // tables go: those the model retires, and on a `drop_extra_tables`
        // run every other it leaves out.
        if (!run_drops(desired, actual, live, extras)) {
            continue;
        }
        remaining.push_back(&live);
    }

    ExtraTables out;
    out.tables.reserve(remaining.size());

    // Whether `from` holds a key onto `to`. A self-reference goes with the
    // table, so it holds nothing up.
    const auto references = [&](const SnapshotTable* from, const SnapshotTable* to) {
        return from != to &&
               std::any_of(from->foreign_keys.begin(), from->foreign_keys.end(),
                           [&](const SnapshotForeignKey& fk) {
                               return fk.referenced_schema.empty() &&
                                      actual.same_table_name(fk.referenced_table, to->name);
                           });
    };

    // A table is ready to go once nothing still going references it, so this
    // emits children first and works outwards to the parents.
    while (!remaining.empty()) {
        std::vector<const SnapshotTable*> held;
        for (const SnapshotTable* table : remaining) {
            const bool referenced =
                std::any_of(remaining.begin(), remaining.end(),
                            [&](const SnapshotTable* other) { return references(other, table); });
            if (referenced) {
                held.push_back(table);
            } else {
                out.tables.push_back(table);
            }
        }

        if (held.size() == remaining.size()) {
            // Every one of them is held by another. The keys between them are
            // what has to give; once those are gone the order stops mattering.
            for (const SnapshotTable* table : held) {
                out.cyclic.insert(table);
                for (const auto& fk : table->foreign_keys) {
                    const bool within =
                        std::any_of(held.begin(), held.end(), [&](const SnapshotTable* other) {
                            return other != table && fk.referenced_schema.empty() &&
                                   actual.same_table_name(fk.referenced_table, other->name);
                        });
                    if (within) {
                        out.cycle_keys.emplace_back(table, &fk);
                    }
                }
            }
            out.tables.insert(out.tables.end(), held.begin(), held.end());
            break;
        }
        remaining = std::move(held);
    }

    return out;
}

/// Trigger names the model needs that a different table is already holding.
///
/// SQLite scopes a trigger name to the database, not to the table it fires
/// on, and `on_update_trigger_name()` derives one from the table and column
/// alone. Rename a table out of band and its trigger goes with it under the
/// old name; the model still declares the old table, so the diff proposes
/// creating it -- and `CREATE TRIGGER` fails on a name that is taken, which
/// rolls the whole transaction back, `CREATE TABLE` included. It fails again
/// on the next run and on every run after that. `drop_extra_tables` does not
/// rescue it either: the create runs before the drop.
///
/// The name is in Schemata's own generated shape, so whatever holds it is
/// this library's leftover rather than anyone's deliberate object. Reclaiming
/// it is still a real drop of a trigger that has been rewriting a column, so
/// it is an operation of its own -- destructive, named, and visible in the
/// plan -- rather than an `IF EXISTS` nobody would ever see.
///
/// Maps the name to the table currently holding it, which is the one fact the
/// old failure never said.
[[nodiscard]] std::map<std::string, std::string> triggers_held_elsewhere(
    const Model& desired, const SchemaSnapshot& actual, Dialect dialect) {
    std::map<std::string, std::string> held;
    if (is_mysql_family(dialect)) {
        return held;  // the clause is part of the column definition there
    }

    for (const auto& table : desired.tables()) {
        for (const auto& column : table.columns) {
            if (!column.on_update_now) {
                continue;
            }
            const auto wanted = on_update_trigger_name(table.name, column.name);
            for (const auto& live : actual.tables) {
                if (actual.same_table_name(live.name, table.name)) {
                    continue;  // its own, and compared as its own
                }
                for (const auto& trigger : live.triggers) {
                    if (same_name(trigger.name, wanted)) {
                        held.emplace(wanted, live.name);
                    }
                }
            }
        }
    }
    return held;
}

namespace {

/// Whether `names` holds `name`, under the engines' column-name fold.
[[nodiscard]] bool names_hold(const std::vector<std::string>& names, std::string_view name) {
    return std::any_of(names.begin(), names.end(),
                       [&](const std::string& n) { return same_name(n, name); });
}

/// A key's columns the way a drift report lists them: `(id, code)`, or
/// `(none)` for a table without one.
[[nodiscard]] std::string key_list(const std::vector<std::string>& names) {
    if (names.empty()) {
        return "(none)";
    }
    std::string out;
    for (const auto& name : names) {
        out += out.empty() ? "(" : ", ";
        out += name;
    }
    return out + ")";
}

/// The columns a table is keyed on live, and the ones the model keys it on.
struct KeyChange {
    std::vector<std::string> from;
    std::vector<std::string> to;
};

/// The model's primary key, when the live table is keyed on other columns.
///
/// Never compared before. A model keyed on `code` over a table keyed on `id`
/// read clean on every engine, the database went on holding rows the model
/// calls one, and removing one entity deleted every row that shared its key.
///
/// Membership, not order. Both sides list key columns in the order the columns
/// stand in the table rather than their order within the key, so comparing
/// order would call a composite key declared over reordered columns a
/// different key -- and go on calling it that after moving it, on every run.
[[nodiscard]] std::optional<KeyChange> primary_key_change(const Table&         wanted,
                                                          const SnapshotTable& actual) {
    KeyChange change;
    for (const Column* column : wanted.key_columns()) {
        change.to.push_back(column->name);
    }
    for (const SnapshotColumn* column : actual.key_columns()) {
        change.from.push_back(column->name);
    }

    const bool same = change.from.size() == change.to.size() &&
                      std::all_of(change.to.begin(), change.to.end(), [&](const std::string& n) {
                          return names_hold(change.from, n);
                      });
    if (same) {
        return std::nullopt;
    }
    return change;
}

/// Move a table's primary key on the MySQL family, in one statement.
///
/// `DROP PRIMARY KEY, ADD PRIMARY KEY` in one ALTER, so the table is never
/// without a key between the two, and because an AUTO_INCREMENT column has to
/// be a key whenever a statement ends (1075). That rule is also what decides
/// what else has to travel in the statement:
///
///   - an identity column joining the key, whether being added or being made
///     identity, which cannot stand for a moment before the key does;
///   - an identity column leaving the key, whose AUTO_INCREMENT has to come off
///     in the same statement: the model's own MODIFY where it keeps the column,
///     and a MODIFY to the live type where it drops it, the drop following.
///
/// Everything else keeps its own operation. The key goes in after the table's
/// column additions and changes, so a key onto a column this run adds, or
/// makes NOT NULL, finds it ready; and before the drops, so a key column
/// leaving the table has left the key first. A foreign key onto the old key is
/// recreated around this by its own table's diff, as the teardown and build-up
/// it already is.
///
/// Destructive whatever it absorbs: rows the model calls duplicates refuse the
/// new key, and the table is rewritten.
void alter_primary_key(SchemaDiff& table_diff, const Table& wanted, const SnapshotTable& actual,
                       const KeyChange& change, Dialect dialect) {
    const std::string prefix =
        detail::format("ALTER TABLE {} ", quote_identifier(wanted.name, dialect));

    SchemaOperation op;
    op.kind        = OperationKind::alter_primary_key;
    op.severity    = Severity::destructive;
    op.table       = wanted.name;
    op.object      = "PRIMARY";
    op.description = detail::format("change primary key of '{}' from {} to {}", wanted.name,
                                    key_list(change.from), key_list(change.to));

    std::vector<std::string>     clauses;
    std::set<std::string>        carried;
    std::vector<SchemaOperation> kept;
    kept.reserve(table_diff.operations.size());

    for (auto& other : table_diff.operations) {
        bool rides = false;
        if ((other.kind == OperationKind::add_column ||
             other.kind == OperationKind::alter_column) &&
            other.statements.size() == 1 && other.statements.front().starts_with(prefix)) {
            const Column*         column = model_column(wanted, other.object);
            const SnapshotColumn* live   = actual.find_column(other.object);
            const bool joins  = column != nullptr && column->identity &&
                               names_hold(change.to, column->name);
            const bool leaves = live != nullptr && live->identity && live->primary_key &&
                                !names_hold(change.to, live->name);
            rides = joins || leaves;
        }
        if (!rides) {
            kept.push_back(std::move(other));
            continue;
        }
        carried.insert(ascii_lower(other.object));
        clauses.push_back(other.statements.front().substr(prefix.size()));
        op.severity = worst(op.severity, other.severity);
        op.description += "; " + other.description;
    }

    // An identity column leaving the key that nothing above rewrites: one the
    // model is dropping. Its AUTO_INCREMENT goes here so the key can move; the
    // column itself goes with the drop that follows.
    for (const SnapshotColumn* live : actual.key_columns()) {
        if (live->identity && !names_hold(change.to, live->name) &&
            !carried.contains(ascii_lower(live->name))) {
            clauses.push_back(detail::format("MODIFY COLUMN {} {} NOT NULL",
                                             quote_identifier(live->name, dialect),
                                             live->declared_type));
        }
    }

    if (!change.from.empty()) {
        clauses.push_back("DROP PRIMARY KEY");
    }
    if (!change.to.empty()) {
        std::string columns;
        for (const auto& name : change.to) {
            columns += columns.empty() ? "" : ", ";
            columns += quote_identifier(name, dialect);
        }
        clauses.push_back(detail::format("ADD PRIMARY KEY ({})", columns));
    }

    std::string statement = prefix;
    for (std::size_t i = 0; i < clauses.size(); ++i) {
        statement += i == 0 ? "" : ", ";
        statement += clauses[i];
    }
    op.statements.push_back(std::move(statement));

    const auto at = std::find_if(kept.begin(), kept.end(), [](const SchemaOperation& o) {
        return o.kind == OperationKind::drop_column || operation_phase(o.kind) > 3;
    });
    kept.insert(at, std::move(op));
    table_diff.operations = std::move(kept);
}

/// Whether this column change is one a foreign key cannot stand through.
///
/// `type_matches` answers most of it -- the type itself, its signedness and its
/// length or precision -- and the key adds three more. A collation, because a
/// key compares text and the two ends have to compare it the same way. Identity,
/// because MySQL will not add or take away AUTO_INCREMENT on a column a key
/// names. And an enumeration's values, which are part of the type on the MySQL
/// family however they are stored.
///
/// So this is `column_matches` less the two things either end may change alone:
/// nullability, and the on-update clause. Spelled out rather than asked by
/// neutralising those two on a copy and calling `column_matches`, which would
/// quietly start answering a different question every time that function grows.
[[nodiscard]] bool retypes_column(const Column& wanted, const SnapshotColumn& live,
                                  const Collations& aliases, Dialect dialect) {
    return !type_matches(wanted, live, dialect) ||
           (!is_mysql_family(dialect) && sqlite_signedness_differs(wanted, live)) ||
           !identity_matches(wanted, live, dialect) || wanted.allowed != live.allowed ||
           collation_differs(expected_collation(wanted, &live, aliases, dialect), live,
                             dialect);
}

/// Whether a table this run creates has a foreign key onto a column the same
/// run retypes.
///
/// A new table is created before any existing table's column work, so its keys
/// name those columns as they still are. MySQL refuses a CREATE whose key does
/// not match the column it references (3780) and MariaDB refuses it as errno
/// 150, so a model that widens a key and adds a table referencing it -- one
/// model, one run -- could not be applied at all: every attempt died on the
/// CREATE, and the column work it was waiting for never ran. Lifting the key
/// cannot help, the way it does for a key that already exists, because there is
/// nothing live to lift. Such a table is created bare instead and its keys
/// attached after the column work, exactly as a dependency cycle already is.
[[nodiscard]] bool references_a_column_being_retyped(const Table&          table,
                                                     const Model&          desired,
                                                     const SchemaSnapshot& actual,
                                                     Dialect               dialect) {
    for (const auto& fk : table.foreign_keys) {
        if (fk.referenced_table.empty() || !fk.referenced_schema.empty()) {
            continue;  // unresolved, or into another schema, which this run does not change
        }
        const SnapshotTable* live   = actual.find(fk.referenced_table);
        const Table*         target = desired.find_table(fk.referenced_table);
        if (live == nullptr || target == nullptr) {
            continue;  // itself new, so it is created as the model describes it
        }
        for (const auto& name : fk.referenced_columns) {
            const Column*         column  = model_column(*target, name);
            const SnapshotColumn* current = live->find_column(name);
            if (column != nullptr && current != nullptr &&
                retypes_column(*column, *current, desired.collations(), dialect)) {
                return true;
            }
        }
    }
    return false;
}

/// A column this diff changes in a way a foreign key on either side of it
/// cannot stand through.
struct RetypedColumn {
    std::string table;  // as the model spells it
    std::string column;
    Severity    severity = Severity::widening;

    /// What it costs once the table has answered its probes -- `severity`
    /// where it has none. See `SchemaOperation::probes`.
    Severity severity_when_clean = Severity::widening;

    /// Whether it moves the column to another collation, which changes what
    /// a key over it calls equal.
    bool recollates = false;
};

/// Collect the table's column changes that touch more than nullability or the
/// on-update clause: the type, signedness, length, precision, collation or
/// identity -- everything a foreign key requires the two sides to agree on.
void note_retyped_columns(const SchemaDiff& table_diff, const Table& wanted,
                          const SnapshotTable& actual, const Collations& aliases,
                          Dialect dialect, std::vector<RetypedColumn>& retyped) {
    for (const auto& op : table_diff.operations) {
        if (op.kind != OperationKind::alter_column) {
            continue;
        }
        const Column*         column = model_column(wanted, op.object);
        const SnapshotColumn* live   = actual.find_column(op.object);
        if (column == nullptr || live == nullptr) {
            continue;
        }
        if (retypes_column(*column, *live, aliases, dialect)) {
            retyped.push_back(RetypedColumn{
                wanted.name, column->name, op.severity,
                op.probes.empty() ? op.severity : op.severity_when_clean,
                collation_differs(expected_collation(*column, live, aliases, dialect), *live,
                                  dialect)});
        }
    }
}

/// Take every standing foreign key off a column the diff retypes, and put it
/// back once the column work is done.
///
/// MySQL refuses to MODIFY either side of a key into a type the other does not
/// share (3780), and MariaDB refuses to change a column a key uses at all
/// (1833), lengthening included. Widening a key and the column that references
/// it together is the ordinary way a model grows, and it failed on every run:
/// whichever MODIFY went first left the two sides disagreeing.
///
/// Built from the round-3 phases rather than beside them: the drop is teardown
/// and the add build-up, so they land around all the column work at once, on
/// both tables. One drop and one add per key however many of its columns
/// change. A key this diff already takes off -- being recreated, or not in the
/// model -- needs nothing more. A live key the model does not declare on a
/// table it does not declare is left alone, and the server says why.
///
/// At the severity of the change that needs it, not the destructive one a new
/// key carries: the key was enforced a moment earlier over the same rows, so
/// re-adding it cannot find an orphan the column change did not create -- and
/// only a destructive change can create one, or a collation move, which is
/// additive and changes what the key calls equal: `'a'` finds its parent `'A'`
/// under `utf8mb4_0900_ai_ci` and none under `utf8mb4_bin`. A key lifted
/// around a collation move asks the table, then, comparing both ends under the
/// collation they will have: no row left without a parent, and it goes back at
/// the move's severity; any, and it is destructive, saying how many.
void lift_foreign_keys_around_retyped_columns(SchemaDiff& diff, std::vector<int>& ranks,
                                              const Model&                      desired,
                                              const SchemaSnapshot&             actual,
                                              Dialect                           dialect,
                                              const std::vector<RetypedColumn>& retyped) {
    if (!is_mysql_family(dialect) || retyped.empty()) {
        return;
    }

    struct Lift {
        const Table*              holder     = nullptr;
        const SnapshotForeignKey* live       = nullptr;
        const ForeignKey*         declared   = nullptr;
        Severity                  severity   = Severity::additive;
        Severity                  when_clean = Severity::additive;
        bool                      recollates = false;
        std::string               because;

        /// The index InnoDB made for the live key, to rename with it where
        /// the model calls the key something else. See renamed_foreign_key.
        std::string index_from;
    };
    std::vector<Lift> lifts;

    const auto already_dropped = [&](std::string_view table, std::string_view name) {
        return std::any_of(diff.operations.begin(), diff.operations.end(),
                           [&](const SchemaOperation& op) {
                               return op.kind == OperationKind::drop_foreign_key &&
                                      actual.same_table_name(op.table, table) &&
                                      actual.same_table_name(op.object, name);
                           });
    };

    for (const auto& change : retyped) {
        const std::string what = detail::format("{}.{}", change.table, change.column);

        for (const auto& table : desired.tables()) {
            const SnapshotTable* holder = actual.find(table.name);
            if (holder == nullptr) {
                continue;  // created by this diff, at the new type already
            }
            for (const auto& fk : table.foreign_keys) {
                if (fk.referenced_table.empty()) {
                    continue;
                }
                const SnapshotForeignKey* live = find_live_foreign_key(fk, *holder, actual, dialect);
                const bool                renamed = live == nullptr;
                if (renamed) {
                    live = renamed_foreign_key(fk, table, *holder, actual, dialect);
                }
                if (live == nullptr) {
                    continue;  // added by this diff, after the column work
                }
                const bool stands_on =
                    table.name == change.table && names_hold(live->columns, change.column);
                const bool points_at = live->referenced_schema.empty() &&
                                       actual.same_table_name(live->referenced_table, change.table) &&
                                       names_hold(live->referenced_columns, change.column);
                if (!stands_on && !points_at) {
                    continue;
                }
                if (already_dropped(table.name, live->name)) {
                    continue;
                }

                const auto it = std::find_if(lifts.begin(), lifts.end(),
                                             [&](const Lift& l) { return l.live == live; });
                if (it == lifts.end()) {
                    lifts.push_back(Lift{&table, live, &fk, change.severity,
                                         change.severity_when_clean, change.recollates, what,
                                         {}});
                    if (renamed) {
                        // Renamed as it goes back, so the one statement that
                        // would have renamed it in place, under the column
                        // work that cannot run while it stands, is dropped.
                        lifts.back().index_from =
                            backing_index_to_rename(table, *holder, fk, live->name);
                        for (std::size_t i = 0; i < diff.operations.size(); ++i) {
                            const auto& op = diff.operations[i];
                            if (op.kind == OperationKind::add_foreign_key &&
                                op.suspends_foreign_keys &&
                                actual.same_table_name(op.table, table.name) &&
                                actual.same_table_name(op.object, fk.name)) {
                                diff.operations.erase(diff.operations.begin() +
                                                      static_cast<std::ptrdiff_t>(i));
                                ranks.erase(ranks.begin() + static_cast<std::ptrdiff_t>(i));
                                break;
                            }
                        }
                    }
                } else {
                    it->severity   = worst(it->severity, change.severity);
                    it->when_clean = worst(it->when_clean, change.severity_when_clean);
                    it->recollates = it->recollates || change.recollates;
                    if (it->because.find(what) == std::string::npos) {
                        it->because += "', '" + what;
                    }
                }
            }
        }
    }

    for (const auto& lift : lifts) {
        // Around a collation move, the question the re-add has to answer.
        Severity              severity = lift.severity;
        std::vector<RowProbe> probes;
        if (lift.recollates && lift.when_clean != Severity::destructive) {
            const auto under =
                moved_key_collations(*lift.holder, *lift.declared, desired, actual, dialect);
            const bool referenced_exists =
                !lift.declared->referenced_schema.empty() ||
                actual.find(lift.declared->referenced_table) != nullptr;
            probes.push_back(foreign_key_probe(*lift.holder, *lift.declared, referenced_exists,
                                               dialect, &under));
            severity = Severity::destructive;  // until the table has answered
        }

        SchemaOperation drop;
        drop.kind     = OperationKind::drop_foreign_key;
        drop.severity = severity;
        drop.probes   = probes;
        drop.severity_when_clean = lift.when_clean;
        drop.table    = lift.holder->name;
        drop.object   = lift.live->name;
        drop.statements.push_back(drop_foreign_key_sql(lift.holder->name, lift.live->name, dialect));
        drop.description =
            detail::format("lift foreign key '{}' on '{}' around the change to '{}': drop it",
                           lift.live->name, lift.holder->name, lift.because);
        diff.operations.push_back(std::move(drop));
        ranks.push_back(diff_rank_for_existing(OperationKind::drop_foreign_key));

        SchemaOperation add;
        add.kind     = OperationKind::add_foreign_key;
        add.severity = severity;
        add.probes   = std::move(probes);
        add.severity_when_clean = lift.when_clean;
        add.table    = lift.holder->name;
        add.object   = lift.declared->name;
        auto sql = add_foreign_key_sql(lift.holder->name, *lift.declared, dialect);
        if (!lift.index_from.empty()) {
            sql += detail::format(", RENAME INDEX {} TO {}",
                                  quote_identifier(lift.index_from, dialect),
                                  quote_identifier(lift.declared->name, dialect));
        }
        add.statements.push_back(std::move(sql));
        add.description = detail::format(
            "lift foreign key '{}' on '{}' around the change to '{}': add it back",
            lift.live->name, lift.holder->name, lift.because);
        if (lift.live->name != lift.declared->name) {
            add.description += detail::format(" as '{}'", lift.declared->name);
        }
        diff.operations.push_back(std::move(add));
        ranks.push_back(diff_rank_for_existing(OperationKind::add_foreign_key));
    }
}

} // namespace

bool detail::retypes_column(const Column& wanted, const SnapshotColumn& live,
                            const Collations& aliases, Dialect dialect) {
    return schemata::retypes_column(wanted, live, aliases, dialect);
}

std::vector<detail::CheckToPrint> detail::checks_to_print(const Model&          model,
                                                         const SchemaSnapshot& snapshot,
                                                         Dialect               dialect) {
    std::vector<CheckToPrint> out;
    if (!is_mysql_family(dialect)) {
        return out;
    }
    for (const auto& table : model.tables()) {
        const SnapshotTable* live = snapshot.find(table.name);
        if (live == nullptr || live->checks.empty()) {
            continue;
        }
        const auto desired  = desired_checks(table, dialect, snapshot.backslash_escapes);
        const auto declared = declared_terms(table, dialect, snapshot.backslash_escapes);
        for (const auto& check : live->checks) {
            const DesiredCheck* by =
                redefined_by_model(check, *live, desired, declared, dialect);
            if (by == nullptr ||
                std::any_of(out.begin(), out.end(), [&](const CheckToPrint& asked) {
                    return asked.table == &table && asked.expression == by->expression;
                })) {
                continue;
            }
            out.push_back(CheckToPrint{&table, live->name, by->expression});
        }
    }
    return out;
}

namespace {

/// Whether token `i` is a column reference: a bare or quoted identifier that
/// is not a function being called.
[[nodiscard]] bool column_token(const std::vector<detail::SqlToken>& tokens, std::size_t i) {
    const auto& token = tokens[i];
    if (token.kind == detail::SqlToken::Kind::identifier) {
        return true;
    }
    return token.kind == detail::SqlToken::Kind::word &&
           !(i + 1 < tokens.size() && detail::is_symbol(tokens[i + 1], "("));
}

/// `expression` with every reference to the column `from` made one to `to`,
/// compared as the engines compare column names. Read on tokens, so a string
/// literal holding the name is left as it is.
[[nodiscard]] std::string renamed_in(std::string_view expression, std::string_view from,
                                     std::string_view to, Dialect dialect, bool escapes) {
    const auto  tokens = detail::tokenize(expression, escapes);
    std::string out;
    std::size_t at = 0;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (!column_token(tokens, i) || !same_name(tokens[i].text, from)) {
            continue;
        }
        out.append(expression.substr(at, tokens[i].begin - at));
        out += quote_identifier(to, dialect);
        at = tokens[i].end;
    }
    out.append(expression.substr(at));
    return out;
}

/// Whether `expression` names the column `name`, as `renamed_in` reads it.
[[nodiscard]] bool names_column(std::string_view expression, std::string_view name,
                                bool escapes) {
    const auto tokens = detail::tokenize(expression, escapes);
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (column_token(tokens, i) && same_name(tokens[i].text, name)) {
            return true;
        }
    }
    return false;
}

void rename_in(std::vector<std::string>& names, std::string_view from, std::string_view to) {
    for (auto& name : names) {
        if (same_name(name, from)) {
            name = std::string(to);
        }
    }
}

/// The column renames the model declares (`Column::renamed_from`) that the
/// live tables still need, as operations, and the snapshot as it will be once
/// they have run -- which is what the rest of the diff is made against, so a
/// renamed column is compared with its model column like any other, and the
/// CHECKs, indexes and keys naming it are found under the new name. Nothing
/// later proposes them again, and a type change or a new CHECK on the column
/// is diffed and applied after the rename as it would be on any other.
///
/// Each operation renames one column. On the MySQL family the CHECKs naming
/// it are dropped first -- MySQL refuses to rename a column a CHECK uses
/// (3959) -- and put back after it naming the new one, under the model's name
/// for a column's CHECK where they had the old column's; and an index of the
/// column's shape the model names otherwise is renamed in the same ALTER.
/// SQLite's RENAME COLUMN rewrites its CHECKs, indexes, keys, triggers and
/// views itself; there such an index is dropped and created again, and the
/// library's own `on_update_now` trigger naming the column, which the reader
/// recognises by its text, is dropped beforehand and made again by the diff.
[[nodiscard]] SchemaSnapshot with_renamed_columns(const Model&                  desired,
                                                  const SchemaSnapshot&         actual,
                                                  Dialect                       dialect,
                                                  std::vector<SchemaOperation>& operations,
                                                  std::vector<std::string>&     notices) {
    SchemaSnapshot renamed = actual;
    const bool     mysql   = is_mysql_family(dialect);
    const bool     escapes = check_escapes(dialect);
    for (const auto& table : desired.tables()) {
        for (const auto& column : table.columns) {
            if (column.renamed_from.empty() || same_name(column.renamed_from, column.name)) {
                continue;
            }
            const auto live_it = std::find_if(
                renamed.tables.begin(), renamed.tables.end(),
                [&](const SnapshotTable& t) { return actual.same_table_name(t.name, table.name); });
            if (live_it == renamed.tables.end()) {
                continue;  // created by this run, under the new name
            }
            SnapshotTable&        live = *live_it;
            const SnapshotColumn* old  = live.find_column(column.renamed_from);
            if (old == nullptr) {
                continue;  // renamed already, or never there: diffed as any column is
            }
            if (live.find_column(column.name) != nullptr) {
                notices.push_back(detail::format(
                    "'{}.{}' is declared renamed from '{}', but the table has both columns: "
                    "nothing is renamed, since which one's rows to keep is not the differ's "
                    "to guess, and '{}' is a column the model does not declare. Move what it "
                    "holds and drop it, or drop '{}' and let the rename run",
                    live.name, column.name, column.renamed_from, old->name, column.name));
                continue;
            }
            const std::string from = old->name;
            const std::string to   = column.name;

            SchemaOperation op;
            op.kind        = OperationKind::rename_column;
            op.severity    = Severity::additive;
            op.table       = live.name;
            op.object      = to;
            op.description = detail::format(
                "rename column '{}' on '{}' to '{}', keeping its rows", from, live.name, to);

            // The CHECKs naming it.
            std::vector<std::pair<std::string, std::string>> checks_back;
            std::vector<std::string>                         dropped_checks;
            for (auto& check : live.checks) {
                if (!names_column(check.expression, from, escapes)) {
                    continue;
                }
                const auto expression = renamed_in(check.expression, from, to, dialect, escapes);
                if (mysql) {
                    if (check.column_level) {
                        throw schema_error(detail::format(
                            "schemata: '{}.{}' is declared renamed from '{}', which carries a "
                            "CHECK MariaDB holds as the column's own ('{}', as releases before "
                            "v0.1.0-rc.12 wrote one) and drops only by redefining the column. "
                            "Drop that CHECK, or let a run without the rename replace it, "
                            "before renaming the column",
                            live.name, to, from, check.name));
                    }
                    std::string name = check.name;
                    if (same_name(name, column_check_name(table.name, from))) {
                        name = column_check_name(table.name, to);
                    }
                    dropped_checks.push_back(check.name);
                    checks_back.emplace_back(name, expression);
                    check.name = name;
                }
                if (same_name(check.column, from)) {
                    check.column = to;
                }
                check.expression = expression;
            }

            // The library's on_update_now triggers naming it: dropped, and left
            // for the diff to make again under the new names.
            if (!mysql) {
                for (auto& stamped : live.columns) {
                    if (!stamped.on_update_now) {
                        continue;
                    }
                    const auto trigger_name = on_update_trigger_name(live.name, stamped.name);
                    const auto trigger      = std::find_if(
                        live.triggers.begin(), live.triggers.end(),
                        [&](const SnapshotTrigger& t) { return same_name(t.name, trigger_name); });
                    if (trigger == live.triggers.end() ||
                        !names_column(trigger->sql, from, false)) {
                        continue;
                    }
                    op.statements.push_back(drop_trigger_sql(trigger->name, dialect));
                    live.triggers.erase(trigger);
                    stamped.on_update_now = false;
                }
                // Anyone else's SQLite rewrites itself.
                for (auto& trigger : live.triggers) {
                    trigger.sql = renamed_in(trigger.sql, from, to, dialect, false);
                }
            }

            for (auto& c : live.columns) {
                if (same_name(c.name, from)) {
                    c.name = to;
                }
            }
            rename_in(live.generated_columns, from, to);

            // The indexes naming it, renamed where the model has one of the
            // same shape under another name and nothing holds that name.
            std::string              alter = rename_column_sql(live.name, from, to, dialect);
            std::vector<std::string> after;
            const auto               wanted_indexes = desired_indexes(table);
            for (auto& index : live.indexes) {
                const bool touched =
                    std::any_of(index.columns.begin(), index.columns.end(),
                                [&](const std::string& c) { return same_name(c, from); });
                if (!touched) {
                    continue;
                }
                rename_in(index.columns, from, to);
                if (index.primary || index.constraint_backed) {
                    continue;
                }
                const bool declared =
                    std::any_of(wanted_indexes.begin(), wanted_indexes.end(),
                                [&](const Index& i) { return same_name(i.name, index.name); });
                if (declared) {
                    continue;
                }
                for (const auto& wanted : wanted_indexes) {
                    if (!index_matches(wanted, index) || live.find_index(wanted.name) != nullptr) {
                        continue;
                    }
                    if (mysql) {
                        alter += detail::format(", RENAME INDEX {} TO {}",
                                                quote_identifier(index.name, dialect),
                                                quote_identifier(wanted.name, dialect));
                    } else {
                        op.statements.push_back(drop_index_sql(live.name, index.name, dialect));
                        after.push_back(create_index_sql(live.name, wanted, dialect));
                    }
                    index.name = wanted.name;
                    break;
                }
            }
            if (mysql) {
                // One ALTER on the MySQL family: the CHECKs come off, the
                // column and its indexes are renamed and the CHECKs go back in
                // a single statement, which both servers apply whole or not at
                // all. Apart, each would commit on its own, and a failure
                // between them would leave the table without its CHECKs.
                const auto clause = [&](const std::string& statement) {
                    const auto head =
                        detail::format("ALTER TABLE {} ", quote_identifier(live.name, dialect));
                    return statement.starts_with(head) ? statement.substr(head.size())
                                                       : statement;
                };
                //
                // Except when the column is in a foreign key, on either side:
                // MySQL 8.4 refuses that ALTER (1846), since ADD CHECK needs
                // ALGORITHM=COPY and renaming a key column cannot run as COPY.
                // Then the CHECKs come off with the rename (which can run
                // INPLACE) and go back in a statement of their own. The rule is
                // the same on MariaDB, for one rule on both servers. If the
                // second statement fails the table is without those CHECKs
                // until the next run, which finds them missing against the
                // model and adds them again.
                const auto in_key = [&](const std::vector<std::string>& cols) {
                    return std::any_of(cols.begin(), cols.end(),
                                       [&](const std::string& c) { return same_name(c, from); });
                };
                bool keyed = std::any_of(live.foreign_keys.begin(), live.foreign_keys.end(),
                                         [&](const SnapshotForeignKey& fk) {
                                             return in_key(fk.columns);
                                         }) ||
                             std::any_of(live.referenced_from.begin(), live.referenced_from.end(),
                                         [&](const auto& inbound) {
                                             return in_key(inbound.referenced_columns);
                                         });
                for (const auto& other : renamed.tables) {
                    for (const auto& fk : other.foreign_keys) {
                        if (fk.referenced_schema.empty() &&
                            actual.same_table_name(fk.referenced_table, live.name) &&
                            in_key(fk.referenced_columns)) {
                            keyed = true;
                        }
                    }
                }
                const bool  split = keyed && !checks_back.empty();
                std::string combined;
                for (const auto& name : dropped_checks) {
                    combined += clause(drop_check_sql(live.name, name, dialect)) + ", ";
                }
                combined += clause(alter);
                std::string back;
                for (const auto& [name, expression] : checks_back) {
                    back += (back.empty() ? "" : ", ") +
                            clause(add_check_sql(live.name, name, expression, dialect));
                }
                if (split) {
                    op.statements.push_back(detail::format(
                        "ALTER TABLE {} {}", quote_identifier(live.name, dialect), combined));
                    op.statements.push_back(detail::format(
                        "ALTER TABLE {} {}", quote_identifier(live.name, dialect), back));
                } else {
                    if (!back.empty()) {
                        combined += ", " + back;
                    }
                    op.statements.push_back(detail::format(
                        "ALTER TABLE {} {}", quote_identifier(live.name, dialect), combined));
                }
            } else {
                op.statements.push_back(std::move(alter));
                op.statements.insert(op.statements.end(), after.begin(), after.end());
            }

            // The keys holding it, here and on every table referencing it.
            for (auto& fk : live.foreign_keys) {
                rename_in(fk.columns, from, to);
            }
            for (auto& inbound : live.referenced_from) {
                rename_in(inbound.referenced_columns, from, to);
            }
            const std::string holder = live.name;
            for (auto& other : renamed.tables) {
                for (auto& fk : other.foreign_keys) {
                    if (fk.referenced_schema.empty() &&
                        actual.same_table_name(fk.referenced_table, holder)) {
                        rename_in(fk.referenced_columns, from, to);
                    }
                }
            }
            operations.push_back(std::move(op));
        }
    }
    return renamed;
}

/// The SQLite snapshot, with each integer column's signedness read the way
/// the model means it.
///
/// The reader has no model, so it guesses from one spelling: a CHECK beside
/// an INTEGER column saying `<column> >= 0` and nothing else is how the
/// library writes an unsigned member, and it takes every one for that. The
/// model settles the two ways the guess goes wrong, and only those:
///
/// - A signed member the model holds to that rule itself, on the column or
///   over the row, wrote the CHECK. The column is signed and the CHECK is a
///   CHECK; read otherwise, the column had the wrong signedness and its own
///   rule was missing, every run.
/// - An unsigned member whose table refuses negatives some other way --
///   `CHECK (x >= 0 AND x <= 10)`, or a rule over the row -- is unsigned all
///   the same; read otherwise, the table had lost the rule.
///
/// A member the model says nothing about keeps whatever the reader saw. So a
/// conjunction nobody declared is left alone, as any undeclared CHECK is, and
/// the one spelling still reads as the unsigned column it looks like.
[[nodiscard]] SchemaSnapshot with_model_signedness(SchemaSnapshot snapshot, const Model& desired) {
    for (const auto& wanted : desired.tables()) {
        const SnapshotTable* found = snapshot.find(wanted.name);
        if (found == nullptr) {
            continue;
        }
        auto& table = snapshot.tables[static_cast<std::size_t>(found - snapshot.tables.data())];

        std::set<std::string> terms;
        for (const auto& check : table.checks) {
            for (auto& term : detail::check_terms(check.expression)) {
                terms.insert(std::move(term));
            }
        }

        for (const auto& member : wanted.columns) {
            const SnapshotColumn* seen = table.find_column(member.name);
            if (seen == nullptr || !is_integer(member.type)) {
                continue;
            }
            auto& column =
                table.columns[static_cast<std::size_t>(seen - table.columns.data())];
            const auto rule = non_negative_rule(column.name);

            if (unsigned_by_model(member)) {
                if (column.type == ColumnType::int64 && terms.contains(rule)) {
                    column.type = ColumnType::uint64;
                }
            } else if (!is_unsigned(member.type) && column.type == ColumnType::uint64 &&
                       declares_non_negative(wanted, member)) {
                column.type = ColumnType::int64;
                table.checks.push_back(SnapshotCheck{
                    {}, column.name, quote_identifier(column.name, Dialect::sqlite) + " >= 0"});
            }
        }
    }
    return snapshot;
}

/// The SQLite snapshot, with a STRICT table's REAL read as the model's
/// DECIMAL.
///
/// A STRICT table cannot declare `DECIMAL(p,s)`, so REAL is what this library
/// writes for a decimal member there -- the storage class the value is bound
/// as. Read back, it is a REAL column, and a decimal member would drift
/// against the very table built for it. The digits are the model's: nothing
/// in the table records them, and nothing in SQLite enforced them.
[[nodiscard]] SchemaSnapshot with_strict_decimals(SchemaSnapshot snapshot,
                                                  const Model&   desired) {
    for (const auto& wanted : desired.tables()) {
        const SnapshotTable* found = snapshot.find(wanted.name);
        if (found == nullptr || !found->strict) {
            continue;
        }
        auto& table = snapshot.tables[static_cast<std::size_t>(found - snapshot.tables.data())];
        for (const auto& member : wanted.columns) {
            const SnapshotColumn* seen = table.find_column(member.name);
            if (seen == nullptr || member.type != ColumnType::decimal ||
                seen->type != ColumnType::real) {
                continue;
            }
            auto& column =
                table.columns[static_cast<std::size_t>(seen - table.columns.data())];
            column.type      = ColumnType::decimal;
            column.precision = member.precision;
            column.scale     = member.scale;
        }
    }
    return snapshot;
}

/// The model with each schema alias its keys name replaced by the server's
/// name for it, or nothing when no key names one.
///
/// Done once, here, so that everything after it -- the comparison, the DDL,
/// the descriptions -- deals in names the server knows, and nothing downstream
/// has to be handed the bindings. A binding naming the schema being read is a
/// key into this one, and is written as one, because that is how the reader
/// reports it.
///
/// \throws schema_error naming every alias with no binding. Read as this
///         schema instead, a key into `world.items` becomes one onto a local
///         `items` -- a different key, or none the server can make.
[[nodiscard]] std::optional<Model> bind_schemas(const Model&          desired,
                                                const SchemaSnapshot& actual,
                                                const SchemaBindings& bindings) {
    const bool any = std::any_of(desired.tables().begin(), desired.tables().end(),
                                 [](const Table& table) {
                                     return std::any_of(
                                         table.foreign_keys.begin(), table.foreign_keys.end(),
                                         [](const ForeignKey& fk) {
                                             return !fk.referenced_schema.empty();
                                         });
                                 });
    if (!any) {
        return std::nullopt;
    }

    std::string unbound;
    Model       bound;
    for (auto table : desired.tables()) {
        for (auto& fk : table.foreign_keys) {
            if (fk.referenced_schema.empty()) {
                continue;
            }
            const auto it = bindings.find(fk.referenced_schema);
            if (it == bindings.end() || it->second.name.empty()) {
                unbound += detail::format("  - '{}', named by foreign key '{}' on '{}'\n",
                                          fk.referenced_schema, fk.name, table.name);
                continue;
            }
            const bool here =
                !actual.schema.empty() && actual.same_table_name(it->second.name, actual.schema);
            fk.referenced_schema = here ? std::string{} : it->second.name;
        }
        bound.add_table(std::move(table));
    }
    if (!unbound.empty()) {
        throw schema_error(detail::format(
            "schemata: the model's foreign keys name schema aliases this run does not bind:\n"
            "{}Bind each to the schema's name on this server in "
            "DiffOptions::schema_bindings, e.g. {{\"world\", \"hb_dev_world\"}}",
            unbound));
    }
    // Everything the model says about collations goes across, the tables'
    // default among it: left behind, every table of a model with a key into
    // another schema was created under the character set's own default.
    for (const auto& entry : desired.collations().entries()) {
        bound.collation(entry.alias, entry.dialect, entry.name);
    }
    if (const auto& alias = desired.collations().table_default(); !alias.empty()) {
        bound.default_collation(alias);
    }
    for (const auto& name : desired.retired_tables()) {
        bound.retire_table(name);
    }
    return bound;
}

} // namespace

SchemaDiff diff_schema(const Model& declared, const SchemaSnapshot& snapshot, Dialect dialect,
                       const DiffOptions& options) {
    // Every schema alias replaced by the server's name for it, before anything
    // is compared or written.
    const auto   bound   = bind_schemas(declared, snapshot, options.schema_bindings);
    const Model& desired = bound ? *bound : declared;

    // The columns the model renamed, renamed first: everything below is
    // compared against the tables as they will be once they are.
    std::vector<SchemaOperation> renames;
    std::vector<std::string>     rename_notices;
    const SchemaSnapshot         after_renames =
        with_renamed_columns(desired, snapshot, dialect, renames, rename_notices);

    // A copy, and on SQLite only: the servers have a real UNSIGNED and DECIMAL,
    // and read them.
    const SchemaSnapshot  adjusted = is_mysql_family(dialect)
                                         ? SchemaSnapshot{}
                                         : with_strict_decimals(
                                               with_model_signedness(after_renames, desired),
                                               desired);
    const SchemaSnapshot& actual   = is_mysql_family(dialect) ? after_renames : adjusted;

    SchemaDiff diff;
    diff.notices = std::move(rename_notices);

    // Each operation's place in the final order, parallel to diff.operations.
    // Operations are gathered in discovery order and ranked as they arrive;
    // one stable sort at the end puts the whole diff in order.
    std::vector<int> ranks;
    const auto rank_new = [&](int rank) { ranks.resize(diff.operations.size(), rank); };

    // Before anything else. A trigger name held by another table blocks the
    // CREATE TABLE that carries the trigger as well as the trigger itself, so
    // nothing the model wants can be built until the name is free.
    const auto held = triggers_held_elsewhere(desired, actual, dialect);
    std::set<std::string> reclaimed;
    for (const auto& [name, holder] : held) {
        reclaimed.insert(name);

        SchemaOperation op;
        op.kind        = OperationKind::drop_trigger;
        op.severity    = Severity::destructive;
        op.table       = holder;
        op.object      = name;
        op.description = detail::format(
            "drop trigger '{}' on '{}', which is holding the name the model needs for a "
            "trigger on another table (trigger names are database-wide on SQLite)",
            name, holder);
        op.statements.push_back(drop_trigger_sql(name, dialect));
        diff.operations.push_back(std::move(op));
    }
    rank_new(reclaim_rank);

    for (auto& op : renames) {
        diff.operations.push_back(std::move(op));
    }
    rank_new(rename_column_rank);

    std::vector<std::string> cyclic;
    const auto               ordered = creation_order(desired, &cyclic);

    // New tables first, in dependency order, so a foreign key never names a
    // table that does not exist yet.
    //
    // Two things make a new table's keys wait on the MySQL family. A reference
    // cycle, because MySQL requires a key's target to exist already -- SQLite
    // does not, so a cycle needs no special handling there and the keys go in
    // with the CREATE. And a key onto a column this same run retypes, which the
    // CREATE would name as the column still is.
    std::vector<const Table*> deferred;
    for (const Table* table : ordered) {
        if (actual.find(table->name) != nullptr) {
            continue;
        }
        const bool defer_keys =
            is_mysql_family(dialect) &&
            (std::find(cyclic.begin(), cyclic.end(), table->name) != cyclic.end() ||
             references_a_column_being_retyped(*table, desired, actual, dialect));
        add_create_table(diff, *table, dialect, desired.collations(), !defer_keys);
        if (defer_keys) {
            deferred.push_back(table);
        }
    }
    rank_new(create_table_rank);

    // Those tables were created bare; attach their keys now.
    for (const Table* table : deferred) {
        const bool cycle =
            std::find(cyclic.begin(), cyclic.end(), table->name) != cyclic.end();
        for (const auto& fk : table->foreign_keys) {
            if (fk.referenced_table.empty()) {
                continue;
            }
            SchemaOperation op;
            op.kind     = OperationKind::add_foreign_key;
            op.severity = Severity::additive;  // the table is new, so it has no rows
            op.table    = table->name;
            op.object   = fk.name;
            op.statements.push_back(add_foreign_key_sql(table->name, fk, dialect));
            op.description = detail::format(
                "add foreign key '{}' on '{}' (deferred: {})", fk.name, table->name,
                cycle ? "dependency cycle"
                      : "it references a column this run changes");
            diff.operations.push_back(std::move(op));
        }
    }
    // With the other keys, once every table they could name exists.
    rank_new(diff_rank_for_existing(OperationKind::add_foreign_key));

    // Existing tables.
    std::vector<RetypedColumn> retyped;
    for (const auto& table : desired.tables()) {
        const SnapshotTable* live = actual.find(table.name);
        if (live == nullptr) {
            continue;
        }

        // Built aside, so a change SQLite cannot make in place can absorb the
        // rest of the table's work rather than running beside it.
        SchemaDiff                 table_diff;
        std::vector<RebuildReason> reasons;
        auto* rebuild = is_mysql_family(dialect) ? nullptr : &reasons;

        diff_columns(table_diff, table, *live, dialect, desired.collations(), rebuild,
                     actual.drops_columns_in_place, actual.backslash_escapes,
                     options.reorder_columns);
        diff_indexes(table_diff, table, *live, dialect);
        diff_checks(table_diff, table, *live, dialect, desired.collations(), rebuild,
                    actual.backslash_escapes);
        diff_triggers(table_diff, table, *live, dialect);
        diff_foreign_keys(table_diff, table, *live, actual, desired, dialect, rebuild);
        diff_table_default(table_diff, table, *live, dialect, desired.collations());

        // Only towards STRICT. A model that does not declare it says nothing
        // about it, and a STRICT table is left STRICT -- until a rebuild for
        // some other reason, which names it as a loss.
        if (rebuild != nullptr && table.strict && !live->strict) {
            reasons.push_back(RebuildReason{
                "make the table STRICT, which refuses any row already holding a value "
                "its column's type does not allow",
                Severity::destructive});
        }

        const auto key_change = primary_key_change(table, *live);
        if (key_change && rebuild != nullptr) {
            // SQLite cannot move a key in place. The rebuild creates the table
            // keyed the way the model says, and carries the rows across.
            reasons.push_back(RebuildReason{
                detail::format("change primary key from {} to {}", key_list(key_change->from),
                               key_list(key_change->to)),
                Severity::destructive});
        }

        // SQLite adds every new column last, and moves one only by rebuilding
        // the table: as part of a rebuild the table needs anyway, or one this
        // run asked for. Otherwise the order is a notice.
        bool move_only = false;
        if (rebuild != nullptr) {
            std::vector<const Column*> appended;
            for (const auto& column : table.columns) {
                if (live->find_column(column.name) == nullptr) {
                    appended.push_back(&column);
                }
            }
            const auto order = order_moves(table, *live, appended);
            if (!order.empty()) {
                const auto said = describe_moves(order);
                move_only       = reasons.empty() && options.reorder_columns;
                if (!reasons.empty() || options.reorder_columns) {
                    reasons.push_back(RebuildReason{
                        detail::format("move columns into the model's order: {}", said),
                        Severity::widening});  // every row keeps every value
                } else {
                    table_diff.notices.push_back(detail::format(
                        "columns of '{}' out of the model's order: {} -- left as they are: "
                        "SQLite rebuilds the table to move a column; set "
                        "DiffOptions::reorder_columns for the run that should",
                        table.name, said));
                }
            }
        }
        diff.notices.insert(diff.notices.end(), table_diff.notices.begin(),
                            table_diff.notices.end());

        // Stable, so operations within a phase keep the order they were
        // discovered in -- which is the model's own column order, and the
        // order a drift report reads best in. The final order is decided
        // across the whole diff below; this is what a rebuild's description
        // lists the absorbed work in.
        std::stable_sort(table_diff.operations.begin(), table_diff.operations.end(),
                         [](const SchemaOperation& a, const SchemaOperation& b) {
                             return operation_phase(a.kind) < operation_phase(b.kind);
                         });

        if (reasons.empty()) {
            if (is_mysql_family(dialect)) {
                // Noted before the key moves, which can fold a column's MODIFY
                // into its own statement.
                note_retyped_columns(table_diff, table, *live, desired.collations(), dialect,
                                     retyped);
                if (key_change) {
                    alter_primary_key(table_diff, table, *live, *key_change, dialect);
                }
            }
            drop_covered_backing_indexes(table_diff, table, *live, actual, dialect);
            rest_foreign_keys_on_replacements(table_diff, table, *live, actual, dialect);

            // A move redefines each column as the model has it, so it goes
            // after the rest of the table's column work -- after a key moved
            // to a column, say, which may give it AUTO_INCREMENT.
            std::stable_partition(table_diff.operations.begin(), table_diff.operations.end(),
                                  [](const SchemaOperation& op) {
                                      return op.kind != OperationKind::reorder_columns;
                                  });
            for (auto& op : table_diff.operations) {
                ranks.push_back(diff_rank_for_existing(op.kind));
                diff.operations.push_back(std::move(op));
            }
            continue;
        }

        // The rebuild creates the table exactly as the model describes it,
        // indexes included, so everything else proposed for it is redundant.
        diff.operations.push_back(
            rebuild_operation(table, *live, dialect, desired.collations(), reasons,
                              table_diff, reclaimed, move_only));
        ranks.push_back(diff_rank_for_existing(OperationKind::rebuild_table));
    }

    // Once every table's own work is known, so a key recreated or dropped by
    // its own table's diff is not lifted a second time.
    lift_foreign_keys_around_retyped_columns(diff, ranks, desired, actual, dialect, retyped);

    // Tables the database has and the model does not: those it retires, and
    // on a `drop_extra_tables` run every other. With the extra tables, so a
    // key a kept table holds onto one comes off first (rank 11), and so does
    // a cycle's among them.
    if (options.drop_extra_tables || !desired.retired_tables().empty()) {
        refuse_keys_into_retired(desired, actual, options.drop_extra_tables);
        const auto extras = drop_order(actual, desired, options.drop_extra_tables);

        if (is_mysql_family(dialect)) {
            for (const auto& [holder, fk] : extras.cycle_keys) {
                SchemaOperation op;
                op.kind     = OperationKind::drop_foreign_key;
                op.severity = Severity::destructive;
                op.table    = holder->name;
                op.object   = fk->name;
                op.statements.push_back(drop_foreign_key_sql(holder->name, fk->name, dialect));
                op.description = detail::format(
                    "drop foreign key '{}' on '{}' ({}), which ties it into a reference cycle "
                    "with another table being dropped",
                    fk->name, holder->name,
                    model_retires(desired, actual, holder->name) ? "retired by the model"
                                                                 : "not in the model");
                diff.operations.push_back(std::move(op));
            }
            rank_new(extra_key_rank);
        }

        // On SQLite a kept table's key onto a retired one comes off by
        // rebuilding the kept table, which ranks after the drops. The rebuild
        // runs with enforcement off, so either order would go through; the
        // retired table goes after it all the same, as it does after the key
        // is dropped on the servers.
        const auto held_by_kept = [&](const SnapshotTable& gone) {
            if (is_mysql_family(dialect) || !model_retires(desired, actual, gone.name)) {
                return false;
            }
            return std::any_of(
                desired.tables().begin(), desired.tables().end(), [&](const Table& table) {
                    const SnapshotTable* kept = actual.find(table.name);
                    return kept != nullptr && kept != &gone &&
                           std::any_of(kept->foreign_keys.begin(), kept->foreign_keys.end(),
                                       [&](const SnapshotForeignKey& fk) {
                                           return fk.referenced_schema.empty() &&
                                                  actual.same_table_name(fk.referenced_table,
                                                                         gone.name);
                                       });
                });
        };
        rank_new(extra_key_rank);
        for (const SnapshotTable* live : extras.tables) {
            SchemaOperation op;
            op.kind     = OperationKind::drop_table;
            op.severity = Severity::destructive;
            op.table    = live->name;
            op.statements.push_back(drop_table_sql(live->name, dialect));
            op.description = detail::format("drop table '{}' ({})", live->name,
                                            model_retires(desired, actual, live->name)
                                             ? "retired by the model"
                                             : "not in the model");

            if (!is_mysql_family(dialect) && extras.cyclic.contains(live)) {
                op.suspends_foreign_keys = true;
                op.description += ", with foreign key enforcement off: it is in a reference "
                                  "cycle with another table being dropped, and SQLite cannot "
                                  "drop the constraint on its own";
            }
            diff.operations.push_back(std::move(op));
            ranks.push_back(held_by_kept(*live)
                                ? diff_rank_for_existing(OperationKind::rebuild_table)
                                : extra_table_rank);
        }
    }

    std::vector<std::size_t> order(diff.operations.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return ranks[a] < ranks[b]; });

    SchemaDiff sorted;
    sorted.notices = std::move(diff.notices);
    sorted.operations.reserve(diff.operations.size());
    for (const std::size_t i : order) {
        sorted.operations.push_back(std::move(diff.operations[i]));
    }
    return sorted;
}

} // namespace schemata
