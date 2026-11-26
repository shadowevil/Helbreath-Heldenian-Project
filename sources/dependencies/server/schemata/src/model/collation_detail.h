#pragma once

// Internal. Not installed and not part of the public interface.

#include <string>
#include <string_view>

#include <schemata/model/model.h>

namespace schemata::detail {

/// The collation the model gives a column, on this engine, or empty where the
/// model says nothing about it.
///
/// What the column declares, resolved to the engine's own name -- or, for a
/// text column that declares none in a model that gives a default
/// (`Model::default_collation`), on the MySQL family, the default's name. Text
/// is every column that carries a collation there: `CHAR`, `VARCHAR`, the
/// `TEXT` sizes and an `ENUM`.
///
/// Empty for a declared alias with no mapping for the engine, which
/// `Model::validate` refuses on its own, and for a column the model leaves to
/// whatever its table was created with. The differ's `expected_collation`
/// starts here and falls back to the live column; `Model::validate` holds the
/// two ends of a foreign key to it.
[[nodiscard]] std::string modelled_collation(const Column& column, const Collations& aliases,
                                             Dialect dialect);

/// Whether the two collations are one, as the servers compare the names:
/// without regard to ASCII case.
[[nodiscard]] bool same_collation(std::string_view a, std::string_view b);

} // namespace schemata::detail
