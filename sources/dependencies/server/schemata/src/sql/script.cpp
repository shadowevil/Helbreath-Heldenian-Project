#include <schemata/sql/script.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>

#include <schemata/core/error.h>

#include "core/format.h"
#include "sql/tokens.h"

namespace schemata {
namespace {

[[nodiscard]] constexpr bool is_word_char(char c) noexcept {
    // Any byte past ASCII as well, as in the tokeniser: both engines take
    // UTF-8 in a bare identifier.
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80;
}

[[nodiscard]] std::size_t line_of(std::string_view text, std::size_t at) {
    return 1 + static_cast<std::size_t>(
                   std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
}

[[noreturn]] void unterminated(std::string_view script, std::size_t at, std::string_view what) {
    throw query_build_error(detail::format(
        "schemata: the script leaves {} open, from line {} to its end; splitting it could "
        "only guess where the statement stops",
        what, line_of(script, at)));
}

/// Past a quoted run whose opening character is at `at`.
///
/// A doubled closing character is one character of the content, on every
/// engine and for every kind of quote but SQLite's `[...]`, which has none.
[[nodiscard]] std::size_t skip_quoted(std::string_view script, std::size_t at, char close,
                                      bool backslash, std::string_view what) {
    const auto open = at;
    for (++at; at < script.size(); ++at) {
        if (backslash && script[at] == '\\') {
            ++at;
            continue;
        }
        if (script[at] == close) {
            if (close != ']' && at + 1 < script.size() && script[at + 1] == close) {
                ++at;
                continue;
            }
            return at + 1;
        }
    }
    unterminated(script, open, what);
}

/// Where a SQLite `CREATE TRIGGER` stands, so its body's semicolons are not
/// taken for the end of it.
///
/// The body runs from BEGIN to the END that closes it. A CASE inside the body
/// closes with an END of its own, so those are counted off; one in a WHEN
/// clause, before BEGIN, is never mistaken for the body's because nothing
/// before BEGIN is looked at.
class TriggerBody {
public:
    void word(std::string_view text) {
        const auto keyword = detail::upper(text);
        if (leading_ < leading_words_.size()) {
            leading_words_[leading_++] = keyword;
            const auto& w = leading_words_;
            trigger_ = w[0] == "CREATE" &&
                       (w[1] == "TRIGGER" ||
                        ((w[1] == "TEMP" || w[1] == "TEMPORARY") && w[2] == "TRIGGER"));
            return;
        }
        if (!trigger_ || closed_) {
            return;
        }
        if (!open_) {
            open_ = keyword == "BEGIN";
            return;
        }
        if (keyword == "CASE") {
            ++cases_;
        } else if (keyword == "END") {
            if (cases_ > 0) {
                --cases_;
            } else {
                closed_ = true;
            }
        }
    }

    /// Whether a semicolon here is inside the body rather than the end of the
    /// statement.
    [[nodiscard]] bool holds_open() const noexcept { return trigger_ && !closed_; }

private:
    std::array<std::string, 3> leading_words_{};
    std::size_t                leading_ = 0;
    bool                       trigger_ = false;
    bool                       open_    = false;
    bool                       closed_  = false;
    int                        cases_   = 0;
};

/// The MySQL client's `DELIMITER` directive at `at`, if one is there: the new
/// terminator and where the line after it starts.
struct Directive {
    std::string delimiter;
    std::size_t next = 0;
};

[[nodiscard]] bool directive_at(std::string_view script, std::size_t at, Directive& out) {
    constexpr std::string_view keyword = "DELIMITER";
    if (script.size() - at <= keyword.size() ||
        detail::upper(script.substr(at, keyword.size())) != keyword) {
        return false;
    }
    std::size_t i = at + keyword.size();
    if (script[i] != ' ' && script[i] != '\t') {
        return false;
    }
    while (i < script.size() && (script[i] == ' ' || script[i] == '\t')) {
        ++i;
    }
    const auto begin = i;
    while (i < script.size() && !detail::is_space(script[i])) {
        ++i;
    }
    if (i == begin) {
        throw query_build_error(detail::format(
            "schemata: DELIMITER on line {} names no terminator", line_of(script, at)));
    }
    out.delimiter = std::string(script.substr(begin, i - begin));
    while (i < script.size() && script[i] != '\n') {
        ++i;
    }
    out.next = i;
    return true;
}

[[nodiscard]] std::string_view trimmed(std::string_view text) {
    while (!text.empty() && detail::is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && detail::is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

} // namespace

std::vector<std::string> split_script(std::string_view script, Dialect dialect) {
    const bool mysql = is_mysql_family(dialect);

    std::vector<std::string> statements;
    std::string              delimiter = ";";

    std::size_t start   = 0;      // where the statement being read began
    bool        code    = false;  // whether it holds anything but comments
    TriggerBody trigger;

    const auto finish = [&](std::size_t end, std::size_t next) {
        if (code) {
            statements.emplace_back(trimmed(script.substr(start, end - start)));
        }
        start   = next;
        code    = false;
        trigger = TriggerBody{};
    };

    std::size_t i = 0;
    while (i < script.size()) {
        const char c = script[i];

        if (mysql && !code) {
            Directive directive;
            if (directive_at(script, i, directive)) {
                delimiter = std::move(directive.delimiter);
                i         = directive.next;
                start     = i;
                continue;
            }
        }

        if (script.compare(i, delimiter.size(), delimiter) == 0 && !trigger.holds_open()) {
            finish(i, i + delimiter.size());
            i += delimiter.size();
            continue;
        }

        if (detail::is_space(c)) {
            ++i;
            continue;
        }

        const bool pair_dash  = c == '-' && i + 1 < script.size() && script[i + 1] == '-';
        const bool block_open = c == '/' && i + 1 < script.size() && script[i + 1] == '*';

        if ((mysql && c == '#') ||
            (pair_dash && (!mysql || i + 2 >= script.size() ||
                           static_cast<unsigned char>(script[i + 2]) <= ' '))) {
            while (i < script.size() && script[i] != '\n') {
                ++i;
            }
            continue;
        }
        if (block_open) {
            const bool executable =
                mysql && (script.substr(i, 3) == "/*!" || script.substr(i, 4) == "/*M!");
            const auto close = script.find("*/", i + 2);
            if (close == std::string_view::npos) {
                unterminated(script, i, "a comment");
            }
            code = code || executable;
            i    = close + 2;
            continue;
        }

        code = true;
        if (c == '\'') {
            i = skip_quoted(script, i, '\'', mysql, "a string literal");
        } else if (c == '"') {
            i = skip_quoted(script, i, '"', mysql,
                            mysql ? "a string literal" : "a quoted identifier");
        } else if (c == '`') {
            i = skip_quoted(script, i, '`', false, "a quoted identifier");
        } else if (c == '[' && !mysql) {
            i = skip_quoted(script, i, ']', false, "a bracketed identifier");
        } else if (is_word_char(c)) {
            // Stopping at the terminator, as the client does: `END$$` is the
            // word END and then the terminator, though `$` can be part of a
            // word.
            const auto begin = i;
            while (i < script.size() && is_word_char(script[i]) &&
                   script.compare(i, delimiter.size(), delimiter) != 0) {
                ++i;
            }
            if (!mysql) {
                trigger.word(script.substr(begin, i - begin));
            }
        } else {
            ++i;
        }
    }
    if (code && trigger.holds_open()) {
        // Every semicolon after it was held for a body that never closed, so
        // the rest of the script would come back as one statement.
        unterminated(script, start, "a CREATE TRIGGER body without its END");
    }
    finish(script.size(), script.size());

    return statements;
}

} // namespace schemata
