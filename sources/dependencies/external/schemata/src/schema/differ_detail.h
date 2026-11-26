#pragma once

#include <schemata/model/model.h>
#include <schemata/schema/snapshot.h>

#include <string>
#include <vector>

namespace schemata::detail {

/// Whether changing `live` into `wanted` changes what a foreign key on either
/// side of the column requires the two sides to agree on: the type,
/// signedness, length, precision, collation or identity -- anything but
/// nullability and the on-update clause.
///
/// The differ's own test for lifting a key around a column change, shared so
/// that `ensure_schema()` can refuse a change under a key it cannot lift: one
/// held by another schema.
[[nodiscard]] bool retypes_column(const Column& wanted, const SnapshotColumn& live,
                                  const Collations& aliases, Dialect dialect);

/// A model CHECK whose print the differ wants from the server: one under the
/// name of a live CHECK that reads, as the model writes it, as another rule.
/// `ensure_schema()` and `verify_schema()` build it on a temporary table and
/// put what `SHOW CREATE TABLE` prints into `SnapshotTable::canonical_checks`,
/// so a spelling the normaliser does not know the server's print of is not
/// taken for a redefinition and replaced on every run.
struct CheckToPrint {
    const Table* table = nullptr;
    std::string  live_table;  ///< the live table's name, as the snapshot spells it
    std::string  expression;  ///< as the model writes it
};

/// Every model CHECK the differ wants printed, MySQL family only; empty
/// elsewhere, and where nothing reads as redefined.
[[nodiscard]] std::vector<CheckToPrint> checks_to_print(const Model&          model,
                                                        const SchemaSnapshot& snapshot,
                                                        Dialect               dialect);

} // namespace schemata::detail
