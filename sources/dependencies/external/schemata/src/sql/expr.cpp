#include <schemata/sql/expr.h>

#include <format>

#include <schemata/core/error.h>

#include "core/format.h"

namespace schemata {
namespace {

/// SQL operator precedence, highest binds tightest.
///
/// Only the levels Schemata emits are represented. There is no arithmetic,
/// so every operator here is either left-associative or symmetric and the
/// simple "parenthesise a looser child" rule below is sufficient.
enum : int {
    prec_or         = 1,
    prec_and        = 2,
    prec_not        = 3,
    prec_comparison = 4,
    prec_leaf       = 5,
};

[[nodiscard]] int precedence(BinaryOp op) {
    switch (op) {
        case BinaryOp::or_:  return prec_or;
        case BinaryOp::and_: return prec_and;
        default:             return prec_comparison;
    }
}

[[nodiscard]] int precedence(const ExprNode& expr) {
    return std::visit(
        [](const auto& node) -> int {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, Binary>) {
                return precedence(node.op);
            } else if constexpr (std::is_same_v<T, Unary>) {
                return node.op == UnaryOp::not_ ? prec_not : prec_comparison;
            } else if constexpr (std::is_same_v<T, InList>) {
                return prec_comparison;
            } else {
                return prec_leaf;
            }
        },
        expr.node);
}

struct Emitter {
    Dialect               dialect;
    const ColumnResolver& resolve;
    SqlFragment           out;

    /// Emit `expr`, parenthesising it if it binds looser than its context.
    void emit(const ExprNode& expr, int context) {
        const bool wrap = precedence(expr) < context;
        if (wrap) {
            out.text += '(';
        }
        std::visit([this](const auto& node) { write(node); }, expr.node);
        if (wrap) {
            out.text += ')';
        }
    }

    void child(const ExprPtr& node, int context) {
        if (!node) {
            // A malformed tree is a defect in whatever built it, not
            // something to paper over with an empty string that would
            // produce syntactically valid but wrong SQL.
            throw schema_error("schemata: expression node is missing an operand");
        }
        emit(*node, context);
    }

    void write(const ColumnRef& node) { out.text += resolve(node.member); }

    void write(const Literal& node) {
        out.text += '?';
        out.params.push_back(node.value);
    }

    void write(const Binary& node) {
        const int context = precedence(node.op);
        child(node.lhs, context);
        out.text += ' ';
        out.text += to_string(node.op);
        out.text += ' ';
        child(node.rhs, context);
    }

    void write(const Unary& node) {
        if (node.op == UnaryOp::not_) {
            out.text += "NOT ";
            child(node.operand, prec_not);
            return;
        }
        child(node.operand, prec_comparison);
        out.text += ' ';
        out.text += to_string(node.op);
    }

    void write(const Aggregate& node) {
        if (!node.is_aggregate()) {
            // A select list holds bare columns and aggregates in one list, so
            // the bare case is emitted here rather than being a separate node
            // the caller has to choose between.
            if (!node.member) {
                throw schema_error("schemata: a column reference names no member");
            }
            out.text += resolve(*node.member);
            return;
        }

        out.text += to_string(node.op);
        out.text += '(';
        if (node.distinct) {
            out.text += "DISTINCT ";
        }
        if (node.member) {
            out.text += resolve(*node.member);
            if (node.op == AggregateOp::avg && is_mysql_family(dialect)) {
                // The MySQL family averages exact numbers as DECIMAL, rounded
                // to div_precision_increment's four places, so 1, 1 and 2
                // averaged to 1.3333 there and to 1.3333333333333333 on
                // SQLite. A double operand makes the average DOUBLE.
                // Multiplied rather than CAST(... AS DOUBLE), which MySQL
                // accepts only from 8.0.17, and by one, which keeps -0.0.
                out.text += " * 1E0";
            }
        } else if (node.op == AggregateOp::count) {
            out.text += '*';
        } else {
            // COUNT is the only aggregate with a starred form. Reaching this
            // means something built a SUM over no column at all.
            throw schema_error(detail::format(
                "schemata: {} names no column, and only COUNT has a starred form",
                to_string(node.op)));
        }
        out.text += ')';
    }

    void write(const Exists& node) {
        // The correlated equality goes first so a reader sees immediately
        // which relationship this is, and so the inner predicate -- the part
        // the caller wrote -- reads as the narrowing it is.
        out.text += node.negated ? "NOT EXISTS (SELECT 1 FROM " : "EXISTS (SELECT 1 FROM ";
        out.text += node.target_table;
        out.text += " WHERE ";
        out.text += node.inner_column;
        out.text += " = ";
        out.text += node.outer_column;
        if (!node.predicate_sql.empty()) {
            // Parenthesised unconditionally: the inner predicate was lowered
            // on its own, so nothing here knows whether its top operator
            // binds looser than the AND it is joined with, and an unbracketed
            // OR would quietly widen the match to every related row.
            out.text += " AND (";
            out.text += node.predicate_sql;
            out.text += ')';
            out.params.insert(out.params.end(), node.predicate_params.begin(),
                              node.predicate_params.end());
        }
        out.text += ')';
    }

    void write(const InList& node) {
        if (node.values.empty()) {
            // `IN ()` is a syntax error on both engines, so an empty set
            // becomes the constant the predicate actually means.
            out.text += node.negated ? "1 = 1" : "1 = 0";
            return;
        }

        child(node.operand, prec_comparison);
        out.text += node.negated ? " NOT IN (" : " IN (";
        for (std::size_t i = 0; i < node.values.size(); ++i) {
            if (i != 0) {
                out.text += ", ";
            }
            out.text += '?';
            out.params.push_back(node.values[i]);
        }
        out.text += ')';
    }
};

[[nodiscard]] Predicate combine(const Predicate& lhs, const Predicate& rhs, BinaryOp op) {
    // An absent side is the identity rather than an error, so a filter built
    // up in a loop needs no special case for the first iteration.
    if (lhs.empty()) {
        return rhs;
    }
    if (rhs.empty()) {
        return lhs;
    }
    return Predicate(detail::make(ExprNode{Binary{op, lhs.node(), rhs.node()}}));
}

} // namespace

std::string_view to_string(BinaryOp op) noexcept {
    switch (op) {
        case BinaryOp::eq:   return "=";
        case BinaryOp::ne:   return "<>";
        case BinaryOp::lt:   return "<";
        case BinaryOp::le:   return "<=";
        case BinaryOp::gt:   return ">";
        case BinaryOp::ge:   return ">=";
        case BinaryOp::like: return "LIKE";
        case BinaryOp::and_: return "AND";
        case BinaryOp::or_:  return "OR";
    }
    return "?";
}

std::string_view to_string(UnaryOp op) noexcept {
    switch (op) {
        case UnaryOp::not_:        return "NOT";
        case UnaryOp::is_null:     return "IS NULL";
        case UnaryOp::is_not_null: return "IS NOT NULL";
    }
    return "?";
}

std::string_view to_string(AggregateOp op) noexcept {
    switch (op) {
        case AggregateOp::none:  return "";
        case AggregateOp::count: return "COUNT";
        case AggregateOp::sum:   return "SUM";
        case AggregateOp::avg:   return "AVG";
        case AggregateOp::min:   return "MIN";
        case AggregateOp::max:   return "MAX";
    }
    return "?";
}

namespace detail {
namespace {

/// Four digits of year, and the dash after them.
///
/// Asked apart from parsing, because the parser reads the year with
/// from_chars and so accepts a sign. A year before 0000 renders as "-001",
/// which reads back on SQLite and sorts there before every real date; both
/// servers refuse it, so it is refused on all three.
[[nodiscard]] bool has_four_digit_year(std::string_view text) noexcept {
    if (text.size() < 5 || text[4] != '-') {
        return false;
    }
    for (std::size_t i = 0; i < 4; ++i) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
    }
    return true;
}

} // namespace

bool reads_back_as_calendar(const Value& value, ColumnType type) {
    if (!std::holds_alternative<std::string>(value.storage())) {
        return true;
    }
    const std::string& text = value.as_text();
    if (!has_four_digit_year(text)) {
        return false;
    }
    try {
        if (type == ColumnType::date) {
            (void)parse_date(text);
        } else {
            (void)parse_timestamp(text);
        }
    } catch (const conversion_error&) {
        return false;
    }
    return true;
}

void refuse_unreadable_calendar(const Value& value, ColumnType type, std::string_view subject) {
    const std::string_view text = std::holds_alternative<std::string>(value.storage())
                                      ? std::string_view{value.as_text()}
                                      : std::string_view{};

    if (type == ColumnType::date && text.starts_with("0000-00-00")) {
        throw query_build_error(detail::format(
            "schemata: {} the date 0000-00-00, which is not a calendar date and cannot be read "
            "back as one: MySQL refuses it, and MariaDB and SQLite keep it and then fail every "
            "read of the row. It is what a schemata::date holds when nothing set it -- "
            "value-initialised, its year, month and day are all zero. Give the member a value, "
            "or make it std::optional<schemata::date> and leave it empty.",
            subject));
    }
    if (!has_four_digit_year(text)) {
        throw query_build_error(detail::format(
            "schemata: {} '{}', whose year is outside 0000 to 9999. The stored form has four "
            "digits for the year, so MySQL and MariaDB refuse it, and SQLite keeps text that "
            "neither reads back nor sorts as a date.",
            subject, text));
    }
    throw query_build_error(detail::format(
        "schemata: {} '{}', which is not a calendar date and cannot be read back as one: "
        "MySQL and MariaDB refuse it, and SQLite keeps it and then fails every read of the "
        "row. year_month_day::ok() says whether a date is a real one.",
        subject, text));
}

} // namespace detail

SqlFragment emit_expr(const ExprNode& expr, Dialect dialect, const ColumnResolver& resolve) {
    Emitter emitter{dialect, resolve, {}};
    emitter.emit(expr, prec_or);
    return std::move(emitter.out);
}

Predicate operator&&(const Predicate& lhs, const Predicate& rhs) {
    return combine(lhs, rhs, BinaryOp::and_);
}

Predicate operator||(const Predicate& lhs, const Predicate& rhs) {
    return combine(lhs, rhs, BinaryOp::or_);
}

Predicate operator!(const Predicate& operand) {
    if (operand.empty()) {
        return operand;
    }
    return Predicate(detail::make(ExprNode{Unary{UnaryOp::not_, operand.node()}}));
}

} // namespace schemata
