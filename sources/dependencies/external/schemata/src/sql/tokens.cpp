#include "sql/tokens.h"

#include <algorithm>

namespace schemata::detail {
namespace {

[[nodiscard]] constexpr bool is_word_start(char c) noexcept {
    // Any byte past ASCII as well: SQLite takes UTF-8 in a bare identifier.
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
}

[[nodiscard]] constexpr bool is_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

} // namespace

std::string upper(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'a' && c <= 'z') {
            c = static_cast<char>(c - 'a' + 'A');
        }
    }
    return out;
}

std::optional<char> server_escape(char next) noexcept {
    switch (next) {
        case 'n': return '\n';
        case 'r': return '\r';
        case '0': return '\0';
        case '\\':
        case '\'': return next;
        default: return std::nullopt;
    }
}

namespace {

/// What MySQL's lexer reads a backslash and `next` as, inside a string
/// literal. `\%` and `\_` keep their backslash, so that LIKE sees an escaped
/// wildcard; any other character stands for itself.
[[nodiscard]] std::string lexer_escape(char next) {
    switch (next) {
        case '0': return std::string(1, '\0');
        case 'b': return "\b";
        case 'n': return "\n";
        case 'r': return "\r";
        case 't': return "\t";
        case 'Z': return "\x1A";
        case '%': return "\\%";
        case '_': return "\\_";
        default: return std::string(1, next);
    }
}

} // namespace

std::vector<SqlToken> tokenize(std::string_view sql, bool backslash_escapes) {
    std::vector<SqlToken> tokens;

    std::size_t i = 0;
    while (i < sql.size()) {
        const char c = sql[i];

        if (is_space(c)) {
            ++i;
            continue;
        }

        // Comments are no part of the statement, and SQLite keeps them. An
        // unterminated block comment is accepted at the end of one.
        if (c == '-' && i + 1 < sql.size() && sql[i + 1] == '-') {
            while (i < sql.size() && sql[i] != '\n') {
                ++i;
            }
            continue;
        }
        if (c == '/' && i + 1 < sql.size() && sql[i + 1] == '*') {
            i += 2;
            while (i + 1 < sql.size() && !(sql[i] == '*' && sql[i + 1] == '/')) {
                ++i;
            }
            i = i + 1 < sql.size() ? i + 2 : sql.size();
            continue;
        }

        SqlToken token;
        token.begin = i;

        if (c == '\'' || c == '"' || c == '`' || c == '[') {
            // A doubled delimiter is one character of the content. `[` has no
            // doubled form.
            const char close = c == '[' ? ']' : c;
            token.kind       = c == '\'' ? SqlToken::Kind::string : SqlToken::Kind::identifier;
            ++i;
            while (i < sql.size()) {
                if (backslash_escapes && c == '\'' && sql[i] == '\\' && i + 1 < sql.size()) {
                    token.text += lexer_escape(sql[i + 1]);
                    i += 2;
                    continue;
                }
                if (sql[i] == close) {
                    if (close != ']' && i + 1 < sql.size() && sql[i + 1] == close) {
                        token.text += close;
                        i += 2;
                        continue;
                    }
                    ++i;
                    break;
                }
                token.text += sql[i];
                ++i;
            }
        } else if ((c == 'x' || c == 'X') && i + 1 < sql.size() && sql[i + 1] == '\'') {
            token.kind = SqlToken::Kind::blob;
            i += 2;
            while (i < sql.size() && sql[i] != '\'') {
                token.text += sql[i];
                ++i;
            }
            i = std::min(i + 1, sql.size());
        } else if (is_word_start(c)) {
            token.kind = SqlToken::Kind::word;
            while (i < sql.size() && (is_word_start(sql[i]) || is_digit(sql[i]) || sql[i] == '$')) {
                token.text += sql[i];
                ++i;
            }
        } else if (is_digit(c) || (c == '.' && i + 1 < sql.size() && is_digit(sql[i + 1]))) {
            token.kind = SqlToken::Kind::number;
            while (i < sql.size()) {
                const char d = sql[i];
                const bool exponent_sign =
                    (d == '+' || d == '-') && (sql[i - 1] == 'e' || sql[i - 1] == 'E');
                if (!is_word_start(d) && !is_digit(d) && d != '.' && !exponent_sign) {
                    break;
                }
                token.text += d;
                ++i;
            }
        } else {
            token.kind = SqlToken::Kind::symbol;
            token.text = std::string(1, c);
            ++i;
            static constexpr std::string_view pairs[] = {">=", "<=", "<>", "!=", "==",
                                                         "||", "&&", "<<", ">>", "->"};
            for (const auto pair : pairs) {
                if (sql.substr(token.begin, 2) == pair) {
                    token.text = std::string(pair);
                    i          = token.begin + 2;
                    break;
                }
            }
        }

        token.end = i;
        tokens.push_back(std::move(token));
    }
    return tokens;
}

bool is_keyword(const SqlToken& token, std::string_view keyword) {
    return token.kind == SqlToken::Kind::word && upper(token.text) == keyword;
}

bool is_symbol(const SqlToken& token, std::string_view symbol) {
    return token.kind == SqlToken::Kind::symbol && token.text == symbol;
}

std::size_t closing(const std::vector<SqlToken>& tokens, std::size_t open) {
    std::size_t depth = 0;
    for (std::size_t i = open; i < tokens.size(); ++i) {
        if (is_symbol(tokens[i], "(")) {
            ++depth;
        } else if (is_symbol(tokens[i], ")") && depth > 0 && --depth == 0) {
            return i;
        }
    }
    return tokens.size();
}

} // namespace schemata::detail
