#include <schemata/query/plan.h>

#include <algorithm>
#include <format>
#include <limits>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>

#include "core/format.h"

namespace schemata {
QueryPlan::QueryPlan(const Model& model, const Table& table, Dialect dialect)
    : model_(&model), table_(&table), dialect_(dialect) {}

void QueryPlan::filter(const Predicate& predicate) {
    predicate_ = predicate_ && predicate;
}

void QueryPlan::having(const Predicate& predicate) {
    having_ = having_ && predicate;
}

void QueryPlan::order(Ordering term) {
    orderings_.push_back(std::move(term));
}

void QueryPlan::project(Aggregate item) {
    projection_.push_back(std::move(item));
}

void QueryPlan::group(MemberKey member) {
    groups_.push_back(member);
}

void QueryPlan::limit(std::int64_t rows) {
    limit_ = rows < 0 ? 0 : rows;
}

void QueryPlan::offset(std::int64_t rows) {
    offset_ = rows < 0 ? 0 : rows;
}

const Column& QueryPlan::column_in(const Table& scope, const MemberKey& member) const {
    // Search the whole model rather than just the scope table, so that a
    // predicate naming a member of a different entity gets a message saying
    // which entity it belongs to instead of a bare "not found".
    const Table* owner = model_->find(member.entity);
    if (owner == nullptr) {
        throw query_build_error(
            "schemata: a predicate names an entity that is not registered in the model");
    }
    const Column* column = owner->find_member(member);
    if (column == nullptr) {
        throw query_build_error(detail::format(
            "schemata: a predicate names a member of '{}' that describe() does not map",
            owner->name));
    }
    if (owner != &scope) {
        throw query_build_error(detail::format(
            "schemata: a predicate names '{}.{}', but the query is over '{}'; "
            "only columns of the queried entity can be filtered on",
            owner->name, column->name, scope.name));
    }
    return *column;
}

const Column& QueryPlan::column_for(const MemberKey& member) const {
    return column_in(*table_, member);
}

std::string QueryPlan::qualified_in(const Table& scope, const MemberKey& member) const {
    const Column& column = column_in(scope, member);
    return quote_identifier(scope.name, dialect_) + "." + quote_identifier(column.name, dialect_);
}

std::string QueryPlan::qualified(const MemberKey& member) const {
    return qualified_in(*table_, member);
}

ColumnResolver QueryPlan::resolver_for(const Table& scope) const {
    return [this, &scope](const MemberKey& member) { return qualified_in(scope, member); };
}

ColumnResolver QueryPlan::resolver() const {
    return resolver_for(*table_);
}

Predicate QueryPlan::related(const MemberKey& navigation, const Predicate& inner,
                             bool negated) const {
    const Navigation* nav = table_->find_navigation(navigation);
    if (nav == nullptr) {
        throw query_build_error(detail::format(
            "schemata: where_any() names a member of '{}' that describe() does not declare "
            "as a navigation; add has_many() or has_one() for it",
            table_->name));
    }

    const Table* target = model_->find(nav->target);
    if (target == nullptr) {
        throw query_build_error(detail::format(
            "schemata: '{}.{}' points at an entity that is not registered in the model; "
            "call add<T>() for it",
            table_->name, nav->name));
    }

    // Which side holds the key decides which way the correlation runs. A
    // collection means the foreign key is a column of the target; a reference
    // means it is a column of this table. The `ForeignKey` the model resolved
    // is the authority on what it points at, so the other side is read from
    // there rather than assumed to be the primary key.
    const Table& fk_side  = nav->collection ? *target : *table_;
    const Table& ref_side = nav->collection ? *table_ : *target;

    const Column* fk_column = fk_side.find_member(nav->foreign_key);
    if (fk_column == nullptr) {
        throw query_build_error(detail::format(
            "schemata: '{}.{}' names a foreign key that '{}' does not map",
            table_->name, nav->name, fk_side.name));
    }

    std::string referenced;
    for (const ForeignKey& key : fk_side.foreign_keys) {
        if (key.columns.size() == 1 && key.columns.front() == fk_column->name &&
            key.referenced_schema.empty() && key.referenced_table == ref_side.name &&
            key.referenced_columns.size() == 1) {
            referenced = key.referenced_columns.front();
            break;
        }
    }
    if (referenced.empty()) {
        // No declared foreign key matched, which happens for a navigation
        // declared without one. The primary key is what such a navigation
        // means, and a composite key cannot be one column -- which the model
        // already refuses to relate to, so this is the message for a table
        // assembled some other way.
        const auto keys = ref_side.key_columns();
        if (keys.size() != 1) {
            throw query_build_error(detail::format(
                "schemata: '{}.{}' cannot be filtered on because '{}' has {} key column(s) "
                "and the correlation needs exactly one",
                table_->name, nav->name, ref_side.name, keys.size()));
        }
        referenced = keys.front()->name;
    }

    Exists node;
    node.target_table = quote_identifier(target->name, dialect_);
    node.negated      = negated;

    const std::string fk_sql = quote_identifier(fk_side.name, dialect_) + "." +
                               quote_identifier(fk_column->name, dialect_);
    const std::string ref_sql =
        quote_identifier(ref_side.name, dialect_) + "." + quote_identifier(referenced, dialect_);

    // The inner side of the equality is whichever column belongs to the
    // target table, so the emitted subquery reads as a filter on it.
    node.inner_column = nav->collection ? fk_sql : ref_sql;
    node.outer_column = nav->collection ? ref_sql : fk_sql;

    if (!inner.empty()) {
        // Resolved against the target, which is the whole point: inside this
        // subquery, a member of the target entity is in scope and a member of
        // the queried entity is not.
        const auto lowered   = emit_expr(*inner.node(), dialect_, resolver_for(*target));
        node.predicate_sql    = lowered.text;
        node.predicate_params = lowered.params;
    }

    return Predicate(detail::make(ExprNode{std::move(node)}));
}

bool QueryPlan::has_aggregate() const {
    return std::any_of(projection_.begin(), projection_.end(),
                       [](const Aggregate& item) { return item.is_aggregate(); }) ||
           std::any_of(orderings_.begin(), orderings_.end(),
                       [](const Ordering& term) { return term.term.is_aggregate(); }) ||
           !having_.empty();
}

void QueryPlan::require_groupable() const {
    const bool grouped    = !groups_.empty();
    const bool aggregated = has_aggregate();
    if (!grouped && !aggregated) {
        return;
    }

    const auto is_grouped = [this](const MemberKey& member) {
        return std::find(groups_.begin(), groups_.end(), member) != groups_.end();
    };

    // A grouped query that never says what it selects would otherwise emit
    // every mapped column, and every one of them would break the rule below.
    // Saying so here is more useful than naming whichever column comes first.
    if (grouped && projection_.empty()) {
        throw query_build_error(detail::format(
            "schemata: this query groups '{}' but does not say what to select; "
            "call select() naming the grouped columns and the aggregates over them",
            table_->name));
    }

    const auto check = [&](const Aggregate& term, std::string_view where) {
        if (term.is_aggregate() || !term.member) {
            return;
        }
        if (is_grouped(*term.member)) {
            return;
        }
        const Column& column = column_for(*term.member);
        if (!grouped) {
            throw query_build_error(detail::format(
                "schemata: {} names '{}' alongside an aggregate but the query has no "
                "group_by(), so there is no one row for it to come from. Aggregate it, "
                "or group by it",
                where, column.name));
        }
        throw query_build_error(detail::format(
            "schemata: {} names '{}', which is neither grouped nor aggregated. The MySQL "
            "family refuses this and SQLite answers it from an arbitrary row of the group, "
            "so Schemata refuses it on every engine. Add it to group_by(), or aggregate it",
            where, column.name));
    };

    for (const Aggregate& item : projection_) {
        check(item, "select()");
    }
    for (const Ordering& term : orderings_) {
        check(term.term, "order_by()");
    }
}

void QueryPlan::append_term(SqlFragment& out, const Aggregate& term) const {
    const ExprNode node{term};
    const auto     emitted = emit_expr(node, dialect_, resolver());
    out.text += emitted.text;
    out.params.insert(out.params.end(), emitted.params.begin(), emitted.params.end());
}

void QueryPlan::append_where(SqlFragment& out) const {
    if (predicate_.empty()) {
        return;
    }
    const auto where = emit_expr(*predicate_.node(), dialect_, resolver());
    out.text += " WHERE ";
    out.text += where.text;
    out.params.insert(out.params.end(), where.params.begin(), where.params.end());
}

void QueryPlan::append_group(SqlFragment& out) const {
    if (groups_.empty()) {
        return;
    }
    out.text += " GROUP BY ";
    for (std::size_t i = 0; i < groups_.size(); ++i) {
        if (i != 0) {
            out.text += ", ";
        }
        out.text += qualified(groups_[i]);
    }
}

void QueryPlan::append_having(SqlFragment& out) const {
    if (having_.empty()) {
        return;
    }
    const auto clause = emit_expr(*having_.node(), dialect_, resolver());
    out.text += " HAVING ";
    out.text += clause.text;
    out.params.insert(out.params.end(), clause.params.begin(), clause.params.end());
}

void QueryPlan::append_order(SqlFragment& out) const {
    if (orderings_.empty()) {
        return;
    }
    out.text += " ORDER BY ";
    for (std::size_t i = 0; i < orderings_.size(); ++i) {
        if (i != 0) {
            out.text += ", ";
        }
        append_term(out, orderings_[i].term);
        out.text += orderings_[i].descending ? " DESC" : " ASC";
    }
}

void QueryPlan::append_paging(SqlFragment& out) const {
    if (!limit_ && !offset_) {
        return;
    }

    // Both engines take LIMIT before OFFSET and accept a placeholder for
    // each, so the counts are bound like any other value rather than
    // interpolated. Neither accepts a bare OFFSET, so skipping without
    // taking has to name a limit that will not be reached.
    out.text += " LIMIT ?";
    out.params.emplace_back(limit_.value_or(std::numeric_limits<std::int64_t>::max()));

    if (offset_) {
        out.text += " OFFSET ?";
        out.params.emplace_back(*offset_);
    }
}

void QueryPlan::append_select_list(SqlFragment& out) const {
    if (projection_.empty()) {
        for (std::size_t i = 0; i < table_->columns.size(); ++i) {
            if (i != 0) {
                out.text += ", ";
            }
            out.text += quote_identifier(table_->name, dialect_) + "." +
                        quote_identifier(table_->columns[i].name, dialect_);
        }
        return;
    }
    for (std::size_t i = 0; i < projection_.size(); ++i) {
        if (i != 0) {
            out.text += ", ";
        }
        append_term(out, projection_[i]);
    }
}

SqlFragment QueryPlan::select_sql() const {
    require_groupable();

    SqlFragment out;
    out.text = distinct_ ? "SELECT DISTINCT " : "SELECT ";
    append_select_list(out);

    out.text += " FROM ";
    out.text += quote_identifier(table_->name, dialect_);

    append_where(out);
    append_group(out);
    append_having(out);
    append_order(out);
    append_paging(out);
    return out;
}

SqlFragment QueryPlan::count_sql() const {
    // Order and paging are deliberately dropped: they change which rows are
    // returned, not how many match, and LIMIT would silently cap the count.
    if (!distinct_ && groups_.empty() && !has_aggregate()) {
        SqlFragment out;
        out.text = "SELECT COUNT(*) FROM " + quote_identifier(table_->name, dialect_);
        append_where(out);
        return out;
    }

    // DISTINCT, a grouping or an aggregate all make the number of result rows
    // something other than the number of matching rows, so counting the table
    // would quietly answer a different question. Counting the result set means
    // running it as a derived table, which both engines accept as long as it
    // is named.
    require_groupable();

    // The inner select names exactly what the query would return. Standing a
    // constant in for an absent projection is what an earlier version did,
    // and `SELECT DISTINCT 1` collapses every row to one -- so a DISTINCT
    // query over whole entities reported a count of 1 on all three engines.
    SqlFragment inner;
    inner.text = distinct_ ? "SELECT DISTINCT " : "SELECT ";
    append_select_list(inner);
    inner.text += " FROM " + quote_identifier(table_->name, dialect_);
    append_where(inner);
    append_group(inner);
    append_having(inner);

    SqlFragment out;
    out.text   = "SELECT COUNT(*) FROM (" + inner.text + ") AS " +
               quote_identifier("schemata_rows", dialect_);
    out.params = std::move(inner.params);
    return out;
}

SqlFragment QueryPlan::delete_sql() const {
    if (limit_ || offset_) {
        // Refused rather than ignored. Silently dropping the bound would
        // delete the whole matching set from a call that reads as though it
        // deletes ten rows, and `to_sql()` -- the documented way to check --
        // would show a LIMIT the DELETE never carried.
        //
        // Nor is it honoured here. A stock SQLite build has no
        // DELETE ... LIMIT; delete_rows() with a DeleteLimit spells one per
        // engine (a rowid subquery on SQLite), and the batched delete lives
        // there, with its order stated, rather than behind take().
        throw query_build_error(
            "schemata: take() and skip() do not apply to remove(). For a bounded batch, "
            "call delete_rows() with a DeleteLimit, which takes a limit and an order on "
            "every engine; or select the rows first and delete them by key.");
    }
    if (!groups_.empty() || !projection_.empty() || distinct_ || !having_.empty()) {
        throw query_build_error(
            "schemata: select(), group_by(), having() and distinct() shape a result set, "
            "and remove() deletes rows; the two do not combine. Build the filter without "
            "them.");
    }

    SqlFragment out;
    out.text = "DELETE FROM " + quote_identifier(table_->name, dialect_);
    append_where(out);
    return out;
}

SqlFragment QueryPlan::update_sql(const std::vector<Assignment>& assignments) const {
    if (assignments.empty()) {
        // An empty SET is a syntax error on both engines, and an update that
        // changes nothing is a call that meant to change something.
        throw query_build_error(
            "schemata: update() was given nothing to set; pass at least one set()");
    }
    if (limit_ || offset_) {
        // The same reason delete_sql() refuses them: MySQL accepts
        // UPDATE ... LIMIT and a stock SQLite build does not, so honouring it
        // would mean the same code updating ten rows on one engine and all of
        // them on the other.
        throw query_build_error(
            "schemata: take() and skip() do not apply to update(); SQLite cannot express a "
            "limited UPDATE, so it would mean something different on each engine. Select "
            "the rows first and update them through a Context.");
    }
    if (!groups_.empty() || !projection_.empty() || distinct_ || !having_.empty()) {
        throw query_build_error(
            "schemata: select(), group_by(), having() and distinct() shape a result set, "
            "and update() writes rows; the two do not combine. Build the filter without "
            "them.");
    }

    SqlFragment out;
    out.text = "UPDATE " + quote_identifier(table_->name, dialect_) + " SET ";

    for (std::size_t i = 0; i < assignments.size(); ++i) {
        const Column& column = column_for(assignments[i].member);

        if (column.primary_key || column.identity) {
            // A bulk key rewrite cannot be followed by the change tracker, and
            // on an engine with foreign keys switched off it silently orphans
            // every child row. Changing a key is a per-row decision with
            // consequences per row, so it goes through a Context where those
            // consequences are visible.
            throw query_build_error(detail::format(
                "schemata: update() cannot assign to '{}.{}' because it is part of the "
                "key; a set-based key rewrite cannot be tracked and would silently orphan "
                "related rows. Load the row and change it through a Context",
                table_->name, column.name));
        }
        if (assignments[i].value.is_null() && !column.nullable) {
            // Caught here rather than at the server, where it arrives as a
            // constraint violation naming the column but not the call.
            throw query_build_error(detail::format(
                "schemata: update() sets '{}.{}' to null, but the model declares it NOT "
                "NULL; make the member std::optional<T> or assign a value",
                table_->name, column.name));
        }

        if (i != 0) {
            out.text += ", ";
        }
        // The column is named unqualified: MySQL accepts either spelling in a
        // single-table UPDATE and SQLite accepts only this one.
        out.text += quote_identifier(column.name, dialect_);
        out.text += " = ?";
        out.params.push_back(assignments[i].value);
    }

    append_where(out);
    return out;
}

std::vector<ColumnType> QueryPlan::projection_types() const {
    std::vector<ColumnType> types;
    types.reserve(projection_.size());

    for (const Aggregate& item : projection_) {
        if (item.op == AggregateOp::count) {
            types.push_back(ColumnType::int64);
            continue;
        }
        if (!item.member) {
            throw query_build_error(
                "schemata: a select-list item names no column; the query is corrupt");
        }

        const Column& column = column_for(*item.member);
        switch (item.op) {
            case AggregateOp::none:
            case AggregateOp::min:
            case AggregateOp::max:
                // The value stays in the column's own domain, so it is read
                // the way the column is read.
                types.push_back(column.type);
                break;

            case AggregateOp::sum:
                // An integer total is read as an integer so it stays exact:
                // the MySQL family returns DECIMAL for one, and reading that
                // as a double would start losing whole units past 2^53. A
                // DECIMAL total keeps its own type for the same reason, which
                // is the one that reads through text rather than a double.
                types.push_back(is_integer(column.type)     ? ColumnType::int64
                                : column.type == ColumnType::decimal ? ColumnType::decimal
                                                                     : ColumnType::real);
                break;

            case AggregateOp::avg:
                // Always fractional, and read as a float rather than as text.
                // Every engine hands back a real -- the MySQL family too, now
                // that the average is taken over DOUBLE there -- and going
                // through a text rendering would be the only lossy step.
                types.push_back(ColumnType::real);
                break;

            case AggregateOp::count:
                break;
        }
    }
    return types;
}

} // namespace schemata
