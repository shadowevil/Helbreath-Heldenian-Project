#include <schemata/schema/snapshot.h>
#include <schemata/sql/ddl.h>

#include <algorithm>
#include <utility>
#include <cctype>
#include <format>
#include <map>
#include <string>
#include <vector>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>

#include "core/format.h"
#include "sql/check_expr.h"
#include "sql/tokens.h"
#include "target_schema.h"

namespace schemata {
namespace {

// The tokeniser and its predicates are shared with the differ, which has to
// read a CHECK expression back the same way this does.
using detail::closing;
using detail::is_keyword;
using detail::is_space;
using detail::is_symbol;
using detail::SqlToken;
using detail::tokenize;
using detail::upper;

[[nodiscard]] bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

/// Tables the reader leaves out: the library's own on every engine, and
/// SQLite's own on SQLite.
///
/// `sqlite_` is SQLite's namespace and nobody else's. Filtered on the servers
/// too, it hid a real table of that name there: a model declaring one built it
/// and then proposed building it again on every run, refused with 1050.
[[nodiscard]] bool is_internal(std::string_view table, Dialect dialect) {
    return table.starts_with(internal_table_prefix) ||
           (!is_mysql_family(dialect) && table.starts_with("sqlite_"));
}

/// Report what the engine said, faithfully.
///
/// The servers disagree about what to call an unspecified rule -- MySQL says
/// NO ACTION where MariaDB says RESTRICT for identical DDL -- but that is
/// reconciled when comparing, in `comparable_action`, so that the model is
/// folded the same way the snapshot is. Folding here instead would normalise
/// one side only.
[[nodiscard]] ReferentialAction parse_action(std::string_view text) {
    const auto t = upper(text);
    if (t == "CASCADE") return ReferentialAction::cascade;
    if (t == "SET NULL") return ReferentialAction::set_null;
    if (t == "SET DEFAULT") return ReferentialAction::set_default;
    if (t == "RESTRICT") return ReferentialAction::restrict_;
    return ReferentialAction::no_action;
}

/// Pull an integer length out of a declared type such as `VARCHAR(255)`.
[[nodiscard]] std::optional<int> parse_length(std::string_view declared) {
    const auto open = declared.find('(');
    if (open == std::string_view::npos) {
        return std::nullopt;
    }
    const auto close = declared.find(')', open);
    if (close == std::string_view::npos) {
        return std::nullopt;
    }
    // SQLite accepts any declared type string at all, so the digits here are
    // not bounded by anything the engine enforces: `VARCHAR(99999999999)` is
    // a legal table definition. Accumulating that into an int is undefined
    // behaviour, so anything past what a column could plausibly declare is
    // treated as no length rather than overflowed.
    constexpr int ceiling = 1 << 30;

    int value = 0;
    for (std::size_t i = open + 1; i < close; ++i) {
        if (declared[i] < '0' || declared[i] > '9') {
            return std::nullopt;  // a scale, as in DECIMAL(10,2)
        }
        value = value * 10 + (declared[i] - '0');
        if (value > ceiling) {
            return std::nullopt;
        }
    }
    return value > 0 ? std::optional<int>{value} : std::nullopt;
}

// ---------------------------------------------------------------------------
// SQLite
// ---------------------------------------------------------------------------

/// The two numbers out of `DECIMAL(p,s)`.
///
/// Absent when the type declares neither, which is a bare `DECIMAL` and means
/// the engine's own defaults rather than nothing at all.
[[nodiscard]] std::pair<std::optional<int>, std::optional<int>> parse_precision_scale(
    std::string_view declared) {
    const auto open = declared.find('(');
    if (open == std::string_view::npos) {
        return {std::nullopt, std::nullopt};
    }
    const auto close = declared.find(')', open);
    if (close == std::string_view::npos) {
        return {std::nullopt, std::nullopt};
    }

    const auto inside = declared.substr(open + 1, close - open - 1);
    const auto comma  = inside.find(',');

    const auto number = [](std::string_view text) -> std::optional<int> {
        int value = 0;
        bool any  = false;
        for (const char c : text) {
            if (c == ' ') {
                continue;
            }
            if (c < '0' || c > '9') {
                return std::nullopt;
            }
            value = value * 10 + (c - '0');
            any   = true;
        }
        return any ? std::optional<int>{value} : std::nullopt;
    };

    if (comma == std::string_view::npos) {
        // DECIMAL(p) means a scale of zero, which is a real answer rather
        // than a missing one.
        return {number(inside), std::optional<int>{0}};
    }
    return {number(inside.substr(0, comma)), number(inside.substr(comma + 1))};
}

/// The quoted values inside a `(...)` list, in order.
///
/// Shared by both engines because both spell it the same way once the
/// surrounding syntax is stripped: `enum('ok','denied')` on the MySQL family
/// and `IN ('ok','denied')` in a SQLite CHECK. A doubled quote inside a
/// literal is one quote, which is how both engines write one -- Schemata
/// itself refuses to declare such a value, but it may well be reading a
/// schema it did not write.
///
/// Where they differ is the backslash. MySQL and MariaDB treat it as an
/// escape in a string literal and render a stored one doubled, so
/// `information_schema` reports a value holding one backslash as two; SQLite
/// gives it no meaning at all, and doubling it there would be reading a
/// backslash that is not in the value. Hence `backslash_escapes`, which is
/// true for exactly the engines that have them.
[[nodiscard]] std::vector<std::string> parse_quoted_list(std::string_view text,
                                                         bool backslash_escapes) {
    std::vector<std::string> values;

    std::size_t at = 0;
    while (at < text.size()) {
        if (text[at] != '\'') {
            ++at;
            continue;
        }

        ++at;  // past the opening quote
        std::string value;
        while (at < text.size()) {
            if (text[at] == '\'') {
                if (at + 1 < text.size() && text[at + 1] == '\'') {
                    value += '\'';
                    at += 2;
                    continue;
                }
                ++at;  // closing quote
                break;
            }
            if (backslash_escapes && text[at] == '\\' && at + 1 < text.size()) {
                // Exactly what MySQL and MariaDB emit in COLUMN_TYPE, measured
                // rather than assumed, and identical on both -- the same
                // escapes MySQL puts around a CHECK_CLAUSE, so the two share
                // `server_escape`, which says which they are and why the list
                // is that short. Adding `\\b` here would turn a member
                // genuinely holding a backslash and a 'b' into one holding a
                // backspace.
                //
                // A real backslash is never ambiguous with these, because a
                // real one always arrives doubled.
                if (const auto meant = detail::server_escape(text[at + 1])) {
                    value += *meant;
                    at += 2;
                    continue;
                }
            }
            value += text[at];
            ++at;
        }
        values.push_back(std::move(value));
    }

    return values;
}

/// A copy of `text` with the *contents* of every quoted run and comment
/// blanked, and their delimiters left in place.
///
/// Positions are preserved, so a token found in the mask indexes straight back
/// into the original. Delimiters survive because the scanners need to see that
/// a quoted identifier begins here and ends there; only what is inside is
/// hidden, which is what stops a keyword in a string default or a comma in a
/// column name being read as syntax.
///
/// Comments matter as much as quotes here, and are easier to overlook: SQLite
/// stores the `CREATE TABLE` text exactly as it was given, comments included.
/// Left in, an apostrophe inside one opens a string that runs to the next
/// quote anywhere in the table, a comma inside one splits a clause that is not
/// there, and the word COLLATE inside one is read as syntax. All three
/// mis-attribute one column's clause to another -- which is phantom drift with
/// a table rebuild behind it. A comment is blanked whole, delimiters included,
/// because unlike a quoted run it is not part of the statement at all.
[[nodiscard]] std::string blank_quoted(std::string_view text) {
    std::string out(text.size(), ' ');

    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];

        // -- a quoted run: string literal or delimited identifier -----------
        if (c == '\'' || c == '"' || c == '`' || c == '[') {
            const char end = c == '[' ? ']' : c;
            out[i] = c;  // the delimiter stays; its contents do not
            ++i;
            while (i < text.size()) {
                if (text[i] == end) {
                    // A doubled delimiter is one character of content, not the
                    // end of the run. `[` has no doubled form.
                    if (end != ']' && i + 1 < text.size() && text[i + 1] == end) {
                        i += 2;
                        continue;
                    }
                    out[i] = end;
                    ++i;
                    break;
                }
                ++i;
            }
            continue;
        }

        // -- a line comment, to the end of the line -------------------------
        if (c == '-' && i + 1 < text.size() && text[i + 1] == '-') {
            while (i < text.size() && text[i] != '\n') {
                ++i;
            }
            continue;
        }

        // -- a block comment. SQLite accepts an unterminated one at the end
        //    of a statement, so running out of input simply ends it.
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            i += 2;
            while (i + 1 < text.size() && !(text[i] == '*' && text[i + 1] == '/')) {
                ++i;
            }
            i = i + 1 < text.size() ? i + 2 : text.size();
            continue;
        }

        out[i] = c;
        ++i;
    }

    return out;
}

/// One column's definition, cut out of the table's own DDL.
///
/// Everything between two depth-zero commas of the CREATE TABLE body, which
/// is the only place SQLite keeps the clauses `pragma_table_info` does not
/// report. Nesting, quoting and comments are all tracked, because a CHECK
/// carries its own parentheses and commas, a default can be a literal
/// containing either, and a comment can contain anything at all.
///
/// \returns the clause, or an empty view when the column is not found.
[[nodiscard]] std::string_view sqlite_column_clause(std::string_view ddl,
                                                    std::string_view column) {
    const std::string mask = blank_quoted(ddl);

    const auto open = mask.find('(');
    if (open == std::string::npos) {
        return {};
    }

    const auto wanted = upper(column);

    std::size_t depth = 0;
    std::size_t begin = open + 1;

    for (std::size_t i = open; i < mask.size(); ++i) {
        const char c = mask[i];

        if (c == '(') {
            ++depth;
            continue;
        }

        const bool closing = (c == ')' && depth == 1);
        if (c == ')' && depth > 0) {
            --depth;
        }

        if (!closing && !(c == ',' && depth == 1)) {
            continue;
        }

        const auto clause = ddl.substr(begin, i - begin);
        const auto shape  = std::string_view{mask}.substr(begin, i - begin);
        begin             = i + 1;

        // The first token of the clause. Found on the mask, where a comment is
        // whitespace and a quoted name is a pair of delimiters around blanks,
        // then read back out of the original at the same offsets.
        std::size_t at = 0;
        while (at < shape.size() && is_space(shape[at])) {
            ++at;
        }
        if (at == shape.size()) {
            if (closing) {
                break;
            }
            continue;
        }

        const bool  quoted = shape[at] == '"' || shape[at] == '`' || shape[at] == '[';
        std::string name;

        if (quoted) {
            const char end = shape[at] == '[' ? ']' : shape[at];
            ++at;
            while (at < clause.size()) {
                if (clause[at] == end) {
                    // `"we""ird"` is one column named `we"ird`. Stopping at the
                    // first delimiter would yield `we`, which matches nothing
                    // pragma_table_info reports, and the clause would be lost.
                    if (end != ']' && at + 1 < clause.size() && clause[at + 1] == end) {
                        name += end;
                        at += 2;
                        continue;
                    }
                    break;
                }
                name += clause[at];
                ++at;
            }
        } else {
            std::size_t stop = at;
            while (stop < shape.size() && !is_space(shape[stop]) && shape[stop] != '(') {
                ++stop;
            }
            name.assign(clause.substr(at, stop - at));
        }

        const auto folded = upper(name);

        // A table constraint is not a column, and skipping it by name keeps a
        // column that happens to be called `primary` from matching one.
        const bool constraint =
            !quoted && (folded == "PRIMARY" || folded == "UNIQUE" || folded == "CHECK" ||
                        folded == "FOREIGN" || folded == "CONSTRAINT");

        if (!constraint && folded == wanted) {
            return clause;
        }
        if (closing) {
            break;
        }
    }

    return {};
}

/// The collation one column was declared with, or empty for none.
///
/// SQLite has no pragma for this at all -- `table_info` does not report it
/// and there is no `table_xinfo` column for it either -- so the stored DDL is
/// the only source, exactly as it is for a CHECK constraint.
///
/// Only a COLLATE at the clause's own nesting level is a column collation.
/// The keyword is also an operator, so `CHECK (a COLLATE NOCASE <> '')` and
/// `GENERATED ALWAYS AS (a COLLATE NOCASE)` both contain one that says nothing
/// about how the column itself compares -- and reading one would invent a
/// collation the column never had, which a rebuild would then write into the
/// table for real.
[[nodiscard]] std::string sqlite_collation(std::string_view clause) {
    const std::string mask = blank_quoted(clause);
    const std::string text = upper(mask);

    static constexpr std::string_view keyword = "COLLATE";

    const auto is_word = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_';
    };

    std::size_t depth = 0;

    for (std::size_t i = 0; i + keyword.size() <= text.size(); ++i) {
        if (text[i] == '(') {
            ++depth;
            continue;
        }
        if (text[i] == ')') {
            if (depth > 0) {
                --depth;
            }
            continue;
        }
        if (depth != 0 || text.compare(i, keyword.size(), keyword) != 0) {
            continue;
        }

        // A whole token rather than part of a longer word. Before: anything
        // that is not a word character will do, so `VARCHAR(40)COLLATE NOCASE`
        // -- legal, if nobody writes it -- is not missed. Missing one would be
        // the very defect this exists to fix, since a rebuild would then drop a
        // collation nobody knew was there.
        if (i > 0 && is_word(text[i - 1])) {
            continue;
        }

        std::size_t from = i + keyword.size();
        if (from >= clause.size() || !is_space(clause[from])) {
            continue;  // COLLATED, COLLATE_MODE: a longer word, not this one
        }
        while (from < clause.size() && is_space(clause[from])) {
            ++from;
        }
        if (from >= clause.size()) {
            continue;
        }

        // The name itself, read off the *original* clause: the mask has
        // blanked the inside of a quoted one. Every GUI that quotes
        // identifiers by habit writes `COLLATE "NOCASE"`, and dropping it
        // would lose the collation on the next rebuild.
        const char first = clause[from];
        if (first == '"' || first == '`' || first == '[') {
            const char  end = first == '[' ? ']' : first;
            std::string name;
            std::size_t at = from + 1;
            while (at < clause.size()) {
                if (clause[at] == end) {
                    if (end != ']' && at + 1 < clause.size() && clause[at + 1] == end) {
                        name += end;
                        at += 2;
                        continue;
                    }
                    break;
                }
                name += clause[at];
                ++at;
            }
            if (!name.empty()) {
                return name;
            }
            continue;
        }

        std::size_t stop = from;
        while (stop < clause.size() && is_word(clause[stop])) {
            ++stop;
        }
        if (stop > from) {
            return std::string{clause.substr(from, stop - from)};
        }
    }

    return {};
}

/// Apply SQLite's five type-affinity rules, in order.
///
/// SQLite derives a column's affinity from whatever string appeared in the
/// DDL, so `VARCHAR(255)`, `NVARCHAR` and `TEXT` all end up identical. These
/// are the rules from the SQLite documentation, and reproducing them exactly
/// is what stops the differ reporting drift on a correct database.
[[nodiscard]] ColumnType sqlite_affinity(std::string_view declared) {
    const auto t = upper(declared);
    if (contains(t, "INT")) {
        return ColumnType::int64;
    }
    if (contains(t, "CHAR") || contains(t, "CLOB") || contains(t, "TEXT")) {
        return ColumnType::text;
    }
    if (t.empty() || contains(t, "BLOB")) {
        return ColumnType::blob;
    }
    if (contains(t, "REAL") || contains(t, "FLOA") || contains(t, "DOUB")) {
        return ColumnType::real;
    }
    // NUMERIC affinity, which is what DECIMAL and NUMERIC both land on and
    // what SQLite gives anything it does not otherwise recognise. Reported as
    // `decimal` rather than `real` because that is the only thing a column
    // reaching here can have been declared as: `real` has its own rule above,
    // and every other type Schemata emits matches an earlier one. Calling it
    // `real` would make a DECIMAL column read back as a DOUBLE and drift
    // against the model that asked for it.
    return ColumnType::decimal;
}

[[nodiscard]] std::vector<std::string> sqlite_table_names(driver::Connection& c) {
    std::vector<std::string> names;
    auto stmt = c.prepare("SELECT name FROM sqlite_master WHERE type = 'table' "
                          "ORDER BY name");
    while (stmt->step()) {
        auto name = stmt->get_string(0);
        if (!is_internal(name, Dialect::sqlite)) {
            names.push_back(std::move(name));
        }
    }
    return names;
}

[[nodiscard]] std::vector<std::string> sqlite_virtual_table_names(driver::Connection& c) {
    std::vector<std::string> names;
    // The only place SQLite records that a table is virtual. sqlite_master
    // holds the statement that created it, and PRAGMA table_info describes an
    // FTS5 table exactly as it describes an ordinary one.
    auto stmt = c.prepare("SELECT name FROM sqlite_master WHERE type = 'table' "
                          "AND sql LIKE 'CREATE VIRTUAL TABLE%'");
    while (stmt->step()) {
        names.push_back(stmt->get_string(0));
    }
    return names;
}

/// The virtual table whose module owns this one, or empty.
///
/// A shadow table is an ordinary table to everything SQLite exposes -- real
/// columns, a real rowid -- and nothing in its definition says whose it is.
/// The name is what there is: FTS3, FTS4, FTS5 and R*Tree each name theirs
/// `<the virtual table>_<a suffix of the module's>`, so a table matching that
/// against a virtual table that really exists is one of them, or is named to
/// be indistinguishable from one.
[[nodiscard]] std::string sqlite_shadow_owner(const std::string&              table,
                                              const std::vector<std::string>& virtuals) {
    static constexpr std::string_view suffixes[] = {
        "_DATA",   "_IDX",    "_CONTENT", "_DOCSIZE", "_CONFIG",  // FTS5
        "_SEGMENTS", "_SEGDIR", "_STAT",                          // FTS3 and FTS4
        "_NODE",   "_PARENT", "_ROWID",                           // R*Tree
    };

    const auto folded = upper(table);
    for (const auto& owner : virtuals) {
        const auto folded_owner = upper(owner);
        if (folded.size() <= folded_owner.size() ||
            !folded.starts_with(folded_owner)) {
            continue;
        }
        const auto suffix = folded.substr(folded_owner.size());
        if (std::find(std::begin(suffixes), std::end(suffixes), suffix) !=
            std::end(suffixes)) {
            return owner;
        }
    }
    return {};
}

/// The CREATE TABLE text exactly as SQLite stored it.
[[nodiscard]] std::string sqlite_table_ddl(driver::Connection& c, const std::string& table) {
    auto stmt = c.prepare("SELECT sql FROM sqlite_master WHERE type = 'table' AND name = ?");
    stmt->bind(0, std::string_view{table});
    if (stmt->step() && !stmt->is_null(0)) {
        return stmt->get_string(0);
    }
    return {};
}

// ---------------------------------------------------------------------------
// SQLite: the stored CREATE TABLE, read as tokens
// ---------------------------------------------------------------------------

[[nodiscard]] bool same_identifier(std::string_view a, std::string_view b);

/// Whether a token names this identifier, however it was quoted.
[[nodiscard]] bool names(const SqlToken& token, std::string_view identifier) {
    return (token.kind == SqlToken::Kind::word || token.kind == SqlToken::Kind::identifier) &&
           same_identifier(token.text, identifier);
}

/// A CHECK constraint, as the table declares it.
struct SqliteCheck {
    /// `CHECK (...)` exactly as written, so that it can be named.
    std::string text;

    /// What is inside the parentheses, which is what a model declares and
    /// therefore what two of these are compared by.
    std::string expression;

    /// From `CONSTRAINT <name> CHECK (...)`, and empty otherwise -- which is
    /// what a hand-written migration almost always leaves it.
    std::string name;

    /// The column it is declared on, or empty for a table constraint.
    std::string column;

    /// The two shapes Schemata writes itself, recognised on the tokens:
    /// `one_of` as `CHECK (<column> IN ('a', 'b'))` and an unsigned integer
    /// as `CHECK (<column> >= 0)`, each on the column it constrains. However
    /// the name is quoted and however the list is spaced, those say exactly
    /// what the model's clause says. Anything else is somebody else's CHECK.
    std::optional<std::vector<std::string>> one_of;
    bool                                    not_negative = false;
};

/// What one column definition says that `pragma_table_info` does not.
struct SqliteColumnDdl {
    std::string name;

    /// PRIMARY KEY DESC on the column itself: SQLite's one spelling of an
    /// INTEGER PRIMARY KEY that is not the rowid alias.
    bool primary_key_descending = false;

    bool autoincrement = false;
};

/// What a stored CREATE TABLE says beyond each column's name and type.
struct SqliteTableDdl {
    std::vector<SqliteColumnDdl> columns;
    std::vector<SqliteCheck>     checks;

    /// The columns of each foreign key declared DEFERRABLE INITIALLY DEFERRED,
    /// the one spelling that actually defers it.
    std::vector<std::vector<std::string>> deferred_keys;

    /// Every ON CONFLICT clause but the default ABORT, with what it is on.
    std::vector<std::string> conflict_clauses;

    /// AUTOINCREMENT inside a table constraint: `PRIMARY KEY (id AUTOINCREMENT)`.
    bool key_autoincrement = false;

    bool without_rowid = false;
    bool strict        = false;

    [[nodiscard]] const SqliteColumnDdl* find_column(std::string_view wanted) const {
        for (const auto& column : columns) {
            if (same_identifier(column.name, wanted)) {
                return &column;
            }
        }
        return nullptr;
    }
};

/// One CHECK, from its keyword to its closing parenthesis.
[[nodiscard]] SqliteCheck read_check(std::string_view ddl, const std::vector<SqlToken>& tokens,
                                     std::size_t keyword, std::size_t shut,
                                     std::string_view column) {
    SqliteCheck check;
    check.column = std::string(column);

    const std::size_t stop = shut < tokens.size() ? tokens[shut].end : ddl.size();
    check.text = std::string(ddl.substr(tokens[keyword].begin, stop - tokens[keyword].begin));

    // The expression alone, between the parentheses. Taken from the statement
    // rather than rebuilt from the tokens, so that what is compared is what
    // SQLite actually stored.
    if (shut < tokens.size() && keyword + 2 <= shut) {
        const std::size_t from = tokens[keyword + 2].begin;
        const std::size_t to   = tokens[shut].begin;
        if (keyword + 2 < shut && to > from) {
            check.expression = std::string(ddl.substr(from, to - from));
            while (!check.expression.empty() && is_space(check.expression.back())) {
                check.expression.pop_back();
            }
        }
    }

    // Only on the column: the library never writes its own at table level.
    if (column.empty() || shut >= tokens.size()) {
        return check;
    }

    const std::size_t first = keyword + 2;  // past CHECK and its parenthesis
    const std::size_t count = shut - first;

    if (count == 3 && names(tokens[first], column) && is_symbol(tokens[first + 1], ">=") &&
        tokens[first + 2].kind == SqlToken::Kind::number && tokens[first + 2].text == "0") {
        check.not_negative = true;
    }

    // `<column> IN ( 'a' , 'b' )`, the list closing just before the CHECK does.
    if (count >= 5 && names(tokens[first], column) && is_keyword(tokens[first + 1], "IN") &&
        is_symbol(tokens[first + 2], "(") && closing(tokens, first + 2) == shut - 1) {
        const std::size_t from = first + 3;
        const std::size_t to   = shut - 1;

        std::vector<std::string> values;
        bool                     literal = (to - from) % 2 == 1;
        for (std::size_t k = from; literal && k < to; ++k) {
            if ((k - from) % 2 == 0) {
                literal = tokens[k].kind == SqlToken::Kind::string;
                if (literal) {
                    values.push_back(tokens[k].text);
                }
            } else {
                literal = is_symbol(tokens[k], ",");
            }
        }
        if (literal) {
            check.one_of = std::move(values);
        }
    }
    return check;
}

/// One column definition or table constraint: the tokens between two
/// top-level commas of the column list.
void read_definition(std::string_view ddl, const std::vector<SqlToken>& tokens,
                     std::size_t begin, std::size_t end, SqliteTableDdl& table) {
    const SqlToken& first = tokens[begin];

    // A table constraint is not a column, and these words cannot name one
    // unquoted, so a quoted `"primary"` is still a column.
    const bool constraint =
        is_keyword(first, "CONSTRAINT") || is_keyword(first, "PRIMARY") ||
        is_keyword(first, "UNIQUE") || is_keyword(first, "CHECK") || is_keyword(first, "FOREIGN");

    std::optional<std::size_t> column;
    std::size_t                at = begin;
    if (!constraint) {
        table.columns.push_back(SqliteColumnDdl{first.text});
        column = table.columns.size() - 1;
        ++at;
    }
    const auto column_name = [&]() -> std::string {
        return column ? table.columns[*column].name : std::string{};
    };

    std::vector<std::string> key_columns;  // FOREIGN KEY (...) of a table constraint
    std::string constraint_name;  // the CONSTRAINT <name> the next clause carries

    while (at < end) {
        const SqlToken& token = tokens[at];

        // `CONSTRAINT <name>` names whatever constraint comes next, on a
        // column definition as well as on a table constraint.
        if (is_keyword(token, "CONSTRAINT") && at + 1 < end) {
            constraint_name = tokens[at + 1].text;
            at += 2;
            continue;
        }

        if (is_keyword(token, "CHECK") && at + 1 < end && is_symbol(tokens[at + 1], "(")) {
            const std::size_t shut = closing(tokens, at + 1);
            auto check = read_check(ddl, tokens, at, shut, column_name());
            check.name = std::exchange(constraint_name, std::string{});
            table.checks.push_back(std::move(check));
            at = shut + 1;
            continue;
        }

        if (!column && is_keyword(token, "FOREIGN") && at + 2 < end &&
            is_keyword(tokens[at + 1], "KEY") && is_symbol(tokens[at + 2], "(")) {
            const std::size_t shut = closing(tokens, at + 2);
            for (std::size_t k = at + 3; k < shut && k < end; ++k) {
                if (tokens[k].kind == SqlToken::Kind::word ||
                    tokens[k].kind == SqlToken::Kind::identifier) {
                    key_columns.push_back(tokens[k].text);
                }
            }
            at = shut + 1;
            continue;
        }

        if (is_keyword(token, "PRIMARY") && at + 1 < end && is_keyword(tokens[at + 1], "KEY")) {
            at += 2;
            if (column) {
                table.columns[*column].primary_key_descending =
                    at < end && is_keyword(tokens[at], "DESC");
            } else if (at < end && is_symbol(tokens[at], "(")) {
                const std::size_t shut = closing(tokens, at);
                for (std::size_t k = at + 1; k < shut && k < end; ++k) {
                    table.key_autoincrement =
                        table.key_autoincrement || is_keyword(tokens[k], "AUTOINCREMENT");
                }
                at = shut + 1;
            }
            continue;
        }

        if (is_keyword(token, "AUTOINCREMENT")) {
            if (column) {
                table.columns[*column].autoincrement = true;
            }
            ++at;
            continue;
        }

        if (is_keyword(token, "ON") && at + 2 < end && is_keyword(tokens[at + 1], "CONFLICT")) {
            const auto action = upper(tokens[at + 2].text);
            if (action != "ABORT") {
                table.conflict_clauses.push_back(
                    column ? detail::format("ON CONFLICT {} on '{}'", action, column_name())
                           : detail::format("ON CONFLICT {} on a table constraint", action));
            }
            at += 3;
            continue;
        }

        if (is_keyword(token, "DEFERRABLE")) {
            const bool negated  = at > begin && is_keyword(tokens[at - 1], "NOT");
            const bool deferred = at + 2 < end && is_keyword(tokens[at + 1], "INITIALLY") &&
                                  is_keyword(tokens[at + 2], "DEFERRED");
            if (deferred && !negated) {
                table.deferred_keys.push_back(column ? std::vector<std::string>{column_name()}
                                                     : key_columns);
            }
            ++at;
            continue;
        }

        // A type's arguments, a default or generated expression, a column
        // list: nothing inside says anything more about the table.
        if (is_symbol(token, "(")) {
            at = closing(tokens, at) + 1;
            continue;
        }
        ++at;
    }
}

/// Everything a stored CREATE TABLE says that the pragmas do not.
[[nodiscard]] SqliteTableDdl parse_sqlite_table(std::string_view ddl) {
    SqliteTableDdl table;
    const auto     tokens = tokenize(ddl);

    // The column list is the first parenthesis: nothing before it -- CREATE,
    // TEMP, TABLE, IF NOT EXISTS, the name -- opens one.
    std::size_t open = 0;
    while (open < tokens.size() && !is_symbol(tokens[open], "(")) {
        ++open;
    }
    if (open == tokens.size()) {
        return table;
    }
    const std::size_t shut = closing(tokens, open);

    std::size_t begin = open + 1;
    std::size_t depth = 0;
    for (std::size_t i = open + 1; i <= shut && i <= tokens.size(); ++i) {
        const bool last = i == shut || i == tokens.size();
        if (last || (depth == 0 && is_symbol(tokens[i], ","))) {
            if (i > begin) {
                read_definition(ddl, tokens, begin, i, table);
            }
            begin = i + 1;
            if (last) {
                break;
            }
            continue;
        }
        if (is_symbol(tokens[i], "(")) {
            ++depth;
        } else if (is_symbol(tokens[i], ")") && depth > 0) {
            --depth;
        }
    }

    // Table options follow the list, separated by commas.
    for (std::size_t i = shut + 1; i < tokens.size(); ++i) {
        if (is_keyword(tokens[i], "WITHOUT") && i + 1 < tokens.size() &&
            is_keyword(tokens[i + 1], "ROWID")) {
            table.without_rowid = true;
        }
        if (is_keyword(tokens[i], "STRICT")) {
            table.strict = true;
        }
    }
    return table;
}

void read_sqlite_columns(driver::Connection& c, SnapshotTable& table, std::string_view ddl,
                         const SqliteTableDdl& shape) {
    // Each CHECK the library wrote belongs to one column, and a second of the
    // same shape on that column is somebody else's.
    std::vector<bool> claimed(shape.checks.size(), false);
    const auto        claim = [&](std::string_view column, const auto& shaped) {
        for (std::size_t i = 0; i < shape.checks.size(); ++i) {
            const auto& check = shape.checks[i];
            if (!claimed[i] && !check.column.empty() && same_identifier(check.column, column) &&
                shaped(check)) {
                claimed[i] = true;
                return &check;
            }
        }
        return static_cast<const SqliteCheck*>(nullptr);
    };

    auto stmt = c.prepare("SELECT name, type, \"notnull\", dflt_value, pk "
                          "FROM pragma_table_info(?) ORDER BY cid");
    stmt->bind(0, std::string_view{table.name});

    while (stmt->step()) {
        SnapshotColumn column;
        column.name          = stmt->get_string(0);
        column.declared_type = stmt->get_string(1);
        column.type          = sqlite_affinity(column.declared_type);
        column.primary_key   = stmt->get_int64(4) > 0;
        // Taken at its word, including on a key column. SQLite's own
        // long-standing quirk is that a PRIMARY KEY on a rowid table does not
        // imply NOT NULL: `k TEXT PRIMARY KEY` stores a NULL key, and two of
        // them. The pragma says so (notnull = 0), and it says 1 wherever the
        // engine does refuse one -- NOT NULL written out, WITHOUT ROWID,
        // STRICT. Recording every key as non-nullable hid the difference:
        // a table that took NULL keys attested as matching a model whose
        // freshly built table refused them.
        //
        // The one place the pragma's 0 is not the truth is the rowid alias,
        // which never stores a NULL -- it is replaced with a new rowid. That
        // is settled below, once the alias is known.
        column.nullable      = stmt->get_int64(2) == 0;
        // Only where a parenthesised number actually is a length. The same
        // syntax carries precision and scale on DECIMAL(5,2), and reading the
        // 5 as a maximum length would have every decimal column drift against
        // a model that never declared one.
        if (column.type == ColumnType::text) {
            const auto* check =
                claim(column.name, [](const SqliteCheck& shaped) { return shaped.one_of.has_value(); });
            if (check != nullptr) {
                column.allowed = *check->one_of;
            }
        }

        // SQLite has no unsigned integer, so an unsigned column is an INTEGER
        // with the CHECK beside it -- and a CHECK nobody reads back is a
        // signedness nobody compares. It says nothing about width, and no
        // width is stored, so it reads as the widest unsigned type.
        if (column.type == ColumnType::int64 &&
            claim(column.name, [](const SqliteCheck& shaped) { return shaped.not_negative; }) !=
                nullptr) {
            column.type = ColumnType::uint64;
        }

        // Read for any type rather than only text. The model can only ask for
        // a collation on a text column, but this is also what a rewrite
        // carries forward, and it carries forward whatever the database
        // actually has.
        column.collation = sqlite_collation(sqlite_column_clause(ddl, column.name));

        if (column.type == ColumnType::text || column.type == ColumnType::blob) {
            column.max_length = parse_length(column.declared_type);
            // SQLite stores what it is given whatever the type says, so a
            // declared CHAR(n) is a statement of intent that survives into a
            // scaffold rather than something the engine enforces. Read back so
            // the model and the snapshot agree about what was written.
            column.fixed_length = upper(column.declared_type).starts_with("CHAR");
        } else if (column.type == ColumnType::decimal) {
            const auto parts  = parse_precision_scale(column.declared_type);
            column.precision  = parts.first;
            column.scale      = parts.second;
        }
        if (!stmt->is_null(3)) {
            column.default_sql = stmt->get_string(3);
        }
        table.columns.push_back(std::move(column));
    }

    // The rowid alias: a rowid table's single-column primary key declared
    // exactly INTEGER. SQLite hands it a key on every insert that leaves it
    // out, AUTOINCREMENT or not -- the keyword only stops a key being handed
    // out twice. Read off the keyword alone, a plain `INTEGER PRIMARY KEY` was
    // no identity: a scaffolded model sent the key as 0, the row was stored
    // under 0, and the next insert was refused as a duplicate.
    //
    // Not INT or BIGINT, which are ordinary columns; not WITHOUT ROWID, which
    // has no rowid to alias; and not a column-constraint PRIMARY KEY DESC,
    // which SQLite keeps as an ordinary column for compatibility.
    if (!shape.without_rowid) {
        SnapshotColumn* key  = nullptr;
        std::size_t     keys = 0;
        for (auto& column : table.columns) {
            if (column.primary_key) {
                key = &column;
                ++keys;
            }
        }
        if (keys == 1 && upper(key->declared_type) == "INTEGER") {
            const auto* declared = shape.find_column(key->name);
            if (declared == nullptr || !declared->primary_key_descending) {
                key->identity      = true;
                key->autoincrement = shape.key_autoincrement ||
                                     (declared != nullptr && declared->autoincrement);
                // A NULL written here becomes the next rowid, so the column
                // never holds one however the pragma reports it.
                key->nullable = false;
            }
        }
    }

    // Whatever CHECK is left over is either one the model declares -- the
    // differ will recognise it by what it says -- or somebody else's, which a
    // rebuild would drop on the floor.
    for (std::size_t i = 0; i < shape.checks.size(); ++i) {
        if (!claimed[i]) {
            table.checks.push_back(SnapshotCheck{shape.checks[i].name,
                                                 shape.checks[i].column,
                                                 shape.checks[i].expression});
        }
    }
}

/// The generated columns of a table, which `pragma_table_info` leaves out.
///
/// Invisible everywhere else in the snapshot, and therefore invisible to the
/// differ: a rebuild that regenerates the table from the model takes them with
/// it, and nothing said so.
void read_sqlite_generated_columns(driver::Connection& c, SnapshotTable& table) {
    try {
        // hidden 2 is a VIRTUAL generated column and 3 a STORED one; 1 is a
        // virtual table's own hidden column, which is not this.
        auto stmt = c.prepare("SELECT name FROM pragma_table_xinfo(?) "
                              "WHERE hidden IN (2, 3) ORDER BY cid");
        stmt->bind(0, std::string_view{table.name});
        while (stmt->step()) {
            table.generated_columns.push_back(stmt->get_string(0));
        }
    } catch (const database_error&) {
        // A SQLite without table_xinfo is a SQLite without generated columns.
    }
}

void read_sqlite_indexes(driver::Connection& c, SnapshotTable& table) {
    struct Listed {
        std::string name;
        bool        unique;
        std::string origin;
        bool        partial;
    };
    std::vector<Listed> listed;

    {
        auto stmt =
            c.prepare("SELECT name, \"unique\", origin, partial FROM pragma_index_list(?)");
        stmt->bind(0, std::string_view{table.name});
        while (stmt->step()) {
            listed.push_back({stmt->get_string(0), stmt->get_int64(1) != 0,
                              stmt->get_string(2), stmt->get_int64(3) != 0});
        }
    }

    for (const auto& entry : listed) {
        SnapshotIndex index;
        index.name   = entry.name;
        index.unique = entry.unique;
        // pragma_index_list reports three origins: 'c' for an index created
        // by CREATE INDEX, 'pk' for the one backing the primary key, and 'u'
        // for the one backing an inline UNIQUE column constraint. Only 'c'
        // is a separate object. The other two are named by SQLite
        // (sqlite_autoindex_<table>_<n>), never appear in a model, and
        // cannot be dropped while the constraint stands.
        index.primary           = entry.origin == "pk";
        index.constraint_backed = entry.origin != "c";
        // `CREATE INDEX ... WHERE`: only some rows are in it, which no model
        // can say.
        index.partial           = entry.partial;

        // index_xinfo rather than index_info, for three things index_info does
        // not report: which entries are expressions rather than columns, the
        // sort order, and the collation. Without them an index over an
        // expression read as an ordinary index over a column with no name, and
        // a rebuild put every index back ascending and BINARY.
        auto stmt = c.prepare("SELECT name, cid, \"desc\", coll FROM pragma_index_xinfo(?) "
                              "WHERE key = 1 ORDER BY seqno");
        stmt->bind(0, std::string_view{entry.name});
        while (stmt->step()) {
            // cid -2 is an expression, -1 the rowid; neither has a name.
            const bool expression = stmt->get_int64(1) == -2;
            auto       name = stmt->is_null(0) ? std::string{} : stmt->get_string(0);

            index.expression = index.expression || expression;
            index.descending.push_back(stmt->get_int64(2) != 0);

            // The collation only where it is not the column's own: that is
            // what the index adds, and the rest is what it would have had
            // anyway.
            const auto* column = name.empty() ? nullptr : table.find_column(name);
            const auto  own    = column != nullptr ? column->collation : std::string{};
            auto        coll   = stmt->is_null(3) ? std::string{} : stmt->get_string(3);
            index.collations.push_back(comparable_collation(coll, Dialect::sqlite) ==
                                               comparable_collation(own, Dialect::sqlite)
                                           ? std::string{}
                                           : std::move(coll));

            index.columns.push_back(std::move(name));
        }
        table.indexes.push_back(std::move(index));
    }
}

/// The primary key columns of a table, in key order.
[[nodiscard]] std::vector<std::string> sqlite_primary_key(driver::Connection& c,
                                                          const std::string&  table) {
    std::vector<std::pair<std::int64_t, std::string>> keys;

    // Declaration order (`cid`), deliberately, not the key's own ordinal
    // (`pk`). This list is compared against the model's `key_columns()`,
    // which is in declaration order, so a table declaring
    // `PRIMARY KEY (b, a)` over columns declared `a, b` has to line up the
    // same way on both sides or it drifts forever.
    auto stmt = c.prepare("SELECT name, cid FROM pragma_table_info(?) WHERE pk > 0");
    stmt->bind(0, std::string_view{table});
    while (stmt->step()) {
        keys.emplace_back(stmt->get_int64(1), stmt->get_string(0));
    }
    std::sort(keys.begin(), keys.end());

    std::vector<std::string> names;
    names.reserve(keys.size());
    for (auto& [position, name] : keys) {
        names.push_back(std::move(name));
    }
    return names;
}

void read_sqlite_foreign_keys(driver::Connection& c, SnapshotTable& table,
                              const SqliteTableDdl& shape) {
    struct Row {
        std::int64_t id;
        std::string  referenced_table;
        std::string  from;
        std::string  to;
        std::string  on_update;
        std::string  on_delete;
    };
    std::vector<Row> rows;

    auto stmt = c.prepare("SELECT id, \"table\", \"from\", \"to\", on_update, on_delete "
                          "FROM pragma_foreign_key_list(?) ORDER BY id, seq");
    stmt->bind(0, std::string_view{table.name});
    while (stmt->step()) {
        rows.push_back({stmt->get_int64(0), stmt->get_string(1), stmt->get_string(2),
                        stmt->is_null(3) ? std::string{} : stmt->get_string(3),
                        stmt->get_string(4), stmt->get_string(5)});
    }

    // Group by id: one foreign key may span several columns.
    for (std::size_t i = 0; i < rows.size();) {
        const std::int64_t id = rows[i].id;

        SnapshotForeignKey fk;
        fk.referenced_table = rows[i].referenced_table;
        fk.on_delete        = parse_action(rows[i].on_delete);
        fk.on_update        = parse_action(rows[i].on_update);

        while (i < rows.size() && rows[i].id == id) {
            fk.columns.push_back(rows[i].from);
            if (!rows[i].to.empty()) {
                fk.referenced_columns.push_back(rows[i].to);
            }
            ++i;
        }

        // A reference written without naming the target columns points at the
        // referenced table's primary key, and pragma_foreign_key_list reports
        // NULL for it rather than filling it in. Leaving it empty would make
        // the key match nothing in the model, which since the rebuild landed
        // means silently rebuilding the table on every single run.
        if (fk.referenced_columns.empty() && !fk.referenced_table.empty()) {
            fk.referenced_columns = sqlite_primary_key(c, fk.referenced_table);
        }

        // SQLite does not report constraint names at all. Synthesising the
        // same name the emitter would have chosen lets the differ match a key
        // it created rather than proposing to drop and recreate it forever.
        fk.name = generated_identifier(
            detail::format("FK_{}_{}_{}", table.name, fk.referenced_table,
                           fk.columns.empty() ? "" : fk.columns.front()),
            Dialect::mysql);

        // pragma_foreign_key_list does not report DEFERRABLE, so it comes from
        // the stored statement, matched on the columns -- the only identity a
        // SQLite foreign key has.
        fk.deferred = std::any_of(
            shape.deferred_keys.begin(), shape.deferred_keys.end(),
            [&](const std::vector<std::string>& columns) {
                return columns.size() == fk.columns.size() &&
                       std::equal(columns.begin(), columns.end(), fk.columns.begin(),
                                  [](const std::string& a, const std::string& b) {
                                      return same_identifier(a, b);
                                  });
            });

        table.foreign_keys.push_back(std::move(fk));
    }
}

/// The AUTOINCREMENT high-water mark, when there is one.
///
/// `sqlite_sequence` only exists once some table has been created with
/// AUTOINCREMENT, so its absence is an ordinary answer rather than a fault.
void read_sqlite_sequence(driver::Connection& c, SnapshotTable& table) {
    try {
        auto stmt = c.prepare("SELECT seq FROM sqlite_sequence WHERE name = ?");
        stmt->bind(0, std::string_view{table.name});
        if (stmt->step() && !stmt->is_null(0)) {
            table.identity_sequence = stmt->get_int64(0);
        }
    } catch (const database_error&) {
        // No sqlite_sequence at all: nothing in this database is
        // AUTOINCREMENT, so there is no high-water mark to preserve.
    }
}

/// Two SQL statements, compared as the same statement.
///
/// SQLite stores `CREATE TRIGGER` text verbatim, so today this is an exact
/// match and the normalisation does nothing. It is here so that a future
/// version which reformats what it stores produces a corrected trigger rather
/// than a schema that reports drift on every run and never settles.
[[nodiscard]] bool same_statement(std::string_view a, std::string_view b) {
    const auto squeeze = [](std::string_view text) {
        std::string out;
        bool        space = false;
        for (const char c : text) {
            const bool blank = c == ' ' || c == '\t' || c == '\n' || c == '\r';
            if (blank) {
                space = true;
                continue;
            }
            if (space && !out.empty()) {
                out += ' ';
            }
            space = false;
            out += c;
        }
        return out;
    };
    return squeeze(a) == squeeze(b);
}

/// Two identifiers SQLite would call the same: without regard to ASCII case.
[[nodiscard]] bool same_identifier(std::string_view a, std::string_view b) {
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

/// Two `CREATE TRIGGER` statements that are the same apart from the name.
///
/// Cut at the text that follows the name in the generated statement, so the
/// name -- however it is quoted, and whatever it is -- takes no part. A name
/// that itself contains that text cuts in the wrong place and compares as
/// different, which is the safe direction: the trigger stays the user's.
[[nodiscard]] bool same_trigger_body(std::string_view generated, std::string_view stored) {
    constexpr std::string_view head       = "CREATE TRIGGER ";
    constexpr std::string_view after_name = " AFTER UPDATE ON ";
    if (!generated.starts_with(head) || !stored.starts_with(head)) {
        return false;
    }
    const auto a = generated.find(after_name);
    const auto b = stored.find(after_name);
    if (a == std::string_view::npos || b == std::string_view::npos) {
        return false;
    }
    return same_statement(generated.substr(a), stored.substr(b));
}

/// The `on_update_now` trigger as a release before this one wrote it.
///
/// Kept, rather than forgotten with the code that generated it, because the
/// reader recognises this library's trigger by its text: an old one has to go
/// on reading as the library's, or a rebuild replays it beside the new one and
/// removing the clause removes only one of the two. The text is frozen -- it
/// describes what is in databases already, not what anything writes now.
///
/// It differs from the current text in the two ways that were wrong with it:
/// `=` in the WHEN, which is NULL rather than true for a column holding NULL,
/// and the rowid it finds its row by, which a WITHOUT ROWID table does not
/// have and a column called `rowid` hides.
[[nodiscard]] std::string legacy_on_update_trigger_sql(std::string_view table,
                                                       std::string_view column) {
    const auto name = quote_identifier(on_update_trigger_name(table, column), Dialect::sqlite);
    const auto tbl  = quote_identifier(table, Dialect::sqlite);
    const auto col  = quote_identifier(column, Dialect::sqlite);

    return detail::format("CREATE TRIGGER {} AFTER UPDATE ON {} FOR EACH ROW "
                          "WHEN NEW.{} = OLD.{} "
                          "BEGIN UPDATE {} SET {} = strftime('%Y-%m-%d %H:%M:%f', 'now') "
                          "WHERE rowid = NEW.rowid; END",
                          name, tbl, col, col, tbl, col);
}

/// Every view in the database, with the identifiers each one names.
///
/// Not part of any diff: see `SnapshotView`.
void read_sqlite_views(driver::Connection& c, SchemaSnapshot& snapshot) {
    auto stmt = c.prepare("SELECT name, sql FROM sqlite_master WHERE type = 'view' "
                          "AND sql IS NOT NULL ORDER BY name");
    while (stmt->step()) {
        SnapshotView view;
        view.name = stmt->get_string(0);
        view.sql  = stmt->get_string(1);

        for (const auto& token : tokenize(view.sql)) {
            if (token.kind == SqlToken::Kind::word ||
                token.kind == SqlToken::Kind::identifier) {
                view.identifiers.push_back(token.text);
            }
        }
        snapshot.views.push_back(std::move(view));
    }
}

/// The CREATE TRIGGER text of every trigger on a table Schemata does not
/// model, and `on_update_now` for the one it does.
///
/// SQLite has no ON UPDATE CURRENT_TIMESTAMP, so `on_update_now` is written
/// as a trigger with a name this library chooses. Recognising that name on
/// the way back is what makes the clause visible to the differ: without it a
/// model declaring it got no trigger and no drift, and a model that had
/// dropped it kept a trigger still rewriting the column on every update --
/// both silent, and both clean according to verify_schema.
///
/// Recognised by its name *and* by its body. The name alone was enough for a
/// while, and it made `verify_schema()` attest a database whose behaviour was
/// not the model's: replace the library's trigger with one of the same name
/// and a hostile body and the schema read clean for ever, while an arbitrary
/// statement ran on every UPDATE and the column the model said would update
/// itself never did.
///
/// Comparing the body is safe here in a way it would not be for a hand-written
/// object, because this one is generated: SQLite stores the `CREATE TRIGGER`
/// text exactly as it was given, so the comparison is against a string this
/// library wrote.
///
/// The one thing that rewrites it is `ALTER TABLE ... RENAME`. Renaming the
/// table or the column rewrites the body for the new name and keeps the old
/// trigger name, so the name alone stopped recognising the library's trigger
/// the moment the model followed an out-of-band rename: it read as the
/// user's, the model got a second trigger doing the same job, and removing
/// the clause removed only that one -- while verify_schema() read clean. So a
/// trigger whose body is the generated one for a column of this table, apart
/// from its name, is the library's whatever it is called. It is marked
/// modelled, and the differ drops the stray name and creates the trigger under
/// the right one if the column still declares the clause. Only the right name
/// *and* the right body say the clause is present.
///
/// The text itself has changed once, and the old one is still recognised --
/// see `legacy_on_update_trigger_sql`. A database an older release built is
/// full of triggers in that text, and reading them as somebody else's would
/// have the differ leave them alone while creating a second trigger beside
/// each of them, both stamping the same column.
///
/// Every trigger is recorded either way. The unmodelled ones are read so the
/// rebuild can put them back -- DROP TABLE takes its triggers with it and
/// nothing else would -- and a modelled one is recorded because its name is
/// database-scoped: another table holding that name is the one thing that
/// stops `CREATE TRIGGER` from ever succeeding.
void read_sqlite_triggers(driver::Connection& c, SnapshotTable& table) {
    // The statement the library would generate for each column under the names
    // the database has now, and the one an older release generated for it.
    std::vector<std::string> generated;
    std::vector<std::string> legacy;
    generated.reserve(table.columns.size());
    legacy.reserve(table.columns.size());

    for (const auto& live : table.columns) {
        // The key columns travel with the stamped one, in declaration order:
        // the trigger finds its row by primary key, and this text only matches
        // the one the differ generates if both are built the same way.
        Table one;
        one.name = table.name;
        for (const auto& other : table.columns) {
            const bool stamped = same_identifier(other.name, live.name);
            if (!other.primary_key && !stamped) {
                continue;
            }
            Column column;
            column.name          = other.name;
            column.primary_key   = other.primary_key;
            column.on_update_now = stamped;
            one.columns.push_back(std::move(column));
        }

        auto statements = table_trigger_statements(one, Dialect::sqlite);
        generated.push_back(statements.empty() ? std::string{} : std::move(statements.front()));
        legacy.push_back(legacy_on_update_trigger_sql(table.name, live.name));
    }

    auto stmt = c.prepare("SELECT name, sql FROM sqlite_master WHERE type = 'trigger' "
                          "AND tbl_name = ? AND sql IS NOT NULL");
    stmt->bind(0, std::string_view{table.name});
    while (stmt->step()) {
        SnapshotTrigger trigger;
        trigger.name = stmt->get_string(0);
        trigger.sql  = stmt->get_string(1);

        for (std::size_t i = 0; i < table.columns.size(); ++i) {
            auto& column = table.columns[i];
            if (!same_identifier(trigger.name, on_update_trigger_name(table.name, column.name))) {
                continue;
            }
            // In Schemata's own namespace, so the model owns the name: a
            // rebuild regenerates it rather than replaying whatever is there.
            trigger.modelled = true;

            // But the clause is only present if the trigger actually does
            // what the clause means. A body that is not the generated one is
            // reported as no clause at all, and the differ replaces it.
            column.on_update_now = same_statement(generated[i], trigger.sql);

            // Unless it is what this library used to write, which is the same
            // clause said an older way. Still the library's -- so a rebuild
            // regenerates it rather than replaying it -- but not the text the
            // model means now, so the column reads as not carrying the clause
            // and the differ replaces it as a heal.
            trigger.outdated =
                !column.on_update_now && same_statement(legacy[i], trigger.sql);
            break;
        }

        if (!trigger.modelled) {
            // Not the name, but perhaps the body: carried here by a rename.
            // Either text, for the same reason -- an old one under a stray
            // name is still this library's trigger.
            const auto is_generated_body = [&](const std::string& body) {
                return same_trigger_body(body, trigger.sql);
            };
            trigger.modelled =
                std::any_of(generated.begin(), generated.end(), is_generated_body) ||
                std::any_of(legacy.begin(), legacy.end(), is_generated_body);
        }

        table.triggers.push_back(std::move(trigger));
    }
}

[[nodiscard]] SchemaSnapshot read_sqlite(driver::Connection& c) {
    SchemaSnapshot snapshot;
    snapshot.dialect = Dialect::sqlite;

    // SQLite keeps a table name's case and compares it without: `ord_case`
    // and `Ord_Case` are one table. Saying otherwise made a model renaming a
    // table by case alone propose a CREATE TABLE refused as "already exists"
    // on every run. Its fold is ASCII, which is exactly what same_table_name
    // does.
    snapshot.folds_table_names = true;

    // ALTER TABLE ... DROP COLUMN arrived in 3.35. A version the library will
    // not say is taken as having it, which is every SQLite built this decade.
    const auto version = parse_server_version(c.server_version());
    snapshot.drops_columns_in_place = !version.known() || version >= ServerVersion{3, 35, 0};
    snapshot.strict_tables          = !version.known() || version >= ServerVersion{3, 37, 0};

    // Read once for the whole database, because whether a table is a shadow
    // depends on what other tables are there.
    const auto virtuals = sqlite_virtual_table_names(c);

    for (const auto& name : sqlite_table_names(c)) {
        SnapshotTable table;
        table.name = name;

        table.virtual_table = std::any_of(virtuals.begin(), virtuals.end(),
                                          [&](const std::string& v) {
                                              return upper(v) == upper(name);
                                          });
        if (!table.virtual_table) {
            table.shadow_of = sqlite_shadow_owner(name, virtuals);
        }

        const std::string    ddl   = sqlite_table_ddl(c, name);
        const SqliteTableDdl shape = parse_sqlite_table(ddl);

        table.without_rowid    = shape.without_rowid;
        table.strict           = shape.strict;
        table.conflict_clauses = shape.conflict_clauses;

        read_sqlite_columns(c, table, ddl, shape);
        read_sqlite_generated_columns(c, table);
        read_sqlite_indexes(c, table);
        read_sqlite_foreign_keys(c, table, shape);
        read_sqlite_triggers(c, table);
        read_sqlite_sequence(c, table);
        snapshot.tables.push_back(std::move(table));
    }

    read_sqlite_views(c, snapshot);
    return snapshot;
}

// ---------------------------------------------------------------------------
// MySQL family
// ---------------------------------------------------------------------------

/// Normalise a MySQL type into Schemata's vocabulary.
///
/// `data_type` is the bare name; `column_type` carries the display width,
/// which is the only thing distinguishing a boolean from a small integer.
[[nodiscard]] ColumnType mysql_type(std::string_view data_type,
                                    std::string_view column_type) {
    const auto d = upper(data_type);
    const auto c = upper(column_type);

    // UNSIGNED lives in COLUMN_TYPE, never in DATA_TYPE: information_schema
    // reports `bigint(20) unsigned` as data type `bigint`, so reading the
    // bare name alone loses half the type.
    const bool no_sign = contains(c, "UNSIGNED");

    if (d == "TINYINT") {
        // TINYINT(1) is how both engines spell a boolean. Losing this
        // distinction would make the differ rewrite every boolean column.
        if (c.starts_with("TINYINT(1)") && !no_sign) {
            return ColumnType::boolean;
        }
        return no_sign ? ColumnType::uint8 : ColumnType::int8;
    }
    if (d == "SMALLINT") {
        return no_sign ? ColumnType::uint16 : ColumnType::int16;
    }
    if (d == "MEDIUMINT" || d == "INT" || d == "INTEGER") {
        // MEDIUMINT is three bytes and C++ has no such type, so it reads as
        // the four-byte one. Widening rather than narrowing: every MEDIUMINT
        // value fits, and the only cost is that re-emitting the model would
        // declare INT. Recorded in `declared_type` for scaffolding.
        return no_sign ? ColumnType::uint32 : ColumnType::int32;
    }
    if (d == "BIGINT") {
        return no_sign ? ColumnType::uint64 : ColumnType::int64;
    }
    if (d == "FLOAT") {
        return ColumnType::real32;
    }
    if (d == "DOUBLE") {
        return ColumnType::real;
    }
    if (d == "DECIMAL" || d == "NUMERIC") {
        return ColumnType::decimal;
    }
    if (d == "DATE") {
        return ColumnType::date;
    }
    if (d == "DATETIME" || d == "TIMESTAMP") {
        return ColumnType::timestamp;
    }
    if (d == "BINARY" || d == "VARBINARY" || d.ends_with("BLOB")) {
        return ColumnType::blob;
    }
    if (d == "BIT") {
        // An n-bit unsigned number, which both servers take and give as an
        // integer. It fell through to text, so a scaffolded member bound the
        // digits as a string and every insert failed as "data too long". Read
        // as the narrowest unsigned integer that holds n bits, which inserts
        // and reads back -- and which a model declaring it matches, rather
        // than drifting against the column it was scaffolded from.
        const int bits = parse_length(c).value_or(1);
        return bits <= 8    ? ColumnType::uint8
               : bits <= 16 ? ColumnType::uint16
               : bits <= 32 ? ColumnType::uint32
                            : ColumnType::uint64;
    }
    // CHAR, VARCHAR, the TEXT family, ENUM, SET and JSON all land here.
    return ColumnType::text;
}

/// The declared length of a MySQL textual or binary column, as the model
/// would have had to declare it to produce this type.
///
/// `CHARACTER_MAXIMUM_LENGTH` is populated for every one of these, so it
/// cannot be used on its own: plain `TEXT` reports 65535, and recording that
/// would make every column the model left unbounded read back as bounded and
/// drift forever. The type name is what says which of the two a length means.
struct TextShape {
    std::optional<int> max_length;
    bool               fixed = false;
};

[[nodiscard]] TextShape mysql_text_shape(std::string_view data_type,
                                         std::optional<int> declared) {
    const auto d = upper(data_type);

    // Genuinely declared lengths, where the number is the model's own.
    if (d == "CHAR" || d == "BINARY") {
        return {declared, true};
    }
    if (d == "VARCHAR" || d == "VARBINARY") {
        return {declared, false};
    }

    // Size variants, where the length is the type's ceiling rather than
    // anything anyone asked for. Reported as that ceiling so the writer picks
    // the same type back.
    if (d == "TINYTEXT" || d == "TINYBLOB") {
        return {max_tinytext_length, false};
    }
    if (d == "MEDIUMTEXT" || d == "MEDIUMBLOB") {
        return {max_mediumtext_length, false};
    }
    if (d == "LONGTEXT" || d == "LONGBLOB") {
        return {max_declarable_length, false};
    }

    // Plain TEXT and BLOB are the unbounded spelling: no declared length.
    return {std::nullopt, false};
}

/// A value as the SQL literal that produces it.
///
/// A quote and a backslash are both doubled, which is how MariaDB reports one
/// back and how both servers read one: the string this returns evaluates to
/// the value it was given on either engine.
[[nodiscard]] std::string quoted_sql_literal(std::string_view value) {
    std::string out = "'";
    for (const char ch : value) {
        if (ch == '\'' || ch == '\\') {
            out += ch;
        }
        out += ch;
    }
    out += '\'';
    return out;
}

/// Whether a default of this type has to be quoted to be SQL.
///
/// A number reads the same either way. Everything else -- text, an
/// enumeration's member, a date, a timestamp -- is a string literal, and
/// `DEFAULT 2020-01-01 00:00:00` is not a statement any server will take.
[[nodiscard]] bool default_needs_quoting(ColumnType type) {
    return !is_integer(type) && type != ColumnType::boolean && type != ColumnType::real &&
           type != ColumnType::real32 && type != ColumnType::decimal;
}

/// The tables `read_mysql` reads, by their names as the catalog prints them.
///
/// Each catalog is read once for the whole schema, never once a table, and
/// every row names the table it belongs to. A row naming none of these -- a
/// view's, a MariaDB sequence's, a bookkeeping table's -- is passed over.
/// Matched byte for byte: every catalog prints a table's name as `TABLES` does.
class TablesByName {
public:
    explicit TablesByName(std::vector<SnapshotTable>& tables) {
        for (auto& table : tables) {
            by_name_.emplace(table.name, &table);
        }
    }

    /// The table named in column `column` of the current row, or null.
    [[nodiscard]] SnapshotTable* find(driver::Statement& stmt, int column) {
        if (stmt.is_null(column)) {
            return nullptr;
        }
        // The rows come ordered by table, so the one before is usually it.
        auto name = stmt.get_string(column);
        if (!looked_ || name != last_name_) {
            const auto it = by_name_.find(name);
            last_         = it == by_name_.end() ? nullptr : it->second;
            last_name_    = std::move(name);
            looked_       = true;
        }
        return last_;
    }

private:
    std::map<std::string, SnapshotTable*, std::less<>> by_name_;
    std::string                                        last_name_;
    SnapshotTable*                                     last_   = nullptr;
    bool                                               looked_ = false;
};

void read_mysql_columns(driver::Connection& c, TablesByName& tables, Dialect dialect) {
    auto stmt = c.prepare(
        "SELECT COLUMN_NAME, DATA_TYPE, COLUMN_TYPE, IS_NULLABLE, COLUMN_DEFAULT, "
        "       EXTRA, CHARACTER_MAXIMUM_LENGTH, COLUMN_KEY, "
        "       NUMERIC_PRECISION, NUMERIC_SCALE, DATETIME_PRECISION, "
        "       COLLATION_NAME, GENERATION_EXPRESSION, TABLE_NAME "
        "FROM information_schema.COLUMNS "
        "WHERE TABLE_SCHEMA = DATABASE() "
        "ORDER BY TABLE_NAME, ORDINAL_POSITION");

    while (stmt->step()) {
        SnapshotTable* table = tables.find(*stmt, 13);
        if (table == nullptr) {
            continue;
        }
        // The two columns a MariaDB system-versioned table keeps its period in.
        // Declared implicitly they are invisible and never listed here at all;
        // declared by name (`GENERATED ALWAYS AS ROW START`) they are listed
        // like any other column, so the differ read them as columns no model
        // declares and proposed dropping them -- destructive drift on every
        // run, and a drop the server refuses anyway (4119). They belong to the
        // table's versioning, not to its data.
        if (!stmt->is_null(12)) {
            const auto generated = upper(stmt->get_string(12));
            if (generated == "ROW START" || generated == "ROW END") {
                continue;
            }
        }

        SnapshotColumn column;
        column.name          = stmt->get_string(0);
        column.declared_type = stmt->get_string(2);
        column.type          = mysql_type(stmt->get_string(1), column.declared_type);
        column.nullable      = upper(stmt->get_string(3)) == "YES";
        column.identity      = contains(upper(stmt->get_string(5)), "AUTO_INCREMENT");

        // Both servers spell it in EXTRA, as "VIRTUAL GENERATED" or "STORED
        // GENERATED". The value is the server's to compute: an INSERT naming
        // the column is refused (MySQL 3105, MariaDB 1906), so a model that
        // maps one cannot write a row of its table at all.
        const auto extra = upper(stmt->get_string(5));
        column.generated =
            contains(extra, "VIRTUAL GENERATED") || contains(extra, "STORED GENERATED");

        if (!stmt->is_null(4)) {
            auto value = stmt->get_string(4);

            // MariaDB reports a nullable column with no default as the
            // four-character string "NULL"; MySQL reports SQL NULL for the
            // same column. Left alone, the same schema read from the two
            // servers produces two different models -- and the MariaDB one
            // then emits `DEFAULT NULL` where the MySQL one emits nothing,
            // which is a difference in text rather than in meaning.
            //
            // Only for a nullable column. On a NOT NULL column the word is a
            // real, if futile, default and saying so is the reader's job.
            if (!(column.nullable && upper(value) == "NULL")) {
                // MySQL reports the value a literal default holds where
                // MariaDB reports the SQL it was written as, so `DEFAULT 'new'`
                // read back as `new` on one server and `'new'` on the other.
                // A model declaring the default it wanted therefore drifted
                // for ever on MySQL -- the same MODIFY proposed on every run
                // -- and the scaffolder could not tell bare text from an
                // expression like `uuid()`, so it wrote a default and no
                // starting value.
                //
                // EXTRA is what tells the two apart: MySQL marks an expression
                // default DEFAULT_GENERATED and a literal not at all. Quoted
                // here, the two servers report one schema rather than two.
                if (dialect == Dialect::mysql && !contains(extra, "DEFAULT_GENERATED") &&
                    default_needs_quoting(column.type)) {
                    value = quoted_sql_literal(value);
                }
                column.default_sql = std::move(value);
            }
        }
        const auto data_type = upper(stmt->get_string(1));
        if (column.type == ColumnType::text || column.type == ColumnType::blob) {
            std::optional<int> declared;
            if (!stmt->is_null(6)) {
                const auto raw = stmt->get_int64(6);
                declared = raw > max_declarable_length
                               ? max_declarable_length
                               : static_cast<int>(raw);
            }
            const auto shape   = mysql_text_shape(data_type, declared);
            column.max_length  = shape.max_length;
            column.fixed_length = shape.fixed;
        }

        if (column.type == ColumnType::decimal) {
            if (!stmt->is_null(8)) {
                column.precision = static_cast<int>(stmt->get_int64(8));
            }
            if (!stmt->is_null(9)) {
                column.scale = static_cast<int>(stmt->get_int64(9));
            }
        }

        if (data_type == "ENUM") {
            // `enum('ok','denied')` -- the values are the type. Reported as
            // text with a set of allowed values rather than as a kind of its
            // own, so that everything already true of a text column stays
            // true of this one.
            column.allowed    = parse_quoted_list(column.declared_type, true);
            column.max_length = std::nullopt;
        }

        column.on_update_now = contains(upper(stmt->get_string(5)), "ON UPDATE CURRENT_TIMESTAMP");

        if (column.type == ColumnType::timestamp) {
            // Populated for DATETIME and TIMESTAMP and null for everything
            // else, so it needs no guarding beyond the type.
            if (!stmt->is_null(10)) {
                column.precision = static_cast<int>(stmt->get_int64(10));
            }
        }

        // Null for anything that is not a string, which is most columns.
        // Kept exactly as the server spells it: there is no portable
        // vocabulary to normalise a collation into, and inventing one would
        // mean claiming that two engines' collations agree.
        if (!stmt->is_null(11)) {
            column.collation = stmt->get_string(11);
        }

        table->columns.push_back(std::move(column));
    }
}

/// Flag the indexes InnoDB created on its own to back a foreign key.
///
/// When a foreign key's columns are not already indexed, InnoDB creates an
/// index for them and gives it the constraint's name. Nothing in the model
/// declares that index, so without this the differ proposes dropping it --
/// destructive, so `ensure_schema` refuses the entire diff, and the server
/// would refuse the drop anyway while the constraint stands.
///
/// Naming is the only signal available: `information_schema.STATISTICS` does
/// not say why an index exists. Matching on the name is exact rather than
/// heuristic, because InnoDB copies the constraint name verbatim.
void mark_constraint_backed_indexes(SnapshotTable& table) {
    for (SnapshotIndex& index : table.indexes) {
        const bool backs_a_key =
            std::any_of(table.foreign_keys.begin(), table.foreign_keys.end(),
                        [&](const SnapshotForeignKey& fk) { return fk.name == index.name; });
        if (backs_a_key) {
            index.constraint_backed = true;
        }
    }
}

void read_mysql_indexes(driver::Connection& c, TablesByName& tables,
                        std::vector<SnapshotTable>& read) {
    // SUB_PART is the prefix length, and COLUMN_NAME is NULL for a functional
    // index -- MySQL's `((lower(email)))`. A model can declare neither, and
    // reporting one as an ordinary index had the differ propose dropping it on
    // every run, which took every other change to the table down with it.
    auto stmt = c.prepare(
        "SELECT INDEX_NAME, NON_UNIQUE, COLUMN_NAME, SUB_PART, TABLE_NAME "
        "FROM information_schema.STATISTICS "
        "WHERE TABLE_SCHEMA = DATABASE() "
        "ORDER BY TABLE_NAME, INDEX_NAME, SEQ_IN_INDEX");

    // STATISTICS reports one row per index *column*, so a composite index
    // arrives spread across several rows in SEQ_IN_INDEX order.
    while (stmt->step()) {
        SnapshotTable* found = tables.find(*stmt, 4);
        if (found == nullptr) {
            continue;
        }
        SnapshotTable& table      = *found;
        const auto     name       = stmt->get_string(0);
        const bool     unique     = stmt->get_int64(1) == 0;
        const bool     expression = stmt->is_null(2);
        const bool     prefix     = !stmt->is_null(3);
        const auto     column     = expression ? std::string{} : stmt->get_string(2);

        auto it = std::find_if(table.indexes.begin(), table.indexes.end(),
                               [&](const SnapshotIndex& i) { return i.name == name; });
        if (it == table.indexes.end()) {
            SnapshotIndex index;
            index.name    = name;
            index.unique  = unique;
            index.primary = name == "PRIMARY";
            table.indexes.push_back(std::move(index));
            it = std::prev(table.indexes.end());
        }
        it->expression = it->expression || expression;
        it->prefix     = it->prefix || prefix;
        it->columns.push_back(column);
    }

    // The primary key is reported as an index named PRIMARY; mark the columns
    // rather than treating it as a separate object.
    for (auto& table : read) {
        if (const auto* primary = table.find_index("PRIMARY")) {
            for (const auto& name : primary->columns) {
                for (auto& column : table.columns) {
                    if (column.name == name) {
                        column.primary_key = true;
                    }
                }
            }
        }
    }
}

void read_mysql_foreign_keys(driver::Connection& c, TablesByName& tables) {
    // REFERENTIAL_CONSTRAINTS is what carries ON DELETE and ON UPDATE;
    // KEY_COLUMN_USAGE alone would silently report a cascade as no action.
    // The two are read apart and matched here by table and name, as a key's
    // name is unique in its schema: joined on the server at a schema's scope,
    // MariaDB took 40 to 80 ms where reading each costs one or two.
    struct Rules {
        std::string on_delete;
        std::string on_update;
    };
    std::map<std::pair<std::string, std::string>, Rules> rules;
    {
        auto stmt = c.prepare("SELECT TABLE_NAME, CONSTRAINT_NAME, DELETE_RULE, UPDATE_RULE "
                              "FROM information_schema.REFERENTIAL_CONSTRAINTS "
                              "WHERE CONSTRAINT_SCHEMA = DATABASE()");
        while (stmt->step()) {
            rules.emplace(std::pair{stmt->get_string(0), stmt->get_string(1)},
                          Rules{stmt->get_string(2), stmt->get_string(3)});
        }
    }

    // The referenced schema as well as the table. Scoped to DATABASE() on the
    // holding side only, so a key into another schema is read like any other
    // -- and read as one: without the schema, `world.items` came back as a key
    // onto this schema's `items`, whether or not there was one.
    auto stmt = c.prepare(
        "SELECT CONSTRAINT_NAME, COLUMN_NAME, REFERENCED_TABLE_NAME, "
        "       REFERENCED_COLUMN_NAME, TABLE_NAME, "
        "       CASE WHEN REFERENCED_TABLE_SCHEMA = TABLE_SCHEMA THEN '' "
        "            ELSE REFERENCED_TABLE_SCHEMA END "
        "FROM information_schema.KEY_COLUMN_USAGE "
        "WHERE TABLE_SCHEMA = DATABASE() AND REFERENCED_TABLE_NAME IS NOT NULL "
        "ORDER BY TABLE_NAME, CONSTRAINT_NAME, ORDINAL_POSITION");
    while (stmt->step()) {
        SnapshotTable* found = tables.find(*stmt, 4);
        if (found == nullptr) {
            continue;
        }
        SnapshotTable& table = *found;
        const auto     name  = stmt->get_string(0);

        auto it = std::find_if(table.foreign_keys.begin(), table.foreign_keys.end(),
                               [&](const SnapshotForeignKey& f) { return f.name == name; });
        if (it == table.foreign_keys.end()) {
            const auto rule = rules.find(std::pair{table.name, name});
            if (rule == rules.end()) {
                continue;  // gone between the two reads
            }
            SnapshotForeignKey fk;
            fk.name              = name;
            fk.referenced_schema = stmt->is_null(5) ? std::string{} : stmt->get_string(5);
            fk.referenced_table  = stmt->get_string(2);
            fk.on_delete         = parse_action(rule->second.on_delete);
            fk.on_update         = parse_action(rule->second.on_update);
            table.foreign_keys.push_back(std::move(fk));
            it = std::prev(table.foreign_keys.end());
        }
        it->columns.push_back(stmt->get_string(1));
        it->referenced_columns.push_back(stmt->get_string(3));
    }
}

/// The CHECK constraints a server holds.
///
/// Every one of them belongs to the application or to the model: unlike
/// SQLite, neither server is ever given a CHECK by this library. `one_of`
/// renders as ENUM here and an unsigned column as UNSIGNED, so there is
/// nothing to recognise and claim back the way the SQLite reader has to.
///
/// Which column a constraint was declared on is not recorded by either
/// server -- `CHECK_CONSTRAINTS` has the clause and the name and nothing
/// else -- so `SnapshotCheck::column` stays empty here. The differ matches on
/// the table's whole set for exactly that reason.
///
/// Each clause is kept as the server printed the expression -- what `SHOW
/// CREATE TABLE` shows. MySQL's `CHECK_CLAUSE` escapes that once more, every
/// quote and backslash behind a backslash, and the layer is taken off here;
/// MariaDB's is the printed expression already. A literal in it is still in
/// the server's own escapes, `'it\'s'`, which the differ reads as the server
/// would.
///
/// The two spell it differently. MariaDB's `CHECK_CONSTRAINTS` carries
/// `TABLE_NAME`, and is read alone. MySQL's does not: which table a CHECK is
/// on is in `TABLE_CONSTRAINTS`, and the two are read separately and matched
/// by name here, a CHECK's name being unique in its schema on MySQL. Never
/// joined on the server: at a schema's scope MySQL 8.4 took 90 to 120 ms to
/// join the two, in every form of the join tried, where reading both costs 2
/// to 4.
/// Only `TABLE_CONSTRAINTS` rows of type CHECK are matched, so a unique index
/// that shares a CHECK's name on another table does not take it too.
void read_mysql_checks(driver::Connection& c, TablesByName& tables, Dialect dialect) {
    if (dialect == Dialect::mariadb) {
        // LEVEL says whether a CHECK was written beside a column, which
        // decides how it can be dropped. MariaDB before 10.5.10 has no such
        // column, and every CHECK is read as a table's there.
        for (const bool levelled : {true, false}) {
            try {
                auto stmt = c.prepare(
                    levelled ? "SELECT CONSTRAINT_NAME, CHECK_CLAUSE, TABLE_NAME, LEVEL "
                               "FROM information_schema.CHECK_CONSTRAINTS "
                               "WHERE CONSTRAINT_SCHEMA = DATABASE() "
                               "ORDER BY TABLE_NAME, CONSTRAINT_NAME"
                             : "SELECT CONSTRAINT_NAME, CHECK_CLAUSE, TABLE_NAME "
                               "FROM information_schema.CHECK_CONSTRAINTS "
                               "WHERE CONSTRAINT_SCHEMA = DATABASE() "
                               "ORDER BY TABLE_NAME, CONSTRAINT_NAME");
                std::vector<std::pair<SnapshotTable*, SnapshotCheck>> read;
                while (stmt->step()) {
                    SnapshotTable* table = tables.find(*stmt, 2);
                    if (table == nullptr) {
                        continue;
                    }
                    SnapshotCheck check{stmt->get_string(0), {}, stmt->get_string(1)};
                    check.column_level =
                        levelled && !stmt->is_null(3) && stmt->get_string(3) == "Column";
                    read.emplace_back(table, std::move(check));
                }
                for (auto& [table, check] : read) {
                    table->checks.push_back(std::move(check));
                }
                return;
            } catch (const database_error&) {
                // No LEVEL (1054), and the query without it says whether
                // there is a catalog to read at all.
            }
        }
        return;
    }

    // MySQL's clause by the constraint's name. A MySQL before 8.0.16 has no
    // CHECK_CONSTRAINTS, because it has no CHECK: it parses one and throws it
    // away. Reading no constraints is the truth there. `guard_server` refuses
    // to write one in the first place, so nothing is silently unenforced.
    std::map<std::string, std::string, std::less<>> clauses;
    try {
        auto stmt = c.prepare("SELECT CONSTRAINT_NAME, CHECK_CLAUSE "
                              "FROM information_schema.CHECK_CONSTRAINTS "
                              "WHERE CONSTRAINT_SCHEMA = DATABASE()");
        while (stmt->step()) {
            // MySQL escapes the printed clause once more for the catalog, and
            // MariaDB does not; see `detail::mysql_check_clause`.
            clauses.emplace(stmt->get_string(0),
                            detail::mysql_check_clause(stmt->get_string(1)));
        }
    } catch (const database_error&) {
        return;
    }

    auto stmt = c.prepare("SELECT TABLE_NAME, CONSTRAINT_NAME "
                          "FROM information_schema.TABLE_CONSTRAINTS "
                          "WHERE CONSTRAINT_SCHEMA = DATABASE() AND CONSTRAINT_TYPE = 'CHECK' "
                          "ORDER BY TABLE_NAME, CONSTRAINT_NAME");
    while (stmt->step()) {
        SnapshotTable* table = tables.find(*stmt, 0);
        if (table == nullptr) {
            continue;
        }
        auto       name   = stmt->get_string(1);
        const auto clause = clauses.find(name);
        if (clause != clauses.end()) {
            table->checks.push_back(SnapshotCheck{std::move(name), {}, clause->second});
        }
    }
}

/// The keys other schemas hold onto this one's tables.
///
/// One query for the whole schema rather than one a table, since most schemas
/// have none. The server lists only the keys on tables this connection has some
/// privilege on, so a key it cannot see is not reported, and the server's own
/// refusal is what the caller meets for that one.
void read_mysql_inbound_keys(driver::Connection& c, SchemaSnapshot& snapshot) {
    auto stmt = c.prepare(
        "SELECT TABLE_SCHEMA, TABLE_NAME, CONSTRAINT_NAME, COLUMN_NAME, "
        "       REFERENCED_TABLE_NAME, REFERENCED_COLUMN_NAME "
        "FROM information_schema.KEY_COLUMN_USAGE "
        "WHERE REFERENCED_TABLE_SCHEMA = DATABASE() AND TABLE_SCHEMA <> DATABASE() "
        "ORDER BY TABLE_SCHEMA, TABLE_NAME, CONSTRAINT_NAME, ORDINAL_POSITION");
    while (stmt->step()) {
        const auto target = stmt->get_string(4);
        auto       it     = std::find_if(snapshot.tables.begin(), snapshot.tables.end(),
                                         [&](const SnapshotTable& t) {
                                   return snapshot.same_table_name(t.name, target);
                               });
        if (it == snapshot.tables.end()) {
            continue;  // onto a view, or a table the reader leaves out
        }

        auto schema = stmt->get_string(0);
        auto table  = stmt->get_string(1);
        auto name   = stmt->get_string(2);

        auto key = std::find_if(it->referenced_from.begin(), it->referenced_from.end(),
                                [&](const SnapshotInboundKey& k) {
                                    return k.schema == schema && k.table == table &&
                                           k.name == name;
                                });
        if (key == it->referenced_from.end()) {
            it->referenced_from.push_back(
                SnapshotInboundKey{std::move(schema), std::move(table), std::move(name), {}, {}});
            key = std::prev(it->referenced_from.end());
        }
        key->columns.push_back(stmt->get_string(3));
        key->referenced_columns.push_back(stmt->get_string(5));
    }
}

/// Whether a `sql_mode` value -- a comma-separated list of modes, as the
/// server prints it -- holds `mode`.
[[nodiscard]] bool sql_mode_says(std::string_view modes, std::string_view mode) {
    while (!modes.empty()) {
        const auto comma = modes.find(',');
        const auto one   = modes.substr(0, comma);
        if (one.size() == mode.size() &&
            std::equal(one.begin(), one.end(), mode.begin(), [](char a, char b) {
                const auto up = [](char x) {
                    return x >= 'a' && x <= 'z' ? static_cast<char>(x - 'a' + 'A') : x;
                };
                return up(a) == up(b);
            })) {
            return true;
        }
        modes.remove_prefix(comma == std::string_view::npos ? modes.size() : comma + 1);
    }
    return false;
}

/// The schema through the MySQL family's `information_schema`, in a fixed
/// number of statements whatever the number of tables: the session's
/// settings, the tables, and then each catalog once for the whole schema --
/// columns, indexes, foreign keys, CHECKs, and the keys other schemas hold
/// onto this one -- its rows grouped by table here. Read a table at a time, a
/// 28-table schema cost 117 statements and 90 ms on MySQL 8.4, and 1.3 s on
/// MariaDB 12.3. No two catalogs are joined on the server: see
/// `read_mysql_foreign_keys` and `read_mysql_checks`.
[[nodiscard]] SchemaSnapshot read_mysql(driver::Connection& c) {
    SchemaSnapshot snapshot;
    snapshot.dialect = c.dialect();

    // The schema read. Then whether table names are folded: asked rather than
    // assumed, as the default is 1 on Windows and macOS and 0 on Linux, so
    // whether `OrderLine` and `orderline` are one table is a property of the
    // host, not of the engine. And how this session reads a backslash in a
    // string literal, which is how the model's CHECKs are read when the run
    // sends them -- the session's mode, as a pool or the caller may have set
    // it, rather than the server's.
    {
        auto stmt = c.prepare(
            "SELECT DATABASE(), @@lower_case_table_names, @@SESSION.sql_mode");
        if (stmt->step()) {
            if (!stmt->is_null(0)) {
                snapshot.schema = stmt->get_string(0);
            }
            if (!stmt->is_null(1)) {
                snapshot.folds_table_names = stmt->get_int64(1) != 0;
            }
            if (!stmt->is_null(2)) {
                snapshot.backslash_escapes =
                    !sql_mode_says(stmt->get_string(2), "NO_BACKSLASH_ESCAPES");
            }
        }
    }

    // The table's own default collation travels with its name, because the
    // scaffolder needs to know which columns deviate from it and which merely
    // inherit it. So does its storage engine, which decides whether a foreign
    // key declared on it exists at all.
    struct Listed {
        std::string name;
        std::string collation;
        std::string engine;
        std::string type;
    };
    std::vector<Listed> listed;
    {
        // DATABASE() rather than a configured name: Schemata manages the
        // tables in the schema it is connected to, not the server.
        //
        // MariaDB lists a system-versioned table as 'SYSTEM VERSIONED' rather
        // than 'BASE TABLE', and it is a table. Left out, it was not there as
        // far as anything in the library could tell: a model declaring it
        // proposed a CREATE the server refuses, and the scaffolder passed over
        // it without a word. Views and MariaDB's sequences stay out.
        auto stmt = c.prepare("SELECT TABLE_NAME, TABLE_COLLATION, ENGINE, TABLE_TYPE "
                              "FROM information_schema.TABLES "
                              "WHERE TABLE_SCHEMA = DATABASE() "
                              "AND TABLE_TYPE IN ('BASE TABLE', 'SYSTEM VERSIONED') "
                              "ORDER BY TABLE_NAME");
        while (stmt->step()) {
            auto name = stmt->get_string(0);
            if (!is_internal(name, c.dialect())) {
                listed.push_back({std::move(name),
                                  stmt->is_null(1) ? std::string{} : stmt->get_string(1),
                                  stmt->is_null(2) ? std::string{} : stmt->get_string(2),
                                  stmt->is_null(3) ? std::string{} : stmt->get_string(3)});
            }
        }
    }

    snapshot.tables.reserve(listed.size());
    for (auto& entry : listed) {
        SnapshotTable table;
        table.name             = std::move(entry.name);
        table.collation        = std::move(entry.collation);
        table.engine           = std::move(entry.engine);
        table.system_versioned = upper(entry.type) == "SYSTEM VERSIONED";
        snapshot.tables.push_back(std::move(table));
    }
    if (snapshot.tables.empty()) {
        return snapshot;
    }

    TablesByName tables(snapshot.tables);
    read_mysql_columns(c, tables, snapshot.dialect);
    read_mysql_indexes(c, tables, snapshot.tables);
    read_mysql_foreign_keys(c, tables);
    read_mysql_checks(c, tables, snapshot.dialect);
    for (auto& table : snapshot.tables) {
        mark_constraint_backed_indexes(table);
    }
    read_mysql_inbound_keys(c, snapshot);
    return snapshot;
}

} // namespace

// ---------------------------------------------------------------------------

// Columns and indexes are found without regard to ASCII case, which is how
// all three engines compare their names. Matched byte for byte, a model
// spelling `name` as `Name` found no column, and the diff proposed adding one
// the engine refused as a duplicate on every run.

const SnapshotColumn* SnapshotTable::find_column(std::string_view wanted) const {
    const auto it =
        std::find_if(columns.begin(), columns.end(),
                     [&](const SnapshotColumn& c) { return same_identifier(c.name, wanted); });
    return it == columns.end() ? nullptr : &*it;
}

const SnapshotIndex* SnapshotTable::find_index(std::string_view wanted) const {
    const auto it =
        std::find_if(indexes.begin(), indexes.end(),
                     [&](const SnapshotIndex& i) { return same_identifier(i.name, wanted); });
    return it == indexes.end() ? nullptr : &*it;
}

const SnapshotForeignKey* SnapshotTable::find_foreign_key(std::string_view wanted) const {
    const auto it =
        std::find_if(foreign_keys.begin(), foreign_keys.end(),
                     [&](const SnapshotForeignKey& f) { return f.name == wanted; });
    return it == foreign_keys.end() ? nullptr : &*it;
}

bool SnapshotView::mentions(std::string_view identifier) const {
    return std::any_of(identifiers.begin(), identifiers.end(),
                       [&](const std::string& name) {
                           return same_identifier(name, identifier);
                       });
}

std::vector<const SnapshotColumn*> SnapshotTable::key_columns() const {
    std::vector<const SnapshotColumn*> keys;
    for (const auto& c : columns) {
        if (c.primary_key) {
            keys.push_back(&c);
        }
    }
    return keys;
}

bool SchemaSnapshot::same_table_name(std::string_view a, std::string_view b) const {
    if (!folds_table_names) {
        return a == b;
    }
    if (a.size() != b.size()) {
        return false;
    }
    // ASCII only, deliberately. That is what `lower_case_table_names` does:
    // the server lowercases on the way in without consulting a collation, so
    // matching it means doing the same and no more.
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

const SnapshotTable* SchemaSnapshot::find(std::string_view wanted) const {
    const auto it = std::find_if(tables.begin(), tables.end(), [&](const SnapshotTable& t) {
        return same_table_name(t.name, wanted);
    });
    return it == tables.end() ? nullptr : &*it;
}

ReferentialAction comparable_action(ReferentialAction action, Dialect dialect) {
    if (is_mysql_family(dialect) && action == ReferentialAction::restrict_) {
        // InnoDB implements RESTRICT and NO ACTION identically, and the two
        // servers report the same constraint under different names.
        return ReferentialAction::no_action;
    }
    return action;
}

std::string comparable_collation(std::string_view name, Dialect dialect) {
    auto folded = upper(name);

    // SQLite's default. A column declared without a COLLATE clause is BINARY,
    // so a model that says so and a database that does not mention it are the
    // same schema, and a differ that disagreed would propose a table rebuild
    // on every run.
    //
    // The MySQL family has a default too, but it belongs to the table rather
    // than to the engine, and a column that has one always reports it -- so
    // an empty name there means the column genuinely has none, which is true
    // of every column that is not a string.
    if (!is_mysql_family(dialect) && folded == "BINARY") {
        return {};
    }

    return folded;
}

ColumnType comparable_type(ColumnType type, Dialect dialect) {
    if (is_mysql_family(dialect)) {
        return type;  // MySQL distinguishes everything Schemata can express
    }

    // SQLite keeps affinities, not types. Every integer width and both
    // signednesses share one storage class, so folding them together is not
    // a loss of precision here -- it is the precision SQLite has. Comparing
    // any finer would report drift on a database that is exactly right.
    if (is_integer(type)) {
        return ColumnType::int64;
    }

    switch (type) {
        case ColumnType::boolean:
            return ColumnType::int64;
        case ColumnType::text:
        case ColumnType::timestamp:
        case ColumnType::date:
            return ColumnType::text;
        case ColumnType::real32:
        case ColumnType::real:
            return ColumnType::real;
        case ColumnType::decimal:
            // NUMERIC affinity, which is its own thing: SQLite stores an
            // integer where it can and a real otherwise. Kept distinct so a
            // DECIMAL column is not confused with a REAL one.
            return ColumnType::decimal;
        case ColumnType::blob:
            return ColumnType::blob;
        default:
            return type;
    }
}

ColumnType declared_column_type(const SnapshotColumn& column, Dialect dialect) {
    // The affinity is recomputed rather than trusted, so a snapshot whose
    // declared type did not produce its `type` -- one assembled by hand, with
    // the declaration left empty -- keeps the type it was given.
    if (is_mysql_family(dialect) || sqlite_affinity(column.declared_type) != column.type) {
        return column.type;
    }

    // SQLite's first four rules name the storage exactly. What falls past them
    // is the empty declaration, and NUMERIC -- the affinity SQLite gives
    // anything it does not recognise, which is where every date and boolean an
    // application declares ends up.
    if (column.type == ColumnType::blob) {
        return column.declared_type.empty() ? ColumnType::text : ColumnType::blob;
    }
    if (column.type != ColumnType::decimal) {
        return column.type;
    }

    // The name without its arguments or the space around it: `DECIMAL(10,2)`
    // is DECIMAL. Matched whole, so `TIMESTAMP WITH TIME ZONE` -- whose values
    // are not the text a timestamp reads -- stays text rather than failing
    // every read.
    auto name = upper(column.declared_type);
    name.erase(std::min(name.find('('), name.size()));
    while (!name.empty() && is_space(name.back())) {
        name.pop_back();
    }
    const auto first = name.find_first_not_of(" \t\r\n\f\v");
    name.erase(0, std::min(first, name.size()));

    if (name == "DATETIME" || name == "TIMESTAMP") {
        return ColumnType::timestamp;
    }
    if (name == "DATE") {
        return ColumnType::date;
    }
    if (name == "BOOLEAN" || name == "BOOL") {
        return ColumnType::boolean;
    }
    if (name == "DECIMAL" || name == "NUMERIC") {
        return ColumnType::decimal;
    }
    return ColumnType::text;
}

SchemaSnapshot read_schema(driver::Connection& connection, std::string_view schema) {
    const detail::TargetSchema target(connection, schema);
    return is_mysql_family(connection.dialect()) ? read_mysql(connection)
                                                 : read_sqlite(connection);
}

std::vector<std::string> list_tables(driver::Connection& connection, std::string_view schema) {
    const auto dialect = connection.dialect();
    if (!schema.empty()) {
        // Refused as `read_schema()` refuses it: on SQLite, or a name that
        // cannot be an identifier. Nothing is sent before.
        (void)detail::resolve_schema(dialect, schema, nullptr);
    }
    if (!is_mysql_family(dialect)) {
        return sqlite_table_names(connection);
    }

    std::vector<std::string> names;
    if (schema.empty()) {
        // The statement `read_mysql` lists the tables with, less what it
        // reads beside each name.
        auto stmt = connection.prepare("SELECT TABLE_NAME FROM information_schema.TABLES "
                                       "WHERE TABLE_SCHEMA = DATABASE() "
                                       "AND TABLE_TYPE IN ('BASE TABLE', 'SYSTEM VERSIONED') "
                                       "ORDER BY TABLE_NAME");
        while (stmt->step()) {
            auto name = stmt->get_string(0);
            if (!is_internal(name, dialect)) {
                names.push_back(std::move(name));
            }
        }
        return names;
    }

    // Bound, never spliced, and the session is left where it is. The first
    // row, with no table, says the schema is there at all, so a schema with
    // no tables and one the server has no schema by are told apart in the
    // one statement. information_schema may compare names under a collation
    // that ignores case whatever `lower_case_table_names` says, and on
    // MariaDB accents too, so each row's schema is held to the name as the
    // server finds a database: byte for byte where it keeps names as written,
    // and where it folds them, both lower-cased as the server folds a file
    // name -- by its own character set, not A-Z alone, so `x_Ö` finds `x_ö`
    // and `cafe` never finds `café`.
    auto stmt = connection.prepare(
        "SELECT NULL, SCHEMA_NAME, @@lower_case_table_names, "
        "LOWER(CONVERT(SCHEMA_NAME USING utf8mb3) COLLATE utf8mb3_general_ci), "
        "LOWER(CONVERT(? USING utf8mb3) COLLATE utf8mb3_general_ci) "
        "FROM information_schema.SCHEMATA WHERE SCHEMA_NAME = ? "
        "UNION ALL "
        "SELECT TABLE_NAME, TABLE_SCHEMA, @@lower_case_table_names, "
        "LOWER(CONVERT(TABLE_SCHEMA USING utf8mb3) COLLATE utf8mb3_general_ci), "
        "LOWER(CONVERT(? USING utf8mb3) COLLATE utf8mb3_general_ci) "
        "FROM information_schema.TABLES WHERE TABLE_SCHEMA = ? "
        "AND TABLE_TYPE IN ('BASE TABLE', 'SYSTEM VERSIONED') "
        "ORDER BY 1");
    for (int i = 0; i < 4; ++i) {
        stmt->bind(i, schema);
    }
    bool found = false;
    while (stmt->step()) {
        const bool folds = stmt->is_null(2) || stmt->get_int64(2) != 0;
        if (folds ? stmt->get_string(3) != stmt->get_string(4)
                  : stmt->get_string(1) != schema) {
            continue;
        }
        if (stmt->is_null(0)) {
            found = true;
            continue;
        }
        auto name = stmt->get_string(0);
        if (!is_internal(name, dialect)) {
            names.push_back(std::move(name));
        }
    }
    if (!found) {
        detail::refuse_missing_schema(detail::NamedSchema{std::string(schema), {}});
    }
    return names;
}

} // namespace schemata
