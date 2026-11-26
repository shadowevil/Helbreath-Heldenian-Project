#include <schemata/driver/driver.h>

#include <cstddef>
#include <initializer_list>
#include <string_view>

namespace schemata::driver {

namespace {

[[nodiscard]] constexpr bool is_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

[[nodiscard]] constexpr bool is_word(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '$';
}

[[nodiscard]] constexpr bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

/// ASCII only, on purpose: keywords are ASCII, and the host's locale has no
/// say in what a statement is.
[[nodiscard]] constexpr char upper(char c) noexcept {
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}

[[nodiscard]] bool is(std::string_view word, std::string_view keyword) noexcept {
    if (word.size() != keyword.size()) {
        return false;
    }
    for (std::size_t i = 0; i < word.size(); ++i) {
        if (upper(word[i]) != keyword[i]) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool is_any(std::string_view word, std::initializer_list<std::string_view> keywords) noexcept {
    for (const std::string_view keyword : keywords) {
        if (is(word, keyword)) {
            return true;
        }
    }
    return false;
}

/// Past whitespace and comments.
///
/// Into a MySQL executable comment rather than past it: `/*!40101 SET
/// autocommit=0 */` is not a comment to the server, it is the statement, so
/// its version number is skipped and its text read as the rest.
[[nodiscard]] std::size_t skip_filler(std::string_view sql, std::size_t at) noexcept {
    while (at < sql.size()) {
        const char c = sql[at];
        if (is_space(c)) {
            ++at;
        } else if (c == '#' || (c == '-' && at + 1 < sql.size() && sql[at + 1] == '-')) {
            const auto end = sql.find('\n', at);
            at             = end == std::string_view::npos ? sql.size() : end + 1;
        } else if (c == '/' && at + 1 < sql.size() && sql[at + 1] == '*') {
            if (sql.substr(at, 3) == "/*!" || sql.substr(at, 4) == "/*M!") {
                at += sql[at + 2] == '!' ? 3 : 4;
                while (at < sql.size() && is_digit(sql[at])) {
                    ++at;
                }
            } else {
                const auto end = sql.find("*/", at + 2);
                at             = end == std::string_view::npos ? sql.size() : end + 2;
            }
        } else if (c == '*' && at + 1 < sql.size() && sql[at + 1] == '/') {
            // The close of an executable comment read into above.
            at += 2;
        } else {
            break;
        }
    }
    return at;
}

/// The word starting at the next token, or empty when that token is not one.
[[nodiscard]] std::string_view next_word(std::string_view sql, std::size_t& at) noexcept {
    at               = skip_filler(sql, at);
    const auto start = at;
    while (at < sql.size() && is_word(sql[at])) {
        ++at;
    }
    return sql.substr(start, at - start);
}

/// Past a quoted string or identifier starting at `at`.
[[nodiscard]] std::size_t skip_quoted(std::string_view sql, std::size_t at) noexcept {
    const char quote = sql[at];
    for (++at; at < sql.size(); ++at) {
        if (sql[at] == '\\' && quote != '`') {
            ++at;  // the MySQL family's escape; SQLite has none, and loses nothing by it here
        } else if (sql[at] == quote) {
            if (at + 1 < sql.size() && sql[at + 1] == quote) {
                ++at;  // a doubled quote stands for itself
            } else {
                return at + 1;
            }
        }
    }
    return sql.size();
}

/// Whether a SET statement assigns this session's autocommit.
///
/// Every assignment in the list counts, not only the first, and a user
/// variable of the same name does not: `SET @autocommit = 0` sets nothing the
/// server acts on. Nor does a global one, which this session does not see
/// until it reconnects.
[[nodiscard]] bool sets_autocommit(std::string_view sql, std::size_t at) noexcept {
    std::string_view previous;
    while (at < sql.size()) {
        at = skip_filler(sql, at);
        if (at >= sql.size()) {
            break;
        }
        const char c = sql[at];
        if (c == '\'' || c == '"' || c == '`') {
            at       = skip_quoted(sql, at);
            previous = {};
            continue;
        }
        if (!is_word(c)) {
            ++at;
            continue;
        }
        const auto start = at;
        const auto word  = next_word(sql, at);
        if (is(word, "AUTOCOMMIT")) {
            const bool user_variable =
                start >= 1 && sql[start - 1] == '@' && (start < 2 || sql[start - 2] != '@');
            const bool global = is_any(previous, {"GLOBAL", "PERSIST", "PERSIST_ONLY"}) &&
                                (start >= 1 && (sql[start - 1] == '.' || is_space(sql[start - 1])));
            if (!user_variable && !global) {
                return true;
            }
        }
        previous = word;
    }
    return false;
}

} // namespace

StatementKind statement_kind(std::string_view sql) noexcept {
    std::size_t at    = 0;
    const auto  first = next_word(sql, at);

    if (is_any(first, {"SELECT", "INSERT", "UPDATE", "DELETE", "REPLACE", "WITH", "VALUES",
                       "TABLE", "DO"})) {
        return StatementKind::rows;
    }

    if (is_any(first, {"COMMIT", "XA", "END"})) {
        return StatementKind::transaction_control;
    }
    if (is(first, "ROLLBACK")) {
        // ROLLBACK TO a savepoint leaves the transaction open.
        auto next = next_word(sql, at);
        if (is_any(next, {"WORK", "TRANSACTION"})) {
            next = next_word(sql, at);
        }
        return is(next, "TO") ? StatementKind::other : StatementKind::transaction_control;
    }
    if (is(first, "BEGIN")) {
        // MariaDB's BEGIN NOT ATOMIC opens a compound statement, not a
        // transaction: a block of statements run where nobody can watch them.
        return is(next_word(sql, at), "NOT") ? StatementKind::routine
                                               : StatementKind::transaction_control;
    }
    if (is(first, "START")) {
        return is(next_word(sql, at), "TRANSACTION") ? StatementKind::transaction_control
                                                     : StatementKind::schema;
    }
    if (is(first, "SET")) {
        return sets_autocommit(sql, at) ? StatementKind::transaction_control
                                        : StatementKind::other;
    }

    if (is(first, "CALL")) {
        return StatementKind::routine;
    }

    // DDL, and the rest of what the MySQL family commits implicitly before it
    // runs: account management, table locks, table maintenance, replication.
    if (is_any(first, {"CREATE", "ALTER", "DROP", "RENAME", "TRUNCATE", "GRANT", "REVOKE",
                       "LOCK", "UNLOCK", "ANALYZE", "OPTIMIZE", "REPAIR", "CHECK", "CACHE",
                       "FLUSH", "RESET", "INSTALL", "UNINSTALL", "CHANGE", "STOP"})) {
        return StatementKind::schema;
    }
    return StatementKind::other;
}

bool switches_schema(std::string_view sql) noexcept {
    std::size_t at = 0;
    return is(next_word(sql, at), "USE");
}

bool changes_schema(std::string_view sql) noexcept {
    std::size_t at = 0;
    return is_any(next_word(sql, at), {"ALTER", "CREATE", "DROP", "RENAME", "TRUNCATE"});
}

bool is_select(std::string_view sql) noexcept {
    std::size_t at = 0;
    return is_any(next_word(sql, at), {"SELECT", "TABLE", "VALUES"});
}

bool is_update(std::string_view sql) noexcept {
    std::size_t at = 0;
    return is(next_word(sql, at), "UPDATE");
}

} // namespace schemata::driver
