#pragma once

// The SQL a two-table join is built from, shared by the typed join of
// join.cpp (`JoinPlan`) and the join by name of rows.cpp (`JoinSpec`): the
// select list aliased by side and position, and the FROM ... JOIN ... ON.
//
// Internal: not installed, not part of the public surface.

#include <cstddef>
#include <string_view>

#include <schemata/query/join_kind.h>
#include <schemata/sql/dialect.h>
#include <schemata/sql/expr.h>

namespace schemata::detail {

/// Append `<qualifier>.<column> AS <side><index>` to a select list, `qualifier`
/// already quoted (a table, or a correlation name), with ", " before it unless
/// `first`, which it clears. Aliased by side and position, so two tables that
/// both have an `id` never hand back two result columns of one name, and no
/// alias is ever longer than an identifier may be.
void append_join_column(SqlFragment& out, bool& first, std::string_view qualifier,
                        std::string_view column, char side, std::size_t index,
                        Dialect dialect);

/// Append ` FROM <left> {INNER|LEFT} JOIN <right> ON <on>`, `left` and `right`
/// already written as SQL (quoted, qualified, aliased as the caller needs), and
/// `on`'s parameters after whatever `out` binds already.
void append_join_from(SqlFragment& out, std::string_view left, JoinKind kind,
                      std::string_view right, const SqlFragment& on);

} // namespace schemata::detail
