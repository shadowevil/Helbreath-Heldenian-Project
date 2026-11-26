#pragma once

// Pointing one management call at a schema other than the session's own.
//
// Internal: not installed, not part of the public surface. The public face is
// the `schema` field on DiffOptions and MigrateOptions and the trailing
// `schema` argument on the read functions.

#include <string>
#include <string_view>

#include <schemata/driver/driver.h>
#include <schemata/schema/differ.h>

namespace schemata::detail {

/// A schema a call names, as the server knows it.
struct NamedSchema {
    /// The physical name.
    std::string name;

    /// For a message: " (the alias 'x' is bound to it)" where `name` came
    /// from a binding, empty otherwise.
    std::string alias_note;
};

/// The schema `schema` names: itself, or the physical name the alias
/// `schema` is bound to in `bindings`. An alias is looked up by its exact
/// spelling, before anything else, so a binding shadows a schema of the same
/// name.
///
/// Nothing is sent. Refused with `schema_error`:
/// - on SQLite, where a connection is one database -- `main` included;
/// - a name that cannot be an identifier, as `identifier_problem()` finds it.
///
/// \param schema not empty: an empty target is the session's own, and needs
///        no resolving.
[[nodiscard]] NamedSchema resolve_schema(Dialect dialect, std::string_view schema,
                                         const SchemaBindings* bindings);

/// Refuse a schema the server has no schema by, with `schema_error` naming
/// it. One catalog query, compared as the server compares database names.
void require_schema_exists(driver::Connection& connection, const NamedSchema& schema);

/// The `schema_error` `require_schema_exists()` raises, for a schema already
/// known to be gone.
[[noreturn]] void refuse_missing_schema(const NamedSchema& schema);

/// For as long as this object lives, the connection's default schema is
/// `schema`; afterwards it is what it was.
///
/// Everything Schemata reads and writes on the MySQL family is relative to
/// the session's default schema: information_schema is asked about
/// `DATABASE()`, the bookkeeping tables and the schema lock are named without
/// a schema, every table in the DDL is unqualified, and a foreign key's
/// referenced table without a schema is one of this schema's. Switching the
/// default for the length of the call moves all of that together, where
/// qualifying each name separately would leave any one it missed writing into
/// the schema the caller happened to be in.
///
/// Empty, or naming the schema the session is already in, changes nothing.
///
/// Refused, before anything is changed:
/// - on SQLite, where a connection is one database;
/// - a name the server has no schema by, named in the error;
/// - a session with no default schema at all, because MySQL has no way to
///   put a session back to having none, and leaving it in `schema` would be
///   the change this exists to avoid.
///
/// The session's own schema is put back on every way out, exceptions
/// included, and past a caller's transaction the server ended during the
/// call: `USE` is session state, not part of any transaction. Left in the
/// target: a connection that can take no statement at all, which reconnects
/// into the schema its options name, and a session whose restoring `USE` the
/// server refuses -- its own schema dropped during the call (1049), or the
/// privilege on it revoked (1044) -- which is not raised.
class TargetSchema {
public:
    /// \param bindings where `schema` may be an alias: the physical name it is
    ///        bound to is the one used. Null when the call has none.
    TargetSchema(driver::Connection& connection, std::string_view schema,
                 const SchemaBindings* bindings = nullptr);
    ~TargetSchema();

    TargetSchema(const TargetSchema&)            = delete;
    TargetSchema& operator=(const TargetSchema&) = delete;

private:
    driver::Connection& connection_;

    /// The schema to go back to; empty when nothing was changed.
    std::string restore_;
};

} // namespace schemata::detail
