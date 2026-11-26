#include <schemata/query/join.h>

#include <limits>
#include <string>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>

#include "core/format.h"
#include "query/join_sql.h"

namespace schemata {

namespace detail {

void append_join_column(SqlFragment& out, bool& first, std::string_view qualifier,
                        std::string_view column, char side, std::size_t index,
                        Dialect dialect) {
    if (!first) {
        out.text += ", ";
    }
    first = false;
    out.text += qualifier;
    out.text += '.';
    out.text += quote_identifier(column, dialect);
    out.text += " AS ";
    out.text += quote_identifier(std::string(1, side) + std::to_string(index), dialect);
}

void append_join_from(SqlFragment& out, std::string_view left, JoinKind kind,
                      std::string_view right, const SqlFragment& on) {
    out.text += " FROM ";
    out.text += left;
    out.text += kind == JoinKind::left ? " LEFT JOIN " : " INNER JOIN ";
    out.text += right;
    out.text += " ON ";
    out.text += on.text;
    out.params.insert(out.params.end(), on.params.begin(), on.params.end());
}

} // namespace detail

JoinPlan::JoinPlan(const Model& model, const Table& left, const Table& right, Dialect dialect,
                   JoinKind kind)
    : model_(&model), left_(&left), right_(&right), dialect_(dialect), kind_(kind) {
    if (left.name == right.name) {
        // Both sides would be qualified by the same name, and every column
        // reference in the ON and the filter would be ambiguous.
        throw query_build_error(detail::format(
            "schemata: both sides of this join map the table '{}'; a self-join is not "
            "supported",
            left.name));
    }
    if (kind == JoinKind::left && right.key_columns().empty()) {
        // A missing right-hand row is recognised by a NULL in its key, which
        // a keyless table does not have.
        throw query_build_error(detail::format(
            "schemata: left_join() needs a primary key on '{}' to tell a missing row from "
            "a row of nulls, and it declares none",
            right.name));
    }
}

void JoinPlan::on(const Predicate& predicate) {
    on_ = on_ && predicate;
}

void JoinPlan::filter(const Predicate& predicate) {
    predicate_ = predicate_ && predicate;
}

void JoinPlan::order(Ordering term) {
    if (term.term.is_aggregate() || !term.term.member) {
        throw query_build_error(
            "schemata: a join orders by a member of either side; it is not grouped, so an "
            "aggregate has no group to range over");
    }
    (void)qualified(*term.term.member); // refuse a member of neither side here
    orderings_.push_back(std::move(term));
}

void JoinPlan::limit(std::int64_t rows) {
    limit_ = rows < 0 ? 0 : rows;
}

void JoinPlan::offset(std::int64_t rows) {
    offset_ = rows < 0 ? 0 : rows;
}

std::string JoinPlan::qualified(const MemberKey& member) const {
    const Table* scope = nullptr;
    if (member.entity == left_->entity) {
        scope = left_;
    } else if (member.entity == right_->entity) {
        scope = right_;
    }
    if (scope == nullptr) {
        const Table* owner = model_->find(member.entity);
        throw query_build_error(detail::format(
            "schemata: a join of '{}' and '{}' names a member of '{}', which is neither side",
            left_->name, right_->name, owner == nullptr ? std::string("an unregistered entity")
                                                        : owner->name));
    }
    const Column* column = scope->find_member(member);
    if (column == nullptr) {
        throw query_build_error(detail::format(
            "schemata: a join names a member of '{}' that describe() does not map",
            scope->name));
    }
    return quote_identifier(scope->name, dialect_) + "." + quote_identifier(column->name, dialect_);
}

ColumnResolver JoinPlan::resolver() const {
    return [this](const MemberKey& member) { return qualified(member); };
}

void JoinPlan::append_from(SqlFragment& out) const {
    if (on_.empty()) {
        // Without one this is a cross join, which is never what a call
        // spelled join() meant.
        throw query_build_error(detail::format(
            "schemata: the join of '{}' and '{}' has no ON condition; pass the column "
            "equality that relates them",
            left_->name, right_->name));
    }
    detail::append_join_from(out, quote_identifier(left_->name, dialect_), kind_,
                             quote_identifier(right_->name, dialect_),
                             emit_expr(*on_.node(), dialect_, resolver()));
}

void JoinPlan::append_where(SqlFragment& out) const {
    if (predicate_.empty()) {
        return;
    }
    const auto where = emit_expr(*predicate_.node(), dialect_, resolver());
    out.text += " WHERE ";
    out.text += where.text;
    out.params.insert(out.params.end(), where.params.begin(), where.params.end());
}

SqlFragment JoinPlan::select_sql() const {
    SqlFragment out;
    out.text = "SELECT ";

    // Aliased by side and position: unique whatever the two tables call
    // their columns, and never longer than an identifier may be.
    bool first = true;
    const auto list = [&](const Table& table, char side) {
        const auto qualifier = quote_identifier(table.name, dialect_);
        for (std::size_t i = 0; i < table.columns.size(); ++i) {
            detail::append_join_column(out, first, qualifier, table.columns[i].name, side, i,
                                       dialect_);
        }
    };
    list(*left_, 'l');
    list(*right_, 'r');

    append_from(out);
    append_where(out);

    if (!orderings_.empty()) {
        out.text += " ORDER BY ";
        for (std::size_t i = 0; i < orderings_.size(); ++i) {
            if (i != 0) {
                out.text += ", ";
            }
            out.text += qualified(*orderings_[i].term.member);
            out.text += orderings_[i].descending ? " DESC" : " ASC";
        }
    }

    if (limit_ || offset_) {
        // As QueryPlan pages: both bound, and a bare OFFSET given a limit
        // that will not be reached.
        out.text += " LIMIT ?";
        out.params.emplace_back(limit_.value_or(std::numeric_limits<std::int64_t>::max()));
        if (offset_) {
            out.text += " OFFSET ?";
            out.params.emplace_back(*offset_);
        }
    }
    return out;
}

SqlFragment JoinPlan::count_sql() const {
    SqlFragment out;
    out.text = "SELECT COUNT(*)";
    append_from(out);
    append_where(out);
    return out;
}

int JoinPlan::right_offset() const noexcept {
    return static_cast<int>(left_->columns.size());
}

bool JoinPlan::right_present(const driver::Statement& row) const {
    if (kind_ == JoinKind::inner) {
        return true;
    }
    const int at = right_offset();
    for (std::size_t i = 0; i < right_->columns.size(); ++i) {
        if (right_->columns[i].primary_key && row.is_null(at + static_cast<int>(i))) {
            return false;
        }
    }
    return true;
}

} // namespace schemata
