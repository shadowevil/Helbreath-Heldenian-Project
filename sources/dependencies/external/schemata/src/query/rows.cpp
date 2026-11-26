#include <schemata/query/rows.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <variant>

#include <schemata/core/identifier.h>
#include <schemata/query/materialise.h>
#include <schemata/query/query.h>

#include "core/format.h"
#include "driver/session_facts.h"
#include "query/join_sql.h"
#include "query/named_table.h"
#include "schema/target_schema.h"

namespace schemata {

namespace detail {

/// An n-ary node's operands, shared between the nodes built one from another.
///
/// Each node reads the first `RowFilterNode::operand_count` of `items`, so
/// appending past a node's count changes nothing it can see: a node stays as
/// immutable as it was when it held its operands itself. Appending in place
/// is what makes a filter built in a loop linear rather than quadratic, and
/// is only done where the list ends where the node does and nothing appended
/// reads the list -- a second filter built from the same node copies its part
/// instead, and so does one adding an operator node from which, however deep,
/// this list is reached (`a || !a`): appended to the list, it would make the
/// list hold itself, never to be freed. That is searched for, to a bound, and
/// a search that reaches the bound copies. The search walks every list it
/// reaches whole, since a list owns what was appended past any node's count,
/// and a search and the append it allows hold one process-wide lock, since
/// two appends each searched before the other could close a cycle between
/// them. Appending leaves alone adds no path to any list, and takes only the
/// list's own lock, which is for two threads combining filters that share a
/// list; a node's own operands, once counted, are never written again.
///
/// The cost of sharing: a node keeps alive what later filters appended past
/// its count, for as long as it lives, whether or not they still do. A filter
/// kept from the start of a loop holds every operand the loop added. Where a
/// node is built over one whose list is more than twice its count, it takes a
/// copy of that node holding only its own operands, so a filter built from an
/// early one does not add to what it keeps.
struct RowFilterOperands {
    std::mutex                lock;
    std::vector<RowFilterPtr> items;
};

} // namespace detail

namespace {

using detail::RowFilterNode;
using detail::RowFilterOp;
using detail::RowFilterOperands;
using detail::RowFilterPtr;

/// A node's operands, in order. Each is kept alive by the node's list, which
/// only ever grows past what the node counts, so the pointers last as long as
/// the node does.
[[nodiscard]] std::vector<const RowFilterNode*> operands_of(const RowFilterNode& node) {
    std::vector<const RowFilterNode*> out;
    if (!node.operands) {
        return out;
    }
    const std::lock_guard guard(node.operands->lock);
    const auto&           items = node.operands->items;
    out.reserve(node.operand_count);
    for (std::size_t i = 0; i < node.operand_count && i < items.size(); ++i) {
        out.push_back(items[i].get());
    }
    return out;
}

[[nodiscard]] RowFilter make_filter(RowFilterNode node) {
    return RowFilter(std::make_shared<const RowFilterNode>(std::move(node)));
}

/// `node` to hold as an operand: itself, or -- where its list has grown past
/// twice what it counts -- a copy holding only its own operands, so the new
/// node does not keep alive what later builds appended to that list.
[[nodiscard]] RowFilterPtr operand_of(const RowFilterPtr& node) {
    if (!node->operands) {
        return node;
    }
    RowFilterNode copy;
    {
        const std::lock_guard guard(node->operands->lock);
        const auto&           items = node->operands->items;
        if (items.size() <= 2 * node->operand_count) {
            return node;
        }
        copy.operands = std::make_shared<RowFilterOperands>();
        copy.operands->items.assign(
            items.begin(), items.begin() + static_cast<std::ptrdiff_t>(node->operand_count));
    }
    copy.op            = node->op;
    copy.column        = node->column;
    copy.values        = node->values;
    copy.operand_count = node->operand_count;
    return std::make_shared<const RowFilterNode>(std::move(copy));
}

/// Held from the search for `list` among what an append adds to the append it
/// allows, wherever what is added holds a list: lists grow, and two appends
/// each searched before the other's could each add the edge that closes the
/// other's cycle. Taken before any list's lock.
[[nodiscard]] std::mutex& append_lock() {
    // Never destroyed, so a filter combined from a static destructor at exit
    // still finds it.
    static auto& lock = *new std::mutex;
    return lock;
}

/// Whether appending `added` to `list` could make the list hold itself:
/// whether `list` is reached from a node among them, through every list met
/// on the way, however deep. A list owns every node in it, past what any one
/// node counts, so each list met is walked whole. The search expands 64
/// lists and looks at 512 of their items at most, and past that answers yes
/// -- a copy costs time, a cycle the memory of every node in it. The answer
/// stays true only while no other append adds a path, so the caller holds
/// `append_lock()` across the search and the append. Each list's lock is
/// held only while its items are copied out, one at a time, and never
/// `list`'s, which the caller takes after.
[[nodiscard]] bool may_hold(const std::vector<RowFilterPtr>& added,
                            const RowFilterOperands*         list) {
    constexpr std::size_t                 list_bound = 64;
    constexpr std::size_t                 item_bound = 512;
    std::size_t                           items_seen = 0;
    std::vector<const RowFilterOperands*> expanded;
    std::vector<RowFilterPtr>             pending(added.begin(), added.end());
    while (!pending.empty()) {
        const RowFilterPtr node = std::move(pending.back());
        pending.pop_back();
        RowFilterOperands* operands = node->operands.get();
        if (operands == nullptr || std::ranges::find(expanded, operands) != expanded.end()) {
            continue;
        }
        if (operands == list || expanded.size() == list_bound) {
            return true;
        }
        expanded.push_back(operands);
        const std::lock_guard guard(operands->lock);
        const auto&           items = operands->items;
        if (items.size() > item_bound - items_seen) {
            return true;
        }
        items_seen += items.size();
        pending.insert(pending.end(), items.begin(), items.end());
    }
    return false;
}

[[nodiscard]] bool is(const RowFilter& filter, RowFilterOp op) noexcept {
    return !filter.empty() && filter.node()->op == op;
}

/// Refuse a value a comparison could never be true of.
void require_filter_value(const Value& value, std::string_view column) {
    if (value.is_null()) {
        throw query_build_error(detail::format(
            "schemata: a filter compares '{}' with NULL, which is never true whatever the "
            "operator: SQL compares nothing with NULL. Use where::is_null() or "
            "where::is_not_null() to ask for one.",
            detail::before_nul(column)));
    }
    if (std::holds_alternative<double>(value.storage()) && std::isnan(value.as_real())) {
        throw query_build_error(detail::format(
            "schemata: a filter compares '{}' with NaN, which is unequal to everything, "
            "itself included -- and SQLite binds it as NULL. Compare against the condition "
            "the NaN stands for instead.",
            detail::before_nul(column)));
    }
}

// ---------------------------------------------------------------------------
// Emission
// ---------------------------------------------------------------------------

enum : int {
    prec_or   = 1,
    prec_and  = 2,
    prec_leaf = 3,
};

[[nodiscard]] int precedence(const RowFilterNode& node) noexcept {
    switch (node.op) {
        case RowFilterOp::or_:  return prec_or;
        case RowFilterOp::and_: return prec_and;
        default:                return prec_leaf;
    }
}

[[nodiscard]] std::string_view comparison(RowFilterOp op) noexcept {
    switch (op) {
        case RowFilterOp::eq: return " = ?";
        case RowFilterOp::ne: return " <> ?";
        case RowFilterOp::lt: return " < ?";
        case RowFilterOp::le: return " <= ?";
        case RowFilterOp::gt: return " > ?";
        case RowFilterOp::ge: return " >= ?";
        default:              return {};
    }
}

struct FilterEmitter {
    Dialect          dialect;
    std::string_view subject;
    SqlFragment      out;

    /// How a column name becomes SQL, where it is not quoted as it is: a
    /// join's, which qualifies it with its side.
    const std::function<std::string(const std::string&)>* resolve = nullptr;

    [[nodiscard]] std::string column(const std::string& name) const {
        if (resolve != nullptr) {
            return (*resolve)(name);
        }
        detail::require_quotable(name, detail::format("a column name in {}", subject));
        return quote_identifier(name, dialect);
    }

    void child(const RowFilterNode* node, int context) {
        if (node == nullptr) {
            throw query_build_error("schemata: a filter node is missing an operand");
        }
        const bool wrap = precedence(*node) < context;
        if (wrap) {
            out.text += '(';
        }
        write(*node);
        if (wrap) {
            out.text += ')';
        }
    }

    void write(const RowFilterNode& node) {
        switch (node.op) {
            case RowFilterOp::all:  out.text += "1 = 1"; return;
            case RowFilterOp::none: out.text += "1 = 0"; return;

            case RowFilterOp::eq:
            case RowFilterOp::ne:
            case RowFilterOp::lt:
            case RowFilterOp::le:
            case RowFilterOp::gt:
            case RowFilterOp::ge:
                out.text += column(node.column);
                out.text += comparison(node.op);
                out.params.push_back(node.values.at(0));
                return;

            case RowFilterOp::in:
                if (node.values.empty()) {
                    // `IN ()` is a syntax error on every engine; an empty set
                    // is the constant it means. The column is checked all the
                    // same: a wrong name is wrong whatever the list holds.
                    (void)column(node.column);
                    out.text += "1 = 0";
                    return;
                }
                out.text += column(node.column);
                out.text += " IN (";
                for (std::size_t i = 0; i < node.values.size(); ++i) {
                    out.text += i == 0 ? "?" : ", ?";
                    out.params.push_back(node.values[i]);
                }
                out.text += ')';
                return;

            case RowFilterOp::is_null:
                out.text += column(node.column) + " IS NULL";
                return;
            case RowFilterOp::is_not_null:
                out.text += column(node.column) + " IS NOT NULL";
                return;

            case RowFilterOp::starts_with:
                out.text += column(node.column);
                out.text += detail::format(" LIKE ? ESCAPE '{}'", detail::like_escape);
                out.params.emplace_back(detail::like_prefix(node.values.at(0).as_text()));
                return;

            case RowFilterOp::and_:
            case RowFilterOp::or_: {
                const bool conjunction = node.op == RowFilterOp::and_;
                const auto items       = operands_of(node);
                if (items.size() < 2) {
                    throw query_build_error("schemata: a filter node is missing an operand");
                }
                for (std::size_t i = 0; i < items.size(); ++i) {
                    if (i != 0) {
                        out.text += conjunction ? " AND " : " OR ";
                    }
                    child(items[i], conjunction ? prec_and : prec_or);
                }
                return;
            }

            case RowFilterOp::not_: {
                // Always parenthesised: under MySQL's HIGH_NOT_PRECEDENCE,
                // `NOT a = ?` reads as `(NOT a) = ?`.
                const auto items = operands_of(node);
                out.text += "NOT (";
                child(items.empty() ? nullptr : items.front(), 0);
                out.text += ')';
                return;
            }
        }
        throw query_build_error("schemata: a filter node has an unknown operator");
    }
};

/// Every column a filter names, in order, repeats included.
void filter_columns(const RowFilterNode* node, std::vector<const std::string*>& out) {
    if (node == nullptr) {
        return;
    }
    switch (node->op) {
        case RowFilterOp::and_:
        case RowFilterOp::or_:
        case RowFilterOp::not_:
            for (const RowFilterNode* operand : operands_of(*node)) {
                filter_columns(operand, out);
            }
            return;
        case RowFilterOp::all:
        case RowFilterOp::none:
            return;
        default:
            out.push_back(&node->column);
            return;
    }
}

/// ` WHERE ...`, or nothing for an empty filter or `where::all()`.
void append_where(SqlFragment& sql, const RowFilter& filter, Dialect dialect,
                  std::string_view subject) {
    auto clause = detail::filter_sql(filter, dialect, subject);
    if (clause.text.empty()) {
        return;
    }
    sql.text += " WHERE ";
    sql.text += clause.text;
    sql.params.insert(sql.params.end(), std::make_move_iterator(clause.params.begin()),
                      std::make_move_iterator(clause.params.end()));
}

/// ` LIMIT ? [OFFSET ?]`, bound, as a read by name pages: nothing for neither,
/// and each engine's "no limit" for an offset alone.
void append_paging(SqlFragment& sql, Dialect dialect, std::optional<std::size_t> limit,
                   std::size_t offset) {
    constexpr auto most = static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max());
    if (limit.has_value()) {
        sql.text += " LIMIT ?";
        sql.params.emplace_back(static_cast<std::int64_t>(std::min(*limit, most)));
    } else if (offset != 0) {
        // Neither family has an OFFSET without a LIMIT; each has its own
        // spelling of none.
        sql.text += " LIMIT ?";
        if (dialect == Dialect::sqlite) {
            sql.params.emplace_back(std::int64_t{-1});
        } else {
            sql.params.emplace_back(std::numeric_limits<std::uint64_t>::max());
        }
    }
    if (offset != 0) {
        sql.text += " OFFSET ?";
        sql.params.emplace_back(static_cast<std::int64_t>(std::min(offset, most)));
    }
}

// ---------------------------------------------------------------------------
// One call's table
// ---------------------------------------------------------------------------

/// The table a call names, settled: its target schema resolved, and the
/// model's table where the model holds it.
struct Access : detail::NamedTable {
    const Table* modelled = nullptr;

    /// The call, as messages name it: "update_rows() on 'hb.items'".
    std::string call;
};

[[nodiscard]] Access settle(driver::Connection& connection, const Model* model,
                            std::string_view table, const TableTarget& target,
                            std::string_view call) {
    // A name the caller hands the library to quote, so a name quoting cannot
    // take is the caller's mistake, not the model's defect.
    detail::require_quotable(table, detail::format("{}'s table name", call));

    Access access;
    access.table = std::string(table);
    // Sends nothing. Settled first, so every refusal below names the table as
    // schema.table.
    detail::settle_target(access, connection.dialect(), target);
    access.call     = detail::format("{} on '{}'", call, access.shown);
    access.modelled = model != nullptr ? model->find_table(table) : nullptr;
    return access;
}

/// Check one column name the call was handed: quotable, and mapped where the
/// model holds the table. The model's column, or null.
const Column* check_column(const Access& access, std::string_view name,
                           std::string_view what) {
    detail::require_quotable(name, detail::format("{} in {}", what, access.call));
    if (access.modelled == nullptr) {
        return nullptr;
    }
    const Column* column = detail::mapped_column(*access.modelled, name);
    if (column == nullptr) {
        throw query_build_error(
            detail::format("schemata: the model maps no column '{}' on '{}'",
                           detail::before_nul(name), access.shown));
    }
    return column;
}

void check_filter(const Access& access, const RowFilter& filter) {
    std::vector<const std::string*> names;
    filter_columns(filter.node().get(), names);
    for (const std::string* name : names) {
        (void)check_column(access, *name, "a filter's column name");
    }
}

void require_condition(const Access& access, const RowFilter& filter) {
    if (filter.empty()) {
        throw query_build_error(detail::format(
            "schemata: {} was given an empty filter. A write refuses one, so a filter that "
            "was built up to nothing does not reach every row by accident: pass where::all() "
            "to mean every row.",
            access.call));
    }
}

/// Refuse a value no engine stores alike, as a save refuses it.
void require_storable_value(const Access& access, const Value& value, const Column* column,
                            std::string_view name) {
    if (column != nullptr) {
        detail::require_storable(value, *access.modelled, *column);
        return;
    }
    // Tested first, so the message is only formatted for a value refused.
    if (std::holds_alternative<double>(value.storage()) && !std::isfinite(value.as_real())) {
        detail::require_storable(value, detail::format("'{}.{}'", access.shown, name));
    }
}

/// Refuse a statement binding more parameters than the connection's engine
/// takes in one: named now, rather than by the server's own error once sent.
void require_parameter_room(const driver::Connection& connection, const Access& access,
                            const SqlFragment& sql) {
    const std::size_t limit = connection.max_parameters();
    if (limit == 0 || sql.params.size() <= limit) {
        return;
    }
    throw query_build_error(detail::format(
        "schemata: {} binds {} parameters, and one statement on this connection binds at "
        "most {}. Every value an in() list holds is a parameter of its own: split a long "
        "list into several calls, or read the rows in pages.",
        access.call, sql.params.size(), limit));
}

/// Run `body` against the table's target schema: found on the server first,
/// and refused by name where a statement finds it gone since.
template <typename Body>
auto on_target(driver::Connection& connection, const Access& access, Body&& body) {
    detail::require_target(connection, access);
    try {
        return body();
    } catch (const database_error& e) {
        detail::refuse_lost_target(connection, access, e.native_code());
        throw;
    }
}

// ---------------------------------------------------------------------------
// Reading a value
// ---------------------------------------------------------------------------

[[nodiscard]] Value cell_value(const driver::Statement& row, int index, const Column* column,
                               std::string_view table) {
    if (column == nullptr) {
        return detail::natural_value(row, index);
    }
    try {
        return read_column(row, index, column->type);
    } catch (const conversion_error& e) {
        std::string_view said = e.what();
        if (said.starts_with("schemata: ")) {
            said.remove_prefix(10);
        }
        throw conversion_error(
            detail::format("schemata: reading '{}.{}': {}", table, column->name, said));
    }
}

// ---------------------------------------------------------------------------
// Reads
// ---------------------------------------------------------------------------

/// A read, settled: the columns, the model's column for each where it holds
/// the table, and the statement.
struct Read {
    Access                     access;
    std::vector<std::string>   columns;
    std::vector<const Column*> mapped;
    SqlFragment                sql;
};

[[nodiscard]] Read plan_read(driver::Connection& connection, const Model* model,
                             std::string_view table, const std::vector<std::string>& columns,
                             const RowFilter& filter, const ReadOptions& options,
                             std::string_view call) {
    Read read;
    read.access = settle(connection, model, table, options, call);
    const Access& access = read.access;

    if (columns.empty()) {
        if (access.modelled == nullptr) {
            throw query_build_error(detail::format(
                "schemata: {} names no columns. Without a model holding the table there is "
                "no list to read, and SELECT * would read whatever the table has today, in "
                "its order, into positions written against the columns it had before. Name "
                "the columns.",
                access.call));
        }
        for (const Column& column : access.modelled->columns) {
            read.columns.push_back(column.name);
            read.mapped.push_back(&column);
        }
    } else {
        read.columns = columns;
        for (const auto& name : columns) {
            read.mapped.push_back(check_column(access, name, "a column name"));
        }
        detail::require_distinct(columns, "the column list", access.shown);
    }

    check_filter(access, filter);

    std::vector<OrderBy> order = options.order_by;
    for (const OrderBy& by : order) {
        (void)check_column(access, by.column, "an order_by column name");
    }
    if (order.empty() && access.modelled != nullptr) {
        for (const Column* key : access.modelled->key_columns()) {
            order.push_back(OrderBy::asc(key->name));
        }
    }

    read.sql = detail::select_rows_sql(connection.dialect(), access.target.name, access.table,
                                       read.columns, filter, order, options.limit,
                                       options.offset);
    require_parameter_room(connection, access, read.sql);
    return read;
}

} // namespace

// ---------------------------------------------------------------------------
// Filters
// ---------------------------------------------------------------------------

namespace detail {

Value natural_value(const driver::Statement& row, int index) {
    switch (row.cell_kind(index)) {
        case driver::CellKind::null:    return Value{};
        case driver::CellKind::integer: return Value{row.get_int64(index)};
        case driver::CellKind::unsigned_integer: {
            // Signed where it fits, so an UNSIGNED column's 5 is the 5 an
            // INT's is -- and SQLite's, which has no unsigned integer.
            const auto bits = static_cast<std::uint64_t>(row.get_int64(index));
            if (bits <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                return Value{static_cast<std::int64_t>(bits)};
            }
            return Value{bits};
        }
        case driver::CellKind::real: return Value{row.get_double(index)};
        case driver::CellKind::text: return Value{row.get_string(index)};
        case driver::CellKind::blob: return Value{row.get_blob(index)};
    }
    return Value{row.get_string(index)};
}

RowFilter compare_filter(RowFilterOp op, std::string_view column, Value value) {
    require_filter_value(value, column);
    RowFilterNode node;
    node.op     = op;
    node.column = std::string(column);
    node.values.push_back(std::move(value));
    return make_filter(std::move(node));
}

RowFilter in_filter(std::string_view column, std::vector<Value> values) {
    for (const Value& value : values) {
        require_filter_value(value, column);
    }
    RowFilterNode node;
    node.op     = RowFilterOp::in;
    node.column = std::string(column);
    node.values = std::move(values);
    return make_filter(std::move(node));
}

std::string like_prefix(std::string_view prefix) {
    // Byte by byte, which is safe wherever no byte of a multi-byte character
    // can be one of the three: in UTF-8 every byte of one is 0x80 or above,
    // and '!', '%' and '_' are 0x21, 0x25 and 0x5F. The MySQL family's
    // connections speak utf8mb4 unless `MySqlOptions::charset` names another
    // set, and SQLite's text is UTF-8. Under a set whose second bytes reach
    // down into ASCII -- sjis, cp932, gbk, big5 take 0x5F as one -- a
    // character ending in 0x5F would be split by the escape; see
    // `where::starts_with()`.
    std::string out;
    out.reserve(prefix.size() + 2);
    for (const char c : prefix) {
        if (c == like_escape || c == '%' || c == '_') {
            out += like_escape;
        }
        out += c;
    }
    out += '%';
    return out;
}

SqlFragment filter_sql(const RowFilter& filter, Dialect dialect,
                       std::string_view subject) {
    if (filter.empty() || filter.node()->op == RowFilterOp::all) {
        return {};
    }
    FilterEmitter emitter{dialect, subject, {}};
    emitter.write(*filter.node());
    return std::move(emitter.out);
}

SqlFragment select_rows_sql(Dialect dialect, std::string_view schema, std::string_view table,
                            const std::vector<std::string>& columns, const RowFilter& filter,
                            const std::vector<OrderBy>& order_by,
                            std::optional<std::size_t> limit, std::size_t offset) {
    SqlFragment sql;
    sql.text = "SELECT ";
    for (std::size_t i = 0; i < columns.size(); ++i) {
        sql.text += i == 0 ? "" : ", ";
        sql.text += quote_identifier(columns[i], dialect);
    }
    sql.text += " FROM ";
    sql.text += qualified_table(schema, table, dialect);
    append_where(sql, filter, dialect, detail::format("the filter on '{}'", table));

    for (std::size_t i = 0; i < order_by.size(); ++i) {
        sql.text += i == 0 ? " ORDER BY " : ", ";
        sql.text += quote_identifier(order_by[i].column, dialect);
        sql.text += order_by[i].descending ? " DESC" : " ASC";
    }

    append_paging(sql, dialect, limit, offset);
    return sql;
}

SqlFragment count_rows_sql(Dialect dialect, std::string_view schema, std::string_view table,
                           const RowFilter& filter) {
    SqlFragment sql;
    sql.text = "SELECT COUNT(*) FROM " + qualified_table(schema, table, dialect);
    append_where(sql, filter, dialect, detail::format("the filter on '{}'", table));
    return sql;
}

SqlFragment max_of_sql(Dialect dialect, std::string_view schema, std::string_view table,
                       std::string_view column, const RowFilter& filter) {
    SqlFragment sql;
    sql.text = detail::format("SELECT MAX({}) FROM {}", quote_identifier(column, dialect),
                              qualified_table(schema, table, dialect));
    append_where(sql, filter, dialect, detail::format("the filter on '{}'", table));
    return sql;
}

SqlFragment aggregate_rows_sql(Dialect dialect, std::string_view schema, std::string_view table,
                               const std::vector<std::string>&  group_columns,
                               const std::vector<RowAggregate>& aggregates,
                               const RowFilter&                 filter) {
    SqlFragment sql;
    sql.text = "SELECT ";
    bool first = true;
    const auto next = [&] {
        sql.text += first ? "" : ", ";
        first = false;
    };
    for (const auto& column : group_columns) {
        next();
        sql.text += quote_identifier(column, dialect);
    }
    for (const RowAggregate& term : aggregates) {
        next();
        switch (term.kind) {
            case RowAggregateKind::sum: sql.text += "SUM("; break;
            case RowAggregateKind::count: sql.text += "COUNT("; break;
            case RowAggregateKind::min: sql.text += "MIN("; break;
            case RowAggregateKind::max: sql.text += "MAX("; break;
        }
        sql.text += term.column.empty() ? std::string("*") : quote_identifier(term.column, dialect);
        sql.text += ')';
    }
    if (group_columns.empty()) {
        // An ungrouped aggregate answers one row even over no rows; this
        // count is how the call tells that row from a real one.
        next();
        sql.text += "COUNT(*)";
    }
    sql.text += " FROM ";
    sql.text += qualified_table(schema, table, dialect);
    append_where(sql, filter, dialect, detail::format("the filter on '{}'", table));
    for (std::size_t i = 0; i < group_columns.size(); ++i) {
        sql.text += i == 0 ? " GROUP BY " : ", ";
        sql.text += quote_identifier(group_columns[i], dialect);
    }
    for (std::size_t i = 0; i < group_columns.size(); ++i) {
        sql.text += i == 0 ? " ORDER BY " : ", ";
        sql.text += quote_identifier(group_columns[i], dialect);
        sql.text += " ASC";
    }
    return sql;
}

SqlFragment update_rows_sql(Dialect dialect, std::string_view schema, std::string_view table,
                            const ColumnValues& set, const RowFilter& filter) {
    SqlFragment sql;
    sql.text = "UPDATE " + qualified_table(schema, table, dialect) + " SET ";
    for (std::size_t i = 0; i < set.size(); ++i) {
        sql.text += i == 0 ? "" : ", ";
        sql.text += quote_identifier(set[i].first, dialect);
        sql.text += " = ?";
        sql.params.push_back(set[i].second);
    }
    append_where(sql, filter, dialect, detail::format("the filter on '{}'", table));
    return sql;
}

SqlFragment delete_rows_sql(Dialect dialect, std::string_view schema, std::string_view table,
                            const RowFilter& filter) {
    SqlFragment sql;
    sql.text = "DELETE FROM " + qualified_table(schema, table, dialect);
    append_where(sql, filter, dialect, detail::format("the filter on '{}'", table));
    return sql;
}

SqlFragment delete_rows_sql(Dialect dialect, std::string_view schema, std::string_view table,
                            const RowFilter& filter, const std::vector<OrderBy>& order_by,
                            std::int64_t limit, const std::vector<std::string>& row_key) {
    const auto target = qualified_table(schema, table, dialect);
    const auto order_and_limit = [&](SqlFragment& sql) {
        for (std::size_t i = 0; i < order_by.size(); ++i) {
            sql.text += i == 0 ? " ORDER BY " : ", ";
            sql.text += quote_identifier(order_by[i].column, dialect);
            sql.text += order_by[i].descending ? " DESC" : " ASC";
        }
        sql.text += " LIMIT ?";
        sql.params.emplace_back(limit);
    };

    SqlFragment sql;
    sql.text = "DELETE FROM " + target;
    if (dialect != Dialect::sqlite) {
        append_where(sql, filter, dialect, detail::format("the filter on '{}'", table));
        order_and_limit(sql);
        return sql;
    }

    std::string key;
    for (std::size_t i = 0; i < row_key.size(); ++i) {
        key += i == 0 ? "" : ", ";
        key += quote_identifier(row_key[i], dialect);
    }
    const std::string compared = row_key.size() == 1 ? key : "(" + key + ")";
    sql.text += " WHERE " + compared + " IN (SELECT " + key + " FROM " + target;
    append_where(sql, filter, dialect, detail::format("the filter on '{}'", table));
    order_and_limit(sql);
    sql.text += ")";
    return sql;
}

std::string insert_row_sql(Dialect dialect, std::string_view schema, std::string_view table,
                           const std::vector<std::string>& columns) {
    std::string sql = "INSERT INTO " + qualified_table(schema, table, dialect);
    if (columns.empty()) {
        return sql + (dialect == Dialect::sqlite ? " DEFAULT VALUES" : " () VALUES ()");
    }
    std::string values;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        sql += i == 0 ? " (" : ", ";
        values += i == 0 ? "?" : ", ?";
        sql += quote_identifier(columns[i], dialect);
    }
    return sql + ") VALUES (" + values + ")";
}

std::int64_t for_each_row(driver::Connection& connection, const Model* model,
                          std::string_view table, const std::vector<std::string>& columns,
                          const RowFilter& filter, const ReadOptions& options,
                          RowVisitor visit) {
    const Read read = plan_read(connection, model, table, columns, filter, options,
                                "for_each_row()");
    return on_target(connection, read.access, [&] {
        auto stmt = connection.prepare_cached(read.sql.text);
        bind_params(*stmt, read.sql.params);
        const RowView row(*stmt, read.columns, read.mapped, read.access.shown);
        std::int64_t  seen = 0;
        while (stmt->step()) {
            ++seen;
            if (!visit.call(visit.callable, row)) {
                break;
            }
        }
        return seen;
    });
}

} // namespace detail

namespace where {

RowFilter all() {
    RowFilterNode node;
    node.op = RowFilterOp::all;
    return make_filter(std::move(node));
}

RowFilter in(std::string_view column, std::vector<Value> values) {
    return detail::in_filter(column, std::move(values));
}

RowFilter is_null(std::string_view column) {
    RowFilterNode node;
    node.op     = RowFilterOp::is_null;
    node.column = std::string(column);
    return make_filter(std::move(node));
}

RowFilter is_not_null(std::string_view column) {
    RowFilterNode node;
    node.op     = RowFilterOp::is_not_null;
    node.column = std::string(column);
    return make_filter(std::move(node));
}

RowFilter starts_with(std::string_view column, std::string_view prefix) {
    RowFilterNode node;
    node.op     = RowFilterOp::starts_with;
    node.column = std::string(column);
    node.values.emplace_back(std::string(prefix));
    return make_filter(std::move(node));
}

} // namespace where

namespace {

/// `lhs` and `rhs` under one n-ary `op`: the operands of either that is
/// already one, merged, rather than a node over the two.
[[nodiscard]] RowFilter combine(RowFilterOp op, const RowFilter& lhs, const RowFilter& rhs) {
    // Taken first, and under its own lock: `rhs` may share a list with `lhs`,
    // or be it.
    std::vector<RowFilterPtr> added;
    if (is(rhs, op)) {
        {
            const auto&           right = *rhs.node();
            const std::lock_guard guard(right.operands->lock);
            const auto&           items = right.operands->items;
            added.assign(items.begin(),
                         items.begin() + static_cast<std::ptrdiff_t>(right.operand_count));
        }
        for (auto& operand : added) {
            operand = operand_of(operand);
        }
    } else {
        added.push_back(operand_of(rhs.node()));
    }
    RowFilterNode node;
    node.op = op;
    if (is(lhs, op)) {
        const auto& left      = *lhs.node();
        const auto  copy_left = [&left](const std::vector<RowFilterPtr>& items) {
            const auto end  = items.begin() + static_cast<std::ptrdiff_t>(left.operand_count);
            auto       copy = std::make_shared<RowFilterOperands>();
            copy->items.assign(items.begin(), end);
            return copy;
        };
        {
            // A list only grows: one already holding more than `lhs` counts
            // never takes an append from it, so it is copied at once, with
            // no search and no `append_lock()`.
            const std::lock_guard guard(left.operands->lock);
            if (left.operands->items.size() != left.operand_count) {
                node.operands = copy_left(left.operands->items);
            }
        }
        if (node.operands == nullptr) {
            // An operator node may reach the list `lhs` holds, and appended
            // to it would make that list hold itself: `a || !a`, `a || (a &&
            // z)`. Asked before the list's lock is taken, and under
            // `append_lock()` until the append is made. A leaf reaches no
            // list, and leaves alone are appended under the list's lock only.
            const bool leaves = std::ranges::none_of(added, [](const RowFilterPtr& operand) {
                return operand->operands != nullptr;
            });
            std::unique_lock<std::mutex> serial;
            if (!leaves) {
                serial = std::unique_lock(append_lock());
            }
            const bool            appendable = leaves || !may_hold(added, left.operands.get());
            const std::lock_guard guard(left.operands->lock);
            auto&                 items = left.operands->items;
            if (appendable && items.size() == left.operand_count) {
                // Nothing has been appended past `lhs`: append here, and share.
                items.insert(items.end(), added.begin(), added.end());
                node.operands      = left.operands;
                node.operand_count = items.size();
                return make_filter(std::move(node));
            }
            node.operands = copy_left(items);
        }
    } else {
        node.operands = std::make_shared<RowFilterOperands>();
        node.operands->items.push_back(operand_of(lhs.node()));
    }
    node.operands->items.insert(node.operands->items.end(), added.begin(), added.end());
    node.operand_count = node.operands->items.size();
    return make_filter(std::move(node));
}

} // namespace

RowFilter operator&&(const RowFilter& lhs, const RowFilter& rhs) {
    // Empty and all are both the identity; kept apart only so that a write
    // can tell a filter that says "every row" from one that says nothing.
    if (lhs.empty() || is(lhs, RowFilterOp::all)) {
        return rhs.empty() ? lhs : rhs;
    }
    if (rhs.empty() || is(rhs, RowFilterOp::all)) {
        return lhs;
    }
    return combine(RowFilterOp::and_, lhs, rhs);
}

RowFilter operator||(const RowFilter& lhs, const RowFilter& rhs) {
    if (lhs.empty()) {
        return rhs;
    }
    if (rhs.empty()) {
        return lhs;
    }
    if (is(lhs, RowFilterOp::all)) {
        return lhs;
    }
    if (is(rhs, RowFilterOp::all)) {
        return rhs;
    }
    return combine(RowFilterOp::or_, lhs, rhs);
}

RowFilter operator!(const RowFilter& operand) {
    if (operand.empty()) {
        return operand;
    }
    RowFilterNode node;
    switch (operand.node()->op) {
        case RowFilterOp::all:  node.op = RowFilterOp::none; break;
        case RowFilterOp::none: node.op = RowFilterOp::all; break;
        default:
            node.op       = RowFilterOp::not_;
            node.operands = std::make_shared<RowFilterOperands>();
            node.operands->items.push_back(operand_of(operand.node()));
            node.operand_count = 1;
            break;
    }
    return make_filter(std::move(node));
}

// ---------------------------------------------------------------------------
// Rows read
// ---------------------------------------------------------------------------

namespace {

[[nodiscard]] std::optional<std::size_t> index_in(const std::vector<std::string>& columns,
                                                  std::string_view name) noexcept {
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (detail::same_name(columns[i], name)) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace

std::optional<std::size_t> RowSet::column_index(std::string_view name) const noexcept {
    return index_in(columns, name);
}

std::size_t RowView::size() const noexcept {
    return columns_->size();
}

std::optional<std::size_t> RowView::column_index(std::string_view name) const noexcept {
    return index_in(*columns_, name);
}

int RowView::at(std::size_t index) const {
    if (index >= columns_->size()) {
        throw std::out_of_range(detail::format(
            "schemata: column {} of a row of {} column(s)", index, columns_->size()));
    }
    return static_cast<int>(index);
}

bool RowView::is_null(std::size_t index) const {
    return statement_->is_null(at(index));
}

std::int64_t RowView::get_int64(std::size_t index) const {
    return statement_->get_int64(at(index));
}

double RowView::get_double(std::size_t index) const {
    return statement_->get_double(at(index));
}

std::string_view RowView::get_text(std::size_t index) const {
    return statement_->get_text_view(at(index));
}

std::span<const std::byte> RowView::get_blob(std::size_t index) const {
    return statement_->get_blob_view(at(index));
}

Value RowView::get_value(std::size_t index) const {
    const int   i      = at(index);
    const auto* column = index < mapped_->size() ? (*mapped_)[index] : nullptr;
    return cell_value(*statement_, i, column, table_);
}

// ---------------------------------------------------------------------------
// Reads
// ---------------------------------------------------------------------------

namespace {

[[nodiscard]] RowSet read_rows(driver::Connection& connection, const Model* model,
                            std::string_view table, const std::vector<std::string>& columns,
                            const RowFilter& filter, const ReadOptions& options) {
    Read read = plan_read(connection, model, table, columns, filter, options, "select_rows()");
    RowSet out;
    out.rows = on_target(connection, read.access, [&] {
        auto stmt = connection.prepare_cached(read.sql.text);
        bind_params(*stmt, read.sql.params);
        std::vector<std::vector<Value>> rows;
        const int width = static_cast<int>(read.columns.size());
        while (stmt->step()) {
            std::vector<Value> row;
            row.reserve(read.columns.size());
            for (int i = 0; i < width; ++i) {
                row.push_back(cell_value(*stmt, i, read.mapped[static_cast<std::size_t>(i)],
                                         read.access.shown));
            }
            rows.push_back(std::move(row));
        }
        return rows;
    });
    out.columns = std::move(read.columns);
    return out;
}

[[nodiscard]] std::int64_t count_matching(driver::Connection& connection, const Model* model,
                                 std::string_view table, const RowFilter& filter,
                                 const TableTarget& target) {
    const Access access = settle(connection, model, table, target, "count_rows()");
    check_filter(access, filter);
    const auto sql = detail::count_rows_sql(connection.dialect(), access.target.name,
                                            access.table, filter);
    require_parameter_room(connection, access, sql);
    return on_target(connection, access, [&] {
        auto stmt = connection.prepare_cached(sql.text);
        bind_params(*stmt, sql.params);
        std::int64_t rows = 0;
        while (stmt->step()) {
            rows = stmt->get_int64(0);
        }
        return rows;
    });
}

[[nodiscard]] Value largest(driver::Connection& connection, const Model* model,
                            std::string_view table, std::string_view column,
                            const RowFilter& filter, const TableTarget& target) {
    const Access  access = settle(connection, model, table, target, "max_of()");
    const Column* typed  = check_column(access, column, "the column name");
    check_filter(access, filter);
    const auto sql = detail::max_of_sql(connection.dialect(), access.target.name, access.table,
                                        column, filter);
    require_parameter_room(connection, access, sql);
    return on_target(connection, access, [&] {
        auto stmt = connection.prepare_cached(sql.text);
        bind_params(*stmt, sql.params);
        Value out;
        while (stmt->step()) {
            out = cell_value(*stmt, 0, typed, access.shown);
        }
        return out;
    });
}

[[nodiscard]] bool is_summable(ColumnType type) noexcept {
    return is_integer(type) || type == ColumnType::real32 || type == ColumnType::real ||
           type == ColumnType::decimal;
}

[[nodiscard]] std::string_view aggregate_word(RowAggregateKind kind) noexcept {
    switch (kind) {
        case RowAggregateKind::sum: return "SUM";
        case RowAggregateKind::count: return "COUNT";
        case RowAggregateKind::min: return "MIN";
        case RowAggregateKind::max: return "MAX";
    }
    return "?";
}

[[nodiscard]] RowSet aggregate(driver::Connection& connection, const Model& model,
                               std::string_view table, const std::vector<std::string>& groups,
                               const std::vector<RowAggregate>& aggregates,
                               const RowFilter& filter, const TableTarget& target) {
    const Access access = settle(connection, &model, table, target, "aggregate_rows()");
    if (access.modelled == nullptr) {
        throw query_build_error(detail::format(
            "schemata: {} needs a model holding the table, which types each cell; the "
            "model holds no table '{}'",
            access.call, detail::before_nul(table)));
    }
    if (groups.empty() && aggregates.empty()) {
        throw query_build_error(detail::format(
            "schemata: {} names neither group columns nor aggregates, so there is nothing "
            "to read",
            access.call));
    }

    RowSet out;
    // Each cell's column, typed as it is read: a copy of the model's column,
    // its type that of the value the engine hands back. Null for a COUNT.
    std::vector<std::optional<Column>> typed;
    for (const auto& name : groups) {
        const Column* column = check_column(access, name, "a group column name");
        typed.emplace_back(*column);
        out.columns.push_back(name);
    }
    detail::require_distinct(groups, "the group columns", access.shown);

    for (const RowAggregate& term : aggregates) {
        const std::string_view word = aggregate_word(term.kind);
        if (term.column.empty()) {
            if (term.kind != RowAggregateKind::count) {
                throw query_build_error(detail::format(
                    "schemata: {} has a {} naming no column; only COUNT counts rows (*)",
                    access.call, word));
            }
            typed.emplace_back(std::nullopt);
            out.columns.push_back("COUNT(*)");
            continue;
        }
        const Column* column = check_column(access, term.column, "an aggregate's column name");
        out.columns.push_back(detail::format("{}({})", word, term.column));
        switch (term.kind) {
            case RowAggregateKind::count: typed.emplace_back(std::nullopt); break;
            case RowAggregateKind::min:
            case RowAggregateKind::max: typed.emplace_back(*column); break;
            case RowAggregateKind::sum: {
                if (!is_summable(column->type)) {
                    throw query_build_error(detail::format(
                        "schemata: {} sums '{}', which is not numeric. SUM takes an integer, "
                        "FLOAT, DOUBLE or DECIMAL column",
                        access.call, column->name));
                }
                // As the typed query's sum() reads its total: an integer one
                // as an integer, exact, though the MySQL family hands it back
                // as DECIMAL; a DECIMAL one as a DECIMAL; any other a double.
                Column total = *column;
                total.type   = is_integer(column->type)              ? ColumnType::int64
                               : column->type == ColumnType::decimal ? ColumnType::decimal
                                                                     : ColumnType::real;
                typed.emplace_back(std::move(total));
                break;
            }
        }
    }

    check_filter(access, filter);
    const auto sql = detail::aggregate_rows_sql(connection.dialect(), access.target.name,
                                                access.table, groups, aggregates, filter);
    require_parameter_room(connection, access, sql);

    out.rows = on_target(connection, access, [&] {
        auto stmt = connection.prepare_cached(sql.text);
        bind_params(*stmt, sql.params);
        std::vector<std::vector<Value>> rows;
        const int width = static_cast<int>(typed.size());
        while (stmt->step()) {
            if (groups.empty() && stmt->get_int64(width) == 0) {
                continue; // No row matched: the engines' one row of NULLs is no group.
            }
            std::vector<Value> row;
            row.reserve(typed.size());
            for (int i = 0; i < width; ++i) {
                const auto& column = typed[static_cast<std::size_t>(i)];
                if (column.has_value()) {
                    row.push_back(cell_value(*stmt, i, &*column, access.shown));
                } else {
                    row.emplace_back(stmt->get_int64(i));
                }
            }
            rows.push_back(std::move(row));
        }
        return rows;
    });
    return out;
}

// ---------------------------------------------------------------------------
// Writes
// ---------------------------------------------------------------------------

/// Run one statement that returns no rows.
void send(driver::Connection& connection, const SqlFragment& sql) {
    auto stmt = connection.prepare_cached(sql.text);
    bind_params(*stmt, sql.params);
    while (stmt->step()) {
    }
}

/// `PRAGMA "aux".name("t")`: a schema-qualified SQLite pragma names the
/// schema before the pragma, not inside its argument. The schema branch is
/// unreachable while SQLite refuses target schemas.
[[nodiscard]] std::string sqlite_pragma(const Access& access, std::string_view pragma) {
    std::string sql = "PRAGMA ";
    if (!access.target.name.empty()) {
        sql += quote_identifier(access.target.name, Dialect::sqlite);
        sql += '.';
    }
    sql += pragma;
    sql += '(';
    sql += quote_identifier(access.table, Dialect::sqlite);
    sql += ')';
    return sql;
}

/// The column the engine fills with a generated key, as the engine describes
/// the table: an AUTO_INCREMENT column on the MySQL family, a rowid alias on
/// SQLite. Asked once per connection, table and target schema.
[[nodiscard]] std::optional<std::string> generated_key(driver::Connection& connection,
                                                       const Access&       access) {
    if (access.modelled != nullptr) {
        for (const Column& column : access.modelled->columns) {
            if (column.identity) {
                return column.name;
            }
        }
        return std::nullopt;
    }

    auto&      facts = detail::session_facts(connection);
    const auto known = std::pair{access.target.name, access.table};
    if (const auto found = facts.generated_keys.find(known);
        found != facts.generated_keys.end()) {
        return found->second;
    }

    const Dialect              dialect = connection.dialect();
    const auto                 table   = detail::qualified_table(access, dialect);
    std::optional<std::string> key;
    bool                       found_table = false;

    // By name: the servers and SQLite versions differ in what else they report.
    const auto column_of = [](const driver::Statement& stmt, std::string_view wanted) {
        for (int i = 0; i < stmt.column_count(); ++i) {
            if (detail::same_name(stmt.column_name(i), wanted)) {
                return i;
            }
        }
        return -1;
    };

    if (dialect == Dialect::sqlite) {
        // A rowid alias is a table's one primary-key column declared exactly
        // INTEGER -- not INT, not BIGINT -- in a rowid table, and not
        // INTEGER PRIMARY KEY DESC. The last two give the key an index of its
        // own, which index_list reports with the origin 'pk'.
        auto info = connection.prepare(sqlite_pragma(access, "table_info"));
        const int name_at = column_of(*info, "name");
        const int type_at = column_of(*info, "type");
        const int pk_at   = column_of(*info, "pk");
        int       keys    = 0;
        std::string candidate;
        while (info->step()) {
            found_table = true;
            if (info->get_int64(pk_at) > 0) {
                ++keys;
                if (detail::same_name(info->get_string(type_at), "INTEGER")) {
                    candidate = info->get_string(name_at);
                }
            }
        }
        if (keys == 1 && !candidate.empty()) {
            auto      indexes   = connection.prepare(sqlite_pragma(access, "index_list"));
            const int origin_at = column_of(*indexes, "origin");
            bool      own_index = false;
            while (indexes->step()) {
                if (origin_at >= 0 && indexes->get_string(origin_at) == "pk") {
                    own_index = true;
                }
            }
            if (!own_index) {
                key = candidate;
            }
        }
    } else {
        // SHOW COLUMNS rather than information_schema, as SHOW INDEX is used
        // for the unique keys: it finds the table as a statement would, a
        // TEMPORARY one first, by its exact name.
        auto      stmt     = connection.prepare("SHOW COLUMNS FROM " + table);
        const int field_at = column_of(*stmt, "Field");
        const int extra_at = column_of(*stmt, "Extra");
        found_table        = true;
        while (stmt->step()) {
            if (field_at < 0 || extra_at < 0 || stmt->is_null(extra_at)) {
                continue;
            }
            auto extra = stmt->get_string(extra_at);
            std::transform(extra.begin(), extra.end(), extra.begin(), [](char c) {
                return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
            });
            if (extra.find("auto_increment") != std::string::npos) {
                key = stmt->get_string(field_at);
            }
        }
    }

    if (found_table) {
        try {
            facts.generated_keys.emplace(known, key);
        } catch (...) {
            // Not remembered: the next call asks again, which is all it costs.
        }
    }
    return key;
}

[[nodiscard]] std::optional<std::int64_t> insert_one(driver::Connection& connection,
                                                 const Model* model, std::string_view table,
                                                 const std::vector<std::string>& columns,
                                                 const std::vector<Value>&       values,
                                                 const TableTarget&              target) {
    const Access access = settle(connection, model, table, target, "insert_row()");
    std::vector<const Column*> mapped;
    for (const auto& name : columns) {
        mapped.push_back(check_column(access, name, "a column name"));
    }
    detail::require_distinct(columns, "the column list", access.shown);
    if (values.size() != columns.size()) {
        throw query_build_error(detail::format(
            "schemata: {} was given {} value(s) for {} column(s)", access.call, values.size(),
            columns.size()));
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        require_storable_value(access, values[i], mapped[i], columns[i]);
    }

    SqlFragment sql;
    sql.text   = detail::insert_row_sql(connection.dialect(), access.target.name, access.table,
                                        columns);
    sql.params = values;
    require_parameter_room(connection, access, sql);

    return on_target(connection, access, [&]() -> std::optional<std::int64_t> {
        // Asked before the INSERT, whose generated key nothing may come
        // between it and.
        const auto key = generated_key(connection, access);
        send(connection, sql);
        if (!key.has_value()) {
            return std::nullopt;
        }
        return connection.last_insert_id();
    });
}

[[nodiscard]] std::int64_t update_matching(driver::Connection& connection, const Model* model,
                                  std::string_view table, const ColumnValues& set,
                                  const RowFilter& filter, const TableTarget& target) {
    const Access access = settle(connection, model, table, target, "update_rows()");
    if (set.empty()) {
        throw query_build_error(
            detail::format("schemata: {} assigns no columns", access.call));
    }
    std::vector<std::string> names;
    for (const auto& [name, value] : set) {
        const Column* column = check_column(access, name, "an assigned column name");
        require_storable_value(access, value, column, name);
        names.push_back(name);
    }
    detail::require_distinct(names, "the assigned columns", access.shown);
    check_filter(access, filter);
    require_condition(access, filter);

    const auto sql = detail::update_rows_sql(connection.dialect(), access.target.name,
                                             access.table, set, filter);
    require_parameter_room(connection, access, sql);
    return on_target(connection, access, [&] {
        send(connection, sql);
        return connection.matched_rows();
    });
}

[[nodiscard]] std::int64_t delete_matching(driver::Connection& connection, const Model* model,
                                  std::string_view table, const RowFilter& filter,
                                  const TableTarget& target) {
    const Access access = settle(connection, model, table, target, "delete_rows()");
    check_filter(access, filter);
    require_condition(access, filter);
    const auto sql = detail::delete_rows_sql(connection.dialect(), access.target.name,
                                             access.table, filter);
    require_parameter_room(connection, access, sql);
    return on_target(connection, access, [&] {
        send(connection, sql);
        return connection.affected_rows();
    });
}

/// What a limited delete on SQLite picks its rows by: the rowid, under the
/// first of its three names no column takes, or a WITHOUT ROWID table's
/// primary-key columns.
///
/// Also refuses an order column the table does not have: SQLite reads an
/// unknown double-quoted name as a string literal, so `ORDER BY "nope"` would
/// order by a constant and delete whichever rows it met first.
[[nodiscard]] std::vector<std::string> sqlite_row_key(driver::Connection&         connection,
                                                      const Access&               access,
                                                      const std::vector<OrderBy>& order) {
    const auto table = detail::qualified_table(access, Dialect::sqlite);
    std::vector<std::string> names;
    std::vector<std::pair<std::int64_t, std::string>> keys;
    {
        auto info    = connection.prepare(sqlite_pragma(access, "table_info"));
        int  name_at = -1;
        int  pk_at   = -1;
        for (int i = 0; i < info->column_count(); ++i) {
            if (detail::same_name(info->column_name(i), "name")) {
                name_at = i;
            } else if (detail::same_name(info->column_name(i), "pk")) {
                pk_at = i;
            }
        }
        while (info->step()) {
            if (name_at < 0 || pk_at < 0) {
                continue;
            }
            names.push_back(info->get_string(name_at));
            if (const auto position = info->get_int64(pk_at); position > 0) {
                keys.emplace_back(position, names.back());
            }
        }
    }
    if (names.empty()) {
        // No such table: the statement itself names that, as the plain delete does.
        return {"rowid"};
    }
    for (const OrderBy& by : order) {
        const bool known = std::any_of(names.begin(), names.end(), [&](const std::string& n) {
            return detail::same_name(n, by.column);
        });
        const bool rowid = detail::same_name(by.column, "rowid") ||
                           detail::same_name(by.column, "_rowid_") ||
                           detail::same_name(by.column, "oid");
        if (!known && !rowid) {
            throw query_build_error(detail::format(
                "schemata: {} is ordered by '{}', and the table has no such column",
                access.call, detail::before_nul(by.column)));
        }
    }

    for (const std::string_view alias : {"rowid", "_rowid_", "oid"}) {
        const bool taken = std::any_of(names.begin(), names.end(), [&](const std::string& n) {
            return detail::same_name(n, alias);
        });
        if (taken) {
            continue;
        }
        try {
            // Prepared, never stepped: a WITHOUT ROWID table has no rowid to name.
            (void)connection.prepare("SELECT " + std::string(alias) + " FROM " + table +
                                     " LIMIT 0");
            return {std::string(alias)};
        } catch (const database_error&) {
            break;
        }
    }

    if (keys.empty()) {
        throw query_build_error(detail::format(
            "schemata: {} with a limit has no way to name a row: its columns take every name "
            "of the rowid (rowid, _rowid_, oid) and it has no primary key",
            access.call));
    }
    std::sort(keys.begin(), keys.end());
    std::vector<std::string> out;
    for (auto& [position, name] : keys) {
        out.push_back(std::move(name));
    }
    return out;
}

[[nodiscard]] std::int64_t delete_limited(driver::Connection& connection, const Model* model,
                                          std::string_view table, const RowFilter& filter,
                                          const DeleteLimit& limit, const TableTarget& target) {
    const Access access = settle(connection, model, table, target, "delete_rows()");
    if (limit.limit == 0) {
        throw query_build_error(detail::format(
            "schemata: {} was given a limit of 0, which would delete nothing. A limit is the "
            "most rows one call deletes; the plain delete_rows() has none.",
            access.call));
    }
    check_filter(access, filter);
    require_condition(access, filter);

    std::vector<OrderBy> order = limit.order_by;
    for (const OrderBy& by : order) {
        (void)check_column(access, by.column, "an order_by column name");
    }
    if (order.empty() && access.modelled != nullptr) {
        for (const Column* key : access.modelled->key_columns()) {
            order.push_back(OrderBy::asc(key->name));
        }
    }
    constexpr auto most  = static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max());
    const auto     count = static_cast<std::int64_t>(std::min(limit.limit, most));

    return on_target(connection, access, [&] {
        const Dialect dialect = connection.dialect();
        const auto    row_key = dialect == Dialect::sqlite ? sqlite_row_key(connection, access, order)
                                                           : std::vector<std::string>{};
        const auto sql = detail::delete_rows_sql(dialect, access.target.name, access.table,
                                                 filter, order, count, row_key);
        require_parameter_room(connection, access, sql);
        send(connection, sql);
        return connection.affected_rows();
    });
}

} // namespace

RowSet select_rows(driver::Connection& connection, std::string_view table,
                   const std::vector<std::string>& columns, const RowFilter& filter,
                   const ReadOptions& options) {
    return read_rows(connection, nullptr, table, columns, filter, options);
}

RowSet select_rows(driver::Connection& connection, const Model& model, std::string_view table,
                   const std::vector<std::string>& columns, const RowFilter& filter,
                   const ReadOptions& options) {
    return read_rows(connection, &model, table, columns, filter, options);
}

std::int64_t count_rows(driver::Connection& connection, std::string_view table,
                        const RowFilter& filter, const TableTarget& target) {
    return count_matching(connection, nullptr, table, filter, target);
}

std::int64_t count_rows(driver::Connection& connection, const Model& model,
                        std::string_view table, const RowFilter& filter,
                        const TableTarget& target) {
    return count_matching(connection, &model, table, filter, target);
}

Value max_of(driver::Connection& connection, std::string_view table, std::string_view column,
             const RowFilter& filter, const TableTarget& target) {
    return largest(connection, nullptr, table, column, filter, target);
}

Value max_of(driver::Connection& connection, const Model& model, std::string_view table,
             std::string_view column, const RowFilter& filter, const TableTarget& target) {
    return largest(connection, &model, table, column, filter, target);
}

RowSet aggregate_rows(driver::Connection& connection, const Model& model, std::string_view table,
                      const std::vector<std::string>&  group_columns,
                      const std::vector<RowAggregate>& aggregates, const RowFilter& filter,
                      const TableTarget& target) {
    return aggregate(connection, model, table, group_columns, aggregates, filter, target);
}

std::optional<std::int64_t> insert_row(driver::Connection& connection, std::string_view table,
                                       const std::vector<std::string>& columns,
                                       const std::vector<Value>&       values,
                                       const TableTarget&              target) {
    return insert_one(connection, nullptr, table, columns, values, target);
}

std::optional<std::int64_t> insert_row(driver::Connection& connection, const Model& model,
                                       std::string_view table,
                                       const std::vector<std::string>& columns,
                                       const std::vector<Value>&       values,
                                       const TableTarget&              target) {
    return insert_one(connection, &model, table, columns, values, target);
}

std::int64_t update_rows(driver::Connection& connection, std::string_view table,
                         const ColumnValues& set, const RowFilter& filter,
                         const TableTarget& target) {
    return update_matching(connection, nullptr, table, set, filter, target);
}

std::int64_t update_rows(driver::Connection& connection, const Model& model,
                         std::string_view table, const ColumnValues& set,
                         const RowFilter& filter, const TableTarget& target) {
    return update_matching(connection, &model, table, set, filter, target);
}

std::int64_t delete_rows(driver::Connection& connection, std::string_view table,
                         const RowFilter& filter, const TableTarget& target) {
    return delete_matching(connection, nullptr, table, filter, target);
}

std::int64_t delete_rows(driver::Connection& connection, const Model& model,
                         std::string_view table, const RowFilter& filter,
                         const TableTarget& target) {
    return delete_matching(connection, &model, table, filter, target);
}

std::int64_t delete_rows(driver::Connection& connection, std::string_view table,
                         const RowFilter& filter, const DeleteLimit& limit,
                         const TableTarget& target) {
    return delete_limited(connection, nullptr, table, filter, limit, target);
}

std::int64_t delete_rows(driver::Connection& connection, const Model& model,
                         std::string_view table, const RowFilter& filter,
                         const DeleteLimit& limit, const TableTarget& target) {
    return delete_limited(connection, &model, table, filter, limit, target);
}

// ---------------------------------------------------------------------------
// Joins by name
// ---------------------------------------------------------------------------

namespace {

/// One side of a join, settled: its table, the name filters call it by, the
/// letter the statement calls it by, and its columns.
struct JoinSideRead {
    Access                     access;
    std::string                alias;
    char                       letter = 'l';
    std::string                quoted_letter;
    std::vector<std::string>   columns;
    std::vector<const Column*> mapped;
};

/// A join read, settled: both sides, the result's columns as
/// `"<alias>.<column>"`, the model's column for each, and the statement.
struct JoinRead {
    JoinSideRead               left;
    JoinSideRead               right;
    std::string                call;
    std::string                shown;
    std::vector<std::string>   columns;
    std::vector<const Column*> mapped;
    SqlFragment                sql;
};

[[nodiscard]] JoinSideRead settle_side(driver::Connection& connection, const Model* model,
                                       const JoinTable& side, char letter,
                                       std::string_view which, std::string_view call) {
    JoinSideRead out;
    out.access        = settle(connection, model, side.table, side.target, call);
    out.letter        = letter;
    out.quoted_letter = quote_identifier(std::string(1, letter), connection.dialect());
    out.alias         = side.alias.empty() ? side.table : side.alias;
    detail::require_quotable(out.alias, detail::format("{}'s {} alias", call, which));
    if (out.alias.find('.') != std::string::npos) {
        throw query_build_error(detail::format(
            "schemata: {} calls its {} side '{}', which holds a dot, so '{}.column' could "
            "not say where the side's name ends; give the side an alias without one "
            "(JoinTable::alias)",
            call, which, out.alias, out.alias));
    }

    const Access& access = out.access;
    if (side.columns.empty()) {
        if (access.modelled == nullptr) {
            throw query_build_error(detail::format(
                "schemata: {} names no columns for its {} side. Without a model holding the "
                "table there is no list to read, and SELECT * would read whatever the table "
                "has today into positions written against the columns it had before. Name "
                "the columns.",
                access.call, which));
        }
        for (const Column& column : access.modelled->columns) {
            out.columns.push_back(column.name);
            out.mapped.push_back(&column);
        }
    } else {
        out.columns = side.columns;
        for (const auto& name : side.columns) {
            out.mapped.push_back(check_column(access, name, "a column name"));
        }
        detail::require_distinct(side.columns, "the column list", access.shown);
    }
    return out;
}

/// A column a filter, an order or `on_filter` names, as SQL: `l`.`c` or
/// `r`.`c`. See `JoinSpec` for the naming.
[[nodiscard]] std::string join_column(const JoinRead& read, std::string_view name,
                                      Dialect dialect, std::string_view what) {
    const auto dot = name.find('.');
    if (dot != std::string_view::npos) {
        const auto qualifier = name.substr(0, dot);
        const auto column    = name.substr(dot + 1);
        for (const JoinSideRead* side : {&read.left, &read.right}) {
            if (detail::same_name(qualifier, side->alias)) {
                (void)check_column(side->access, column, what);
                return side->quoted_letter + "." + quote_identifier(column, dialect);
            }
        }
        throw query_build_error(detail::format(
            "schemata: {} names '{}', whose qualifier '{}' is neither side of the join; "
            "name a column as '{}.column' or '{}.column'",
            read.call, detail::before_nul(name), detail::before_nul(qualifier),
            read.left.alias, read.right.alias));
    }

    detail::require_quotable(name, detail::format("{} in {}", what, read.call));
    const Table* left  = read.left.access.modelled;
    const Table* right = read.right.access.modelled;
    if (left != nullptr && right != nullptr) {
        const bool on_left  = detail::mapped_column(*left, name) != nullptr;
        const bool on_right = detail::mapped_column(*right, name) != nullptr;
        if (on_left != on_right) {
            const JoinSideRead& side = on_left ? read.left : read.right;
            return side.quoted_letter + "." + quote_identifier(name, dialect);
        }
        if (!on_left) {
            throw query_build_error(detail::format(
                "schemata: the model maps no column '{}' on '{}' or on '{}'", name,
                read.left.access.shown, read.right.access.shown));
        }
    }
    throw query_build_error(detail::format(
        "schemata: {} names the column '{}' without saying which side it is on, which is "
        "ambiguous; name it as '{}.{}' or '{}.{}'",
        read.call, name, read.left.alias, name, read.right.alias, name));
}

/// A filter over the join as SQL, without `WHERE`; empty for an empty filter
/// and for `where::all()`.
[[nodiscard]] SqlFragment join_filter_sql(const JoinRead& read, const RowFilter& filter,
                                          Dialect dialect, std::string_view what) {
    if (filter.empty() || filter.node()->op == RowFilterOp::all) {
        return {};
    }
    const std::function<std::string(const std::string&)> resolve =
        [&](const std::string& name) { return join_column(read, name, dialect, what); };
    FilterEmitter emitter{dialect, what, {}, &resolve};
    emitter.write(*filter.node());
    return std::move(emitter.out);
}

[[nodiscard]] JoinRead plan_join(driver::Connection& connection, const Model* model,
                                 const JoinSpec& join, const RowFilter& filter,
                                 const JoinReadOptions& options, std::string_view call) {
    const Dialect dialect = connection.dialect();

    JoinRead read;
    read.left  = settle_side(connection, model, join.left, 'l', "left", call);
    read.right = settle_side(connection, model, join.right, 'r', "right", call);
    read.shown = detail::format("{} JOIN {}", read.left.access.shown, read.right.access.shown);
    read.call  = detail::format("{} on '{}'", call, read.shown);

    if (detail::same_name(read.left.alias, read.right.alias)) {
        throw query_build_error(detail::format(
            "schemata: both sides of {} are called '{}', so '{}.column' could mean either; "
            "give one side an alias (JoinTable::alias)",
            read.call, read.left.alias, read.left.alias));
    }
    if (join.on.empty()) {
        throw query_build_error(detail::format(
            "schemata: {} has no ON condition; pass the column equalities that relate the "
            "two sides (JoinSpec::on)",
            read.call));
    }

    for (const JoinSideRead* side : {&read.left, &read.right}) {
        for (std::size_t i = 0; i < side->columns.size(); ++i) {
            read.columns.push_back(side->alias + "." + side->columns[i]);
            read.mapped.push_back(side->mapped[i]);
        }
    }

    SqlFragment& sql = read.sql;
    sql.text         = "SELECT ";
    bool first       = true;
    for (const JoinSideRead* side : {&read.left, &read.right}) {
        for (std::size_t i = 0; i < side->columns.size(); ++i) {
            detail::append_join_column(sql, first, side->quoted_letter, side->columns[i],
                                       side->letter, i, dialect);
        }
    }

    SqlFragment on;
    for (std::size_t i = 0; i < join.on.size(); ++i) {
        (void)check_column(read.left.access, join.on[i].left, "an ON column name");
        (void)check_column(read.right.access, join.on[i].right, "an ON column name");
        on.text += i == 0 ? "" : " AND ";
        on.text += read.left.quoted_letter + "." + quote_identifier(join.on[i].left, dialect);
        on.text += " = ";
        on.text += read.right.quoted_letter + "." + quote_identifier(join.on[i].right, dialect);
    }
    auto extra = join_filter_sql(read, join.on_filter, dialect, "the join's on_filter");
    if (!extra.text.empty()) {
        on.text += " AND (" + extra.text + ")";
        on.params.insert(on.params.end(), std::make_move_iterator(extra.params.begin()),
                         std::make_move_iterator(extra.params.end()));
    }
    detail::append_join_from(
        sql, detail::qualified_table(read.left.access, dialect) + " AS " + read.left.quoted_letter,
        join.kind,
        detail::qualified_table(read.right.access, dialect) + " AS " + read.right.quoted_letter,
        on);

    auto where = join_filter_sql(read, filter, dialect, "a filter's column name");
    if (!where.text.empty()) {
        sql.text += " WHERE " + where.text;
        sql.params.insert(sql.params.end(), std::make_move_iterator(where.params.begin()),
                          std::make_move_iterator(where.params.end()));
    }

    std::vector<std::string> order;
    for (const OrderBy& by : options.order_by) {
        order.push_back(join_column(read, by.column, dialect, "an order_by column name") +
                        (by.descending ? " DESC" : " ASC"));
    }
    if (order.empty()) {
        for (const JoinSideRead* side : {&read.left, &read.right}) {
            if (side->access.modelled == nullptr) {
                continue;
            }
            for (const Column* key : side->access.modelled->key_columns()) {
                order.push_back(side->quoted_letter + "." +
                                quote_identifier(key->name, dialect) + " ASC");
            }
        }
    }
    for (std::size_t i = 0; i < order.size(); ++i) {
        sql.text += i == 0 ? " ORDER BY " : ", ";
        sql.text += order[i];
    }
    append_paging(sql, dialect, options.limit, options.offset);

    require_parameter_room(connection, read.left.access, sql);
    return read;
}

/// Run `body` against both sides' target schemas, as `on_target()` does one.
template <typename Body>
auto on_targets(driver::Connection& connection, const JoinRead& read, Body&& body) {
    detail::require_target(connection, read.left.access);
    detail::require_target(connection, read.right.access);
    try {
        return body();
    } catch (const database_error& e) {
        detail::refuse_lost_target(connection, read.left.access, e.native_code());
        detail::refuse_lost_target(connection, read.right.access, e.native_code());
        throw;
    }
}

[[nodiscard]] JoinRowSet read_joined(driver::Connection& connection, const Model* model,
                                     const JoinSpec& join, const RowFilter& filter,
                                     const JoinReadOptions& options) {
    JoinRead   read = plan_join(connection, model, join, filter, options, "select_rows()");
    JoinRowSet out;
    out.rows = on_targets(connection, read, [&] {
        auto stmt = connection.prepare_cached(read.sql.text);
        bind_params(*stmt, read.sql.params);
        std::vector<std::vector<Value>> rows;
        const std::size_t               width = read.columns.size();
        const std::size_t               split = read.left.columns.size();
        while (stmt->step()) {
            std::vector<Value> row;
            row.reserve(width);
            for (std::size_t i = 0; i < width; ++i) {
                const auto& shown = i < split ? read.left.access.shown : read.right.access.shown;
                row.push_back(cell_value(*stmt, static_cast<int>(i), read.mapped[i], shown));
            }
            rows.push_back(std::move(row));
        }
        return rows;
    });
    out.right_begin = read.left.columns.size();
    out.left_alias  = std::move(read.left.alias);
    out.right_alias = std::move(read.right.alias);
    out.columns     = std::move(read.columns);
    return out;
}

} // namespace

std::optional<std::size_t> JoinRowSet::column_index(JoinSide         side,
                                                    std::string_view column) const {
    const bool         left   = side == JoinSide::left;
    const std::string& alias  = left ? left_alias : right_alias;
    const std::size_t  begin  = left ? 0 : right_begin;
    const std::size_t  end    = left ? std::min(right_begin, columns.size()) : columns.size();
    const std::size_t  prefix = alias.size() + 1;
    for (std::size_t i = begin; i < end; ++i) {
        const std::string_view name = columns[i];
        if (name.size() > prefix && detail::same_name(name.substr(prefix), column)) {
            return i;
        }
    }
    return std::nullopt;
}

JoinRowSet select_rows(driver::Connection& connection, const JoinSpec& join,
                       const RowFilter& filter, const JoinReadOptions& options) {
    return read_joined(connection, nullptr, join, filter, options);
}

JoinRowSet select_rows(driver::Connection& connection, const Model& model, const JoinSpec& join,
                       const RowFilter& filter, const JoinReadOptions& options) {
    return read_joined(connection, &model, join, filter, options);
}

namespace detail {

std::int64_t for_each_joined_row(driver::Connection& connection, const Model* model,
                                 const JoinSpec& join, const RowFilter& filter,
                                 const JoinReadOptions& options, RowVisitor visit) {
    const JoinRead read = plan_join(connection, model, join, filter, options, "for_each_row()");
    return on_targets(connection, read, [&] {
        auto stmt = connection.prepare_cached(read.sql.text);
        bind_params(*stmt, read.sql.params);
        const RowView row(*stmt, read.columns, read.mapped, read.shown);
        std::int64_t  seen = 0;
        while (stmt->step()) {
            ++seen;
            if (!visit.call(visit.callable, row)) {
                break;
            }
        }
        return seen;
    });
}

} // namespace detail

} // namespace schemata
