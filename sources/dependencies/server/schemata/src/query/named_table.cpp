#include "query/named_table.h"

#include <format>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>

#include "core/format.h"
#include "driver/session_facts.h"

namespace schemata::detail {

bool same_name(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    const auto fold = [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    };
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (fold(a[i]) != fold(b[i])) {
            return false;
        }
    }
    return true;
}

const Column* mapped_column(const Table& table, std::string_view name) noexcept {
    for (const Column& column : table.columns) {
        if (same_name(column.name, name)) {
            return &column;
        }
    }
    return nullptr;
}

void require_distinct(const std::vector<std::string>& names, std::string_view what,
                      std::string_view table) {
    for (std::size_t i = 0; i < names.size(); ++i) {
        for (std::size_t j = i + 1; j < names.size(); ++j) {
            if (same_name(names[i], names[j])) {
                throw query_build_error(detail::format(
                    "schemata: {} for '{}' names '{}' twice -- as '{}' and '{}', which no "
                    "engine tells apart",
                    what, table, names[j], names[i], names[j]));
            }
        }
    }
}

void settle_target(NamedTable& named, Dialect dialect, const TableTarget& target) {
    if (!target.schema.empty()) {
        named.target = resolve_schema(dialect, target.schema, &target.schema_bindings);
    }
    named.shown = named.target.name.empty()
                      ? named.table
                      : detail::format("{}.{}", named.target.name, named.table);
}

void require_target(driver::Connection& connection, const NamedTable& named) {
    if (named.target.name.empty()) {
        return;
    }
    auto& facts = session_facts(connection);
    if (facts.schemas.contains(named.target.name)) {
        return;
    }
    require_schema_exists(connection, named.target);
    try {
        facts.schemas.insert(named.target.name);
    } catch (...) {
        // Not remembered: the next call asks again, which is all it costs.
    }
}

void refuse_lost_target(driver::Connection& connection, const NamedTable& named, int code) {
    if (named.target.name.empty() || (code != 1049 && code != 1146)) {
        return;
    }
    session_facts(connection).schemas.erase(named.target.name);
    require_target(connection, named);
}

std::string qualified_table(const NamedTable& named, Dialect dialect) {
    return qualified_table(named.target.name, named.table, dialect);
}

std::string qualified_table(std::string_view schema, std::string_view table, Dialect dialect) {
    auto out = quote_identifier(table, dialect);
    if (!schema.empty()) {
        out = quote_identifier(schema, dialect) + "." + out;
    }
    return out;
}

} // namespace schemata::detail
