#pragma once

// A table the caller names, in the schema a `TableTarget` names: what the
// multi-row writes of bulk.cpp and the reads and writes by name of rows.cpp
// share -- resolving the target schema, finding it on the server once per
// connection, and quoting the two together.
//
// Internal: not installed, not part of the public surface.

#include <string>
#include <string_view>
#include <vector>

#include <schemata/driver/driver.h>
#include <schemata/model/model.h>
#include <schemata/query/table_target.h>
#include <schemata/sql/dialect.h>

#include "schema/target_schema.h"

namespace schemata::detail {

/// Two names the engines would call the same, without regard to ASCII case:
/// none of the three tells column names apart by case.
[[nodiscard]] bool same_name(std::string_view a, std::string_view b) noexcept;

/// The column of `table` the model maps under `name`, compared as
/// `same_name()` compares; null where it maps none.
[[nodiscard]] const Column* mapped_column(const Table& table, std::string_view name) noexcept;

/// Refuse, with `query_build_error`, a list naming one column twice in any
/// case. `what` is the list, for the message -- "the column list" -- and
/// `table` the table as messages name it.
void require_distinct(const std::vector<std::string>& names, std::string_view what,
                      std::string_view table);

/// A table a call names, and the schema it is in.
struct NamedTable {
    std::string table;

    /// `TableTarget::schema` as the server knows it; an empty name for the
    /// session's default schema.
    NamedSchema target;

    /// The table as messages name it: `schema.table`, or `table` alone.
    std::string shown;
};

/// Settle `target`, without the server: the physical name an alias is bound
/// to, refused with `schema_error` on SQLite or where it cannot be an
/// identifier. Sets `named.target` and `named.shown`; `named.table` is the
/// caller's to set first.
void settle_target(NamedTable& named, Dialect dialect, const TableTarget& target);

/// Refuse a target schema the server does not have, with `schema_error`.
/// Asked once per connection, and remembered until its statement cache is
/// next emptied (`SessionFacts::schemas`).
void require_target(driver::Connection& connection, const NamedTable& named);

/// Refuse, as `require_target()` does, a target schema dropped since this
/// connection found it, and forget it so the next call asks again -- where a
/// statement failed with `code`, the native code of a MySQL-family error.
/// MySQL answers a statement naming a schema that is not there with 1049;
/// MariaDB answers 1146, as for a table that is not there. Neither code says
/// which schema it means, so on either the server is asked once more, on this
/// failure path alone. Otherwise -- the schema is there -- nothing is done,
/// and the failure goes on as it came.
void refuse_lost_target(driver::Connection& connection, const NamedTable& named, int code);

/// The table, quoted, and qualified with the target schema where there is one.
[[nodiscard]] std::string qualified_table(const NamedTable& named, Dialect dialect);

/// The same, from the parts: `schema`.`table`, or the table alone where
/// `schema` is empty.
[[nodiscard]] std::string qualified_table(std::string_view schema, std::string_view table,
                                          Dialect dialect);

} // namespace schemata::detail
