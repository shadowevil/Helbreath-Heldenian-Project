#pragma once

// Internal. Not installed and not part of the public interface.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace schemata::detail {

/// Uppercase the ASCII letters and nothing else.
///
/// Deliberately not std::toupper, which follows the host program's global C
/// locale -- something a library has no control over. Under tr_TR on glibc
/// it leaves 'i' alone, so a SQLite column declared `int` would stop
/// matching "INT", fall through the affinity rules to NUMERIC, and produce a
/// destructive rebuild proposal for a database that is perfectly correct.
/// Every keyword compared here is ASCII, so nothing else is wanted.
[[nodiscard]] std::string upper(std::string_view text);

/// ASCII whitespace, for the same locale reason as `upper`.
[[nodiscard]] constexpr bool is_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

/// One token of a statement an engine stored.
///
/// `pragma_table_info` reports a column's name, declared type, nullability,
/// default and key position, and nothing more. Everything else a table says --
/// a CHECK, DEFERRABLE, AUTOINCREMENT, WITHOUT ROWID -- is only in the
/// `CREATE TABLE` text SQLite keeps verbatim, so that text is read. As tokens,
/// not searched: the search for the library's own CHECK built its needle from
/// the raw column name, which the statement quotes, and ran over string
/// literals, which can say anything. Here a literal is one token whatever it
/// holds, a quoted identifier arrives unquoted, and comments are gone.
///
/// The three engines' quoting is all accepted -- `"a"`, `` `a` `` and `[a]` --
/// so the same tokeniser reads a CHECK expression back off a server as reads
/// one out of a SQLite `CREATE TABLE`.
struct SqlToken {
    enum class Kind {
        word,        ///< a keyword or a bare identifier
        identifier,  ///< a quoted identifier, its quotes removed
        string,      ///< a string literal, its quotes removed
        blob,        ///< a blob literal, `x'...'`
        number,
        symbol,      ///< punctuation or an operator
    };

    Kind        kind = Kind::symbol;
    std::string text;

    /// Where the token lies in the statement, so that a clause can be quoted
    /// back exactly as it was written.
    std::size_t begin = 0;
    std::size_t end   = 0;
};

/// Split a statement into tokens.
///
/// `backslash_escapes` reads a string literal the way MySQL and MariaDB read
/// one by default: a backslash escapes the character after it, as the
/// server's lexer takes it -- `\'` a quote, `\\` a backslash, `\n` a newline,
/// `\0` a NUL, and so on. Off, it is an ordinary character, as it is on
/// SQLite and in standard SQL. A doubled quote is one quote either way.
[[nodiscard]] std::vector<SqlToken> tokenize(std::string_view sql,
                                             bool             backslash_escapes = false);

/// What a server means by a backslash followed by `next`, where it escapes a
/// character in the text it reports back about its own schema: in an ENUM's
/// COLUMN_TYPE, and around the whole of MySQL's CHECK_CLAUSE.
///
/// Narrower than the lexer's escapes on purpose, and measured on both servers
/// rather than taken from a list of SQL escapes: a backslash and a quote come
/// back escaped, and newline, carriage return and NUL as two-character
/// escapes. Everything else is written as the byte itself -- tab, backspace
/// and ctrl-Z included -- so `\b` there is a backslash and a `b`, never a
/// backspace. Nothing for any other `next`: that backslash is itself.
[[nodiscard]] std::optional<char> server_escape(char next) noexcept;

[[nodiscard]] bool is_keyword(const SqlToken& token, std::string_view keyword);
[[nodiscard]] bool is_symbol(const SqlToken& token, std::string_view symbol);

/// The token closing the parenthesis at `open`, or the end when nothing does.
[[nodiscard]] std::size_t closing(const std::vector<SqlToken>& tokens, std::size_t open);

} // namespace schemata::detail
