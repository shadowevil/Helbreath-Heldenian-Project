#pragma once

// Copying a schema's tables and rows into a new schema, MySQL family only.
//
// Internal: not installed, not part of the public surface. The public faces
// are `copy_schema()` and `DiffOptions::backup_schema`.

#include <cstddef>
#include <functional>
#include <string_view>

#include <schemata/driver/driver.h>
#include <schemata/schema/manage.h>

namespace schemata::detail {

/// The longest name a MySQL-family schema may have, in characters.
inline constexpr std::size_t max_schema_name_length = 64;

/// Copy every base table of `from`, and its rows, into the new schema `to`.
///
/// `to` is created with `from`'s default character set and collation, each
/// table with `CREATE TABLE ... LIKE`, and then the rows are read from one
/// consistent snapshot and written through the client: see `copy_schema()`
/// for what that holds and does not. `to` must not exist; `from` must. Both
/// names are taken as the server has them, unchecked: the caller checks.
/// A failure after `to` was created drops it again.
CopySchemaResult copy_schema_rows(driver::Connection& connection, std::string_view from,
                                  std::string_view to);

/// For tests: called with each table's name once its rows are copied, inside
/// the snapshot's transaction. Empty outside a test.
[[nodiscard]] std::function<void(std::string_view table)>& copy_schema_hook();

/// For tests: called with a table's name and the rows of each page read by
/// its key, once the page is read. Never called for a table read in one go.
[[nodiscard]] std::function<void(std::string_view table, std::size_t rows)>& copy_page_hook();

} // namespace schemata::detail
