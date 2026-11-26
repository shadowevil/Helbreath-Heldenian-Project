#include "sql/check_expr.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "sql/tokens.h"

namespace schemata::detail {
namespace {

/// A literal's text in quotes, a quote inside it doubled, so that no two
/// literals -- nor a literal and what follows it -- spell the same.
[[nodiscard]] std::string quoted(std::string_view text) {
    std::string out;
    out += '\'';
    for (const char c : text) {
        out += c;
        if (c == '\'') {
            out += '\'';
        }
    }
    out += '\'';
    return out;
}

/// One token, as the canonical form spells it.
///
/// A quoted identifier and a bare one land in the same place, which is the
/// point: `"level"`, `` `level` `` and `level` are one column on every engine
/// here, and only the quotes say otherwise. A string literal keeps its case,
/// because a string literal is data.
[[nodiscard]] std::string spell(const SqlToken& token) {
    switch (token.kind) {
    case SqlToken::Kind::string:
        return quoted(token.text);
    case SqlToken::Kind::blob:
        return "X" + quoted(upper(token.text));
    case SqlToken::Kind::number:
        return token.text;
    case SqlToken::Kind::word:
    case SqlToken::Kind::identifier:
        return upper(token.text);
    case SqlToken::Kind::symbol:
        break;
    }
    // The spellings that mean the same thing. SQLite takes `==` and every
    // engine here takes `!=`, and a server hands back the other one.
    if (token.text == "==") {
        return "=";
    }
    if (token.text == "!=") {
        return "<>";
    }
    return token.text;
}

/// Whether this word before a string literal is `_binary`, the one
/// introducer that changes what the literal is.
[[nodiscard]] bool binary_introducer(const SqlToken& token) {
    return token.kind == SqlToken::Kind::word && upper(token.text) == "_BINARY";
}

/// Drop MySQL's charset introducers.
///
/// `CHECK (status IN ('a'))` comes back out of MySQL as
/// `` (`status` in (_utf8mb4'a')) ``. The introducer says which charset the
/// literal is in, which is a property of the server rather than of the rule,
/// and it is never in what the model wrote.
///
/// All but `_binary`, which makes the literal a byte string and the
/// comparison a byte comparison: `x <> _binary'a'` is another rule than
/// `x <> 'a'` on a case-insensitive column. Both servers keep it as written,
/// so the model's and the server's arrive at one spelling with it kept.
[[nodiscard]] std::vector<SqlToken> without_introducers(std::vector<SqlToken> tokens) {
    std::vector<SqlToken> out;
    out.reserve(tokens.size());
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const bool introducer = tokens[i].kind == SqlToken::Kind::word &&
                                tokens[i].text.size() > 1 && tokens[i].text.front() == '_' &&
                                !binary_introducer(tokens[i]) && i + 1 < tokens.size() &&
                                tokens[i + 1].kind == SqlToken::Kind::string;
        if (!introducer) {
            out.push_back(std::move(tokens[i]));
        }
    }
    return out;
}

/// Every token in order, separated by one space.
///
/// What an expression the parser could not take falls back to.
[[nodiscard]] std::string flat(const std::vector<SqlToken>& tokens) {
    std::string out;
    for (const auto& token : tokens) {
        if (!out.empty()) {
            out += ' ';
        }
        out += spell(token);
    }
    return out;
}

[[nodiscard]] bool is_comparison(std::string_view op) noexcept {
    return op == "=" || op == "<>" || op == "<" || op == "<=" || op == ">" || op == ">=";
}

/// The comparison that is true exactly where `op` is false, and NULL where it
/// is NULL: what `NOT (a > 5)` is, and how MySQL prints it (`a <= 5`).
[[nodiscard]] std::string_view inverse_comparison(std::string_view op) noexcept {
    if (op == "=") {
        return "<>";
    }
    if (op == "<>") {
        return "=";
    }
    if (op == "<") {
        return ">=";
    }
    if (op == ">=") {
        return "<";
    }
    if (op == ">") {
        return "<=";
    }
    return ">";  // "<="
}

/// One operator as the canonical form spells it, where the engines spell it
/// two ways: MySQL's `&&` is AND, and MariaDB prints `%` as `MOD` (which is
/// only read as an operator on the MySQL family).
[[nodiscard]] std::string_view canonical_operator(std::string_view op) noexcept {
    if (op == "&&") {
        return "AND";
    }
    if (op == "MOD") {
        return "%";
    }
    return op;
}

/// A function as the canonical form names it, where MariaDB prints a synonym
/// of the one written: `ucase` for `upper`, `lcase` for `lower`. MySQL family
/// only, and only for a name a call follows: a column may be called `lcase`.
[[nodiscard]] std::string canonical_function(std::string name) {
    if (name == "UCASE") {
        return "UPPER";
    }
    if (name == "LCASE") {
        return "LOWER";
    }
    return name;
}

/// Enough of SQL's expression grammar to re-parenthesise a CHECK.
///
/// Precedence climbing, one function per level, lowest first. It parses to a
/// string rather than to a tree because nothing here wants a tree: the only
/// question ever asked of a CHECK is whether two of them are the same rule,
/// and a canonical string answers that.
///
/// `||` sits at the concatenation level, which is what SQLite means by it and
/// not what stock MySQL does (there it is OR). Both sides of every comparison
/// go through this same parser, so the choice is at least consistent; a model
/// that writes `||` and means OR is not portable in the first place.
class Parser {
public:
    Parser(const std::vector<SqlToken>& tokens, bool mysql_family) noexcept
        : tokens_(tokens), mysql_(mysql_family) {}

    /// The canonical form, or nothing when this is not an expression it knows.
    [[nodiscard]] std::optional<std::string> run() {
        auto out = expression();
        if (!ok_ || !out || at_ != tokens_.size()) {
            return std::nullopt;
        }
        return out;
    }
    /// What a canonical form this parser produced is a conjunction of.
    ///
    /// Looked up by the text rather than carried beside it, because a grouped
    /// expression hands its inner text straight back out -- so `(a AND b)` and
    /// `a AND b` arrive here as the same string, which is the point.
    [[nodiscard]] std::vector<std::string> terms_of(const std::string& text) const {
        const auto found = conjunctions_.find(text);
        return found == conjunctions_.end() ? std::vector<std::string>{text} : found->second;
    }

private:
    using Rule = std::optional<std::string> (Parser::*)();

    const std::vector<SqlToken>& tokens_;

    /// Whether the functions and operators are the MySQL family's: there
    /// `MOD(a, b)` is `a % b`, and on SQLite it is `fmod`, another function.
    bool mysql_ = false;
    std::size_t                  at_ = 0;
    bool                         ok_ = true;

    /// Every AND this parser built, by its canonical text, with the terms
    /// it joins -- flattened, so a chain of three is three terms.
    std::map<std::string, std::vector<std::string>> conjunctions_;

    /// Every comparison and IS this parser built, by its canonical text: the
    /// operands and the operator, so that a NOT over one can be folded into
    /// it.
    struct Compared {
        std::string left;
        std::string op;
        std::string right;
    };
    std::map<std::string, Compared> compared_;

    [[nodiscard]] bool done() const noexcept { return at_ >= tokens_.size(); }

    [[nodiscard]] bool word(std::string_view keyword) const {
        return !done() && is_keyword(tokens_[at_], keyword);
    }

    [[nodiscard]] bool symbol(std::string_view text) const {
        return !done() && is_symbol(tokens_[at_], text);
    }

    bool take_word(std::string_view keyword) {
        const bool hit = word(keyword);
        at_ += hit ? 1 : 0;
        return hit;
    }

    bool take_symbol(std::string_view text) {
        const bool hit = symbol(text);
        at_ += hit ? 1 : 0;
        return hit;
    }

    /// Give up. Everything above unwinds and `normalise_check` falls back.
    std::optional<std::string> give_up() {
        ok_ = false;
        return std::nullopt;
    }

    [[nodiscard]] static std::string joined(std::string_view left, std::string_view op,
                                            std::string_view right) {
        std::string out = "(";
        out += left;
        out += ' ';
        out += op;
        out += ' ';
        out += right;
        out += ')';
        return out;
    }

    /// A comparison or an IS, remembered so that `negated` can fold a NOT
    /// over it.
    std::string compare(const std::string& left, std::string_view op,
                        const std::string& right) {
        auto out       = joined(left, op, right);
        compared_[out] = Compared{left, std::string(op), right};
        return out;
    }

    /// `NOT operand`. Over a comparison it is the inverse comparison, and over
    /// an IS the other IS: true, false and NULL exactly where the NOT is, and
    /// the shape MySQL prints it in. Anything else keeps its NOT.
    std::string negated(const std::string& operand) {
        if (const auto found = compared_.find(operand); found != compared_.end()) {
            const Compared parts = found->second;
            if (is_comparison(parts.op)) {
                return compare(parts.left, inverse_comparison(parts.op), parts.right);
            }
            if (parts.op == "IS" || parts.op == "IS NOT") {
                return compare(parts.left, parts.op == "IS" ? "IS NOT" : "IS", parts.right);
            }
        }
        return "(NOT " + operand + ")";
    }

    /// One left-associative level: `next`, separated by any of `operators`,
    /// each a keyword or a symbol.
    std::optional<std::string> binary(Rule next, std::vector<std::string_view> operators) {
        auto left = (this->*next)();
        if (!left) {
            return std::nullopt;
        }
        for (;;) {
            std::string_view found;
            for (const auto op : operators) {
                if (word(op) || symbol(op)) {
                    found = canonical_operator(op);
                    break;
                }
            }
            if (found.empty()) {
                return left;
            }
            ++at_;
            auto right = (this->*next)();
            if (!right) {
                return std::nullopt;
            }
            if (found == "AND") {
                auto terms = terms_of(*left);
                for (auto& term : terms_of(*right)) {
                    terms.push_back(std::move(term));
                }
                left                = joined(*left, found, *right);
                conjunctions_[*left] = std::move(terms);
                continue;
            }
            left = joined(*left, found, *right);
        }
    }

    std::optional<std::string> expression() { return binary(&Parser::exclusive_or, {"OR"}); }

    std::optional<std::string> exclusive_or() { return binary(&Parser::conjunction, {"XOR"}); }

    std::optional<std::string> conjunction() {
        return binary(&Parser::negation, {"AND", "&&"});
    }

    std::optional<std::string> negation() {
        if (take_word("NOT")) {
            auto operand = negation();
            if (!operand) {
                return std::nullopt;
            }
            return negated(*operand);
        }
        return comparison();
    }

    /// `IS`, `IN`, `BETWEEN`, `LIKE` and the six operators, each of the last
    /// four able to carry a NOT in front of it.
    std::optional<std::string> comparison() {
        auto left = bitwise_or();
        if (!left) {
            return std::nullopt;
        }

        for (;;) {
            if (!done() && tokens_[at_].kind == SqlToken::Kind::symbol &&
                is_comparison(spell(tokens_[at_]))) {
                const std::string op = spell(tokens_[at_++]);
                auto              right = bitwise_or();
                if (!right) {
                    return std::nullopt;
                }
                left = compare(*left, op, *right);
                continue;
            }

            if (take_word("IS")) {
                const bool negative = take_word("NOT");
                // `IS TRUE` is not `IS 1` -- on SQLite `2 IS TRUE` holds and
                // `2 IS 1` does not -- so a truth value after IS keeps its
                // name, where everywhere else it is the number it stands for.
                std::optional<std::string> right;
                if (word("TRUE") || word("FALSE") || word("UNKNOWN")) {
                    right = spell(tokens_[at_++]);
                } else {
                    right = bitwise_or();
                }
                if (!right) {
                    return std::nullopt;
                }
                left = compare(*left, negative ? "IS NOT" : "IS", *right);
                continue;
            }

            // A NOT here belongs to the operator after it, if there is one.
            const std::size_t before  = at_;
            const bool        negated = take_word("NOT");

            if (take_word("IN")) {
                auto list = value_list();
                if (!list) {
                    return std::nullopt;
                }
                left = joined(*left, "IN", *list);
                if (negated) {
                    left = "(NOT " + *left + ")";
                }
                continue;
            }

            if (take_word("BETWEEN")) {
                auto low = bitwise_or();
                if (!low) {
                    return std::nullopt;
                }
                if (!take_word("AND")) {
                    return give_up();
                }
                auto high = bitwise_or();
                if (!high) {
                    return std::nullopt;
                }
                std::string out = "(";
                out += *left;
                out += " BETWEEN ";
                out += *low;
                out += " AND ";
                out += *high;
                out += ')';
                left = negated ? "(NOT " + out + ")" : out;
                continue;
            }

            static constexpr std::string_view matchers[] = {"LIKE", "GLOB", "REGEXP", "MATCH"};
            std::string_view                  matcher;
            for (const auto candidate : matchers) {
                if (word(candidate)) {
                    matcher = candidate;
                    break;
                }
            }
            if (!matcher.empty()) {
                ++at_;
                auto right = bitwise_or();
                if (!right) {
                    return std::nullopt;
                }
                left = joined(*left, matcher, *right);
                if (negated) {
                    left = "(NOT " + *left + ")";
                }
                continue;
            }

            at_ = before;
            return left;
        }
    }

    std::optional<std::string> bitwise_or() { return binary(&Parser::bitwise_and, {"|"}); }

    std::optional<std::string> bitwise_and() { return binary(&Parser::shift, {"&"}); }

    std::optional<std::string> shift() { return binary(&Parser::additive, {"<<", ">>"}); }

    std::optional<std::string> additive() {
        return binary(&Parser::multiplicative, {"+", "-", "||"});
    }

    std::optional<std::string> multiplicative() {
        if (mysql_) {
            return binary(&Parser::unary, {"*", "/", "%", "MOD", "DIV"});
        }
        return binary(&Parser::unary, {"*", "/", "%"});
    }

    std::optional<std::string> unary() {
        static constexpr std::string_view prefixes[] = {"-", "+", "~"};
        for (const auto op : prefixes) {
            if (take_symbol(op)) {
                auto operand = unary();
                if (!operand) {
                    return std::nullopt;
                }
                std::string out = "(";
                out += op;
                out += *operand;
                out += ')';
                return out;
            }
        }
        return collated();
    }

    std::optional<std::string> collated() {
        auto operand = primary();
        if (!operand) {
            return std::nullopt;
        }
        while (take_word("COLLATE")) {
            if (done() || tokens_[at_].kind == SqlToken::Kind::symbol) {
                return give_up();
            }
            std::string out = "(";
            out += *operand;
            out += " COLLATE ";
            out += spell(tokens_[at_++]);
            out += ')';
            operand = out;
        }
        return operand;
    }

    /// `(a, b, c)` after IN, kept parenthesised because it is a list rather
    /// than a grouped expression.
    std::optional<std::string> value_list() {
        if (!take_symbol("(")) {
            return give_up();
        }
        std::string out = "(";
        for (bool first = true;; first = false) {
            if (!first && !take_symbol(",")) {
                break;
            }
            auto item = expression();
            if (!item) {
                return std::nullopt;
            }
            out += first ? "" : ", ";
            out += *item;
        }
        if (!take_symbol(")")) {
            return give_up();
        }
        out += ')';
        return out;
    }

    std::optional<std::string> primary() {
        if (done()) {
            return give_up();
        }

        // A grouped expression adds nothing: the canonical form parenthesises
        // every operator anyway, so the parentheses a server added and the
        // ones a person wrote both disappear here.
        if (take_symbol("(")) {
            auto inner = expression();
            if (!inner) {
                return std::nullopt;
            }
            if (!take_symbol(")")) {
                return give_up();
            }
            return inner;
        }

        const SqlToken& token = tokens_[at_];

        // `_binary'a'`, the one introducer kept: one operand.
        if (binary_introducer(token) && at_ + 1 < tokens_.size() &&
            tokens_[at_ + 1].kind == SqlToken::Kind::string) {
            at_ += 2;
            return upper(token.text) + spell(tokens_[at_ - 1]);
        }

        switch (token.kind) {
        case SqlToken::Kind::number:
        case SqlToken::Kind::string:
        case SqlToken::Kind::blob:
            ++at_;
            return spell(token);
        case SqlToken::Kind::identifier:
            ++at_;
            return qualified(spell(token));
        case SqlToken::Kind::symbol:
            return give_up();
        case SqlToken::Kind::word:
            break;
        }

        if (word("CASE")) {
            return case_expression();
        }

        // A subquery and a cast each have a shape of their own. Falling back
        // on them is cheaper than being subtly wrong about them.
        if (word("SELECT") || word("EXISTS") || word("CAST")) {
            return give_up();
        }

        // The truth values are the numbers they stand for on every engine
        // here, and MariaDB prints them so.
        if (word("TRUE") || word("FALSE")) {
            return std::string(is_keyword(tokens_[at_++], "TRUE") ? "1" : "0");
        }

        // A typed literal, `DATE '2020-01-01'`, which MySQL prints without the
        // space.
        if ((word("DATE") || word("TIME") || word("TIMESTAMP")) && at_ + 1 < tokens_.size() &&
            tokens_[at_ + 1].kind == SqlToken::Kind::string) {
            at_ += 2;
            return spell(tokens_[at_ - 2]) + " " + spell(tokens_[at_ - 1]);
        }

        ++at_;
        std::string name = spell(token);

        if (symbol("(")) {
            if (mysql_) {
                name = canonical_function(std::move(name));
            }
            auto arguments = call_arguments();
            if (!arguments) {
                return std::nullopt;
            }
            // The two MySQL prints as an operator: `MOD(a, 2)` is `a % 2`,
            // and `a REGEXP b` comes back `regexp_like(a, b)`.
            if (mysql_ && arguments->size() == 2 &&
                (name == "MOD" || name == "REGEXP_LIKE")) {
                return joined((*arguments)[0], name == "MOD" ? "%" : "REGEXP",
                              (*arguments)[1]);
            }
            std::string out = name + "(";
            for (std::size_t i = 0; i < arguments->size(); ++i) {
                out += i == 0 ? "" : ", ";
                out += (*arguments)[i];
            }
            return out + ')';
        }
        return qualified(name);
    }

    /// `CASE [operand] WHEN a THEN b ... [ELSE c] END`, every part an
    /// expression.
    std::optional<std::string> case_expression() {
        take_word("CASE");
        std::string out = "(CASE";
        if (!word("WHEN")) {
            auto operand = expression();
            if (!operand) {
                return std::nullopt;
            }
            out += " " + *operand;
        }
        bool any = false;
        while (take_word("WHEN")) {
            auto when = expression();
            if (!when) {
                return std::nullopt;
            }
            if (!take_word("THEN")) {
                return give_up();
            }
            auto then = expression();
            if (!then) {
                return std::nullopt;
            }
            out += " WHEN " + *when + " THEN " + *then;
            any = true;
        }
        if (!any) {
            return give_up();
        }
        if (take_word("ELSE")) {
            auto otherwise = expression();
            if (!otherwise) {
                return std::nullopt;
            }
            out += " ELSE " + *otherwise;
        }
        if (!take_word("END")) {
            return give_up();
        }
        return out + " END)";
    }

    /// `schema.table.column`, which a CHECK may name even though nothing
    /// Schemata writes does.
    std::optional<std::string> qualified(std::string name) {
        while (take_symbol(".")) {
            if (done() || (tokens_[at_].kind != SqlToken::Kind::word &&
                           tokens_[at_].kind != SqlToken::Kind::identifier)) {
                return give_up();
            }
            name += '.';
            name += spell(tokens_[at_++]);
        }
        return name;
    }

    /// A call's arguments, each in the canonical form.
    std::optional<std::vector<std::string>> call_arguments() {
        if (!take_symbol("(")) {
            (void)give_up();
            return std::nullopt;
        }
        std::vector<std::string> out;
        if (take_symbol(")")) {
            return out;
        }
        // `count(*)` is the one argument that is not an expression.
        if (take_symbol("*")) {
            if (!take_symbol(")")) {
                (void)give_up();
                return std::nullopt;
            }
            out.emplace_back("*");
            return out;
        }
        for (bool first = true;; first = false) {
            if (!first && !take_symbol(",")) {
                break;
            }
            auto item = expression();
            if (!item) {
                return std::nullopt;
            }
            out.push_back(std::move(*item));
        }
        if (!take_symbol(")")) {
            (void)give_up();
            return std::nullopt;
        }
        return out;
    }
};

} // namespace

std::string normalise_check(std::string_view expression, bool backslash_escapes,
                            bool mysql_family) {
    const auto tokens = without_introducers(tokenize(expression, backslash_escapes));
    if (tokens.empty()) {
        return {};
    }
    Parser     parser(tokens, mysql_family);
    const auto canonical = parser.run();
    return canonical ? *canonical : flat(tokens);
}

std::string mysql_check_clause(std::string_view clause) {
    std::string out;
    out.reserve(clause.size());
    for (std::size_t i = 0; i < clause.size(); ++i) {
        const char c = clause[i];
        if (c == '\'') {
            // A quote nothing escapes: this is the clause as written, not
            // the escaped form, and it is already what it says.
            return std::string(clause);
        }
        if (c == '\\' && i + 1 < clause.size()) {
            if (const auto meant = server_escape(clause[i + 1])) {
                out += *meant;
                ++i;
                continue;
            }
        }
        out += c;
    }
    return out;
}

std::vector<std::string> check_terms(std::string_view expression, bool backslash_escapes,
                                     bool mysql_family) {
    const auto tokens = without_introducers(tokenize(expression, backslash_escapes));
    if (tokens.empty()) {
        return {};
    }
    Parser     parser(tokens, mysql_family);
    const auto canonical = parser.run();
    if (!canonical) {
        return {flat(tokens)};
    }
    return parser.terms_of(*canonical);
}

} // namespace schemata::detail
