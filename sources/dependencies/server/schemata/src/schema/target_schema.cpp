#include "target_schema.h"

#include <format>
#include <optional>
#include <utility>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>

#include "core/format.h"

namespace schemata::detail {

NamedSchema resolve_schema(Dialect dialect, std::string_view schema,
                           const SchemaBindings* bindings) {
    NamedSchema out{std::string(schema), {}};
    if (bindings != nullptr) {
        if (const auto bound = bindings->find(schema); bound != bindings->end()) {
            out.name       = bound->second.name;
            out.alias_note =
                detail::format(" (the alias '{}' is bound to it)", before_nul(schema));
        }
    }

    if (!is_mysql_family(dialect)) {
        throw schema_error(detail::format(
            "schemata: schema '{}' was asked for, and a target schema is a MySQL and MariaDB "
            "setting -- a SQLite connection is one database",
            before_nul(out.name)));
    }
    if (const auto bad = identifier_problem(out.name, dialect)) {
        // Printed up to a NUL alone, or what() would end there without the reason.
        throw schema_error(detail::format("schemata: schema '{}'{}: {}", before_nul(out.name),
                                          out.alias_note, *bad));
    }
    return out;
}

void refuse_missing_schema(const NamedSchema& schema) {
    throw schema_error(detail::format(
        "schemata: there is no schema '{}'{} on this server; ensure_database() creates one",
        schema.name, schema.alias_note));
}

void require_schema_exists(driver::Connection& connection, const NamedSchema& schema) {
    auto stmt =
        connection.prepare("SELECT 1 FROM information_schema.SCHEMATA WHERE SCHEMA_NAME = ?");
    stmt->bind(0, std::string_view{schema.name});
    if (!stmt->step()) {
        refuse_missing_schema(schema);
    }
}

TargetSchema::TargetSchema(driver::Connection& connection, std::string_view schema,
                           const SchemaBindings* bindings)
    : connection_(connection) {
    if (schema.empty()) {
        return;
    }

    const auto  named   = resolve_schema(connection.dialect(), schema, bindings);
    const auto& name    = named.name;
    const auto  dialect = connection.dialect();

    std::optional<std::string> current;
    {
        auto stmt = connection.prepare("SELECT DATABASE()");
        if (stmt->step() && !stmt->is_null(0)) {
            current = stmt->get_string(0);
        }
    }
    if (current && *current == name) {
        return;
    }

    require_schema_exists(connection, named);

    if (!current) {
        throw schema_error(detail::format(
            "schemata: schema '{}' was asked for on a connection with no default schema. The "
            "call switches to it and back, and MySQL has no way to put a session back to "
            "having none; open the connection with MySqlOptions::database set to any schema.",
            name));
    }

    try {
        connection.execute(detail::format("USE {}", quote_identifier(name, dialect)));
    } catch (const database_error& e) {
        // information_schema may compare names under its own collation,
        // which on MariaDB ignores accents as well as case, so `cafe` can
        // pass the check above with only `café` there, and the server's own
        // lookup then refuses it -- as it does a schema dropped since the
        // check. Refused as the check refuses one, so this and list_tables()
        // agree.
        if (e.native_code() != 1049) {  // ER_BAD_DB_ERROR
            throw;
        }
        refuse_missing_schema(named);
    }
    restore_ = std::move(*current);
    // A cached statement keeps the schema it was prepared under. The driver's
    // watch empties the cache on a USE as well; this does not count on it.
    connection.clear_statement_cache();
}

TargetSchema::~TargetSchema() {
    if (restore_.empty()) {
        return;
    }
    // Past the transaction watch: a caller's transaction the server ended
    // during the call -- a deadlock under the history read, say -- would
    // otherwise have the watch refuse this `USE`, and the session would stay
    // in the target while the caller rolled back and carried on. `USE`
    // neither joins nor ends a transaction, so nothing is lost by letting it
    // through.
    const bool counted = std::exchange(connection_.in_transaction_, false);
    try {
        connection_.execute(
            detail::format("USE {}", quote_identifier(restore_, connection_.dialect())));
    } catch (...) {
        // A connection that can take no statement at all gets here, and
        // reconnects into the schema its options name. So does a restoring
        // USE the server refuses as a statement -- 1049, the original schema
        // dropped during the call, or 1044, the privilege on it revoked --
        // and that is swallowed too, leaving the session in the target
        // schema. A destructor may be running because of the call's own
        // failure, and raising here would replace it.
    }
    connection_.clear_statement_cache();
    connection_.in_transaction_ = counted;
}

} // namespace schemata::detail
