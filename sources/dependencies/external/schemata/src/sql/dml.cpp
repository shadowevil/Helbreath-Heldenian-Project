#include <schemata/sql/dml.h>

#include <format>

#include <schemata/core/error.h>
#include <schemata/core/identifier.h>

#include "core/format.h"

namespace schemata {
namespace {

[[nodiscard]] Value value_of(const Column& column, const void* entity) {
    if (!column.get) {
        throw query_build_error(
            detail::format("schemata: column '{}' has no accessor and cannot be written",
                           column.name));
    }
    return column.get(entity);
}

/// `WHERE <key column> = ? AND ...`, appended in place.
///
/// Key values come from `row`, a full capture indexed by column position,
/// rather than from the entity. For an update that matters: `row` is the
/// snapshot, which is the row as the database has it, so a caller who
/// changed a key field still addresses the row that is actually there.
///
/// A table with no primary key cannot be addressed a row at a time.
/// Model::validate reports that, but a caller who skipped validation must
/// not be handed a statement that quietly rewrites every row.
void append_key_predicate(SqlFragment& out, const Table& table, const std::vector<Value>& row,
                          Dialect dialect) {
    bool any = false;
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        if (!table.columns[i].primary_key) {
            continue;
        }
        out.text += any ? " AND " : " WHERE ";
        out.text += quote_identifier(table.columns[i].name, dialect);
        out.text += " = ?";
        out.params.push_back(row[i]);
        any = true;
    }

    if (!any) {
        throw query_build_error(detail::format(
            "schemata: '{}' has no primary key, so a single row cannot be identified",
            table.name));
    }
}

void require_matching_shape(const Table& table, const std::vector<Value>& row) {
    if (row.size() != table.columns.size()) {
        throw query_build_error(detail::format(
            "schemata: the snapshot of '{}' has {} column(s) but the table has {}; "
            "the model changed after the entity was tracked",
            table.name, row.size(), table.columns.size()));
    }
}

} // namespace

const Column* identity_column(const Table& table) {
    for (const auto& column : table.columns) {
        if (column.identity) {
            return &column;
        }
    }
    return nullptr;
}

std::vector<Value> capture(const Table& table, const void* entity) {
    std::vector<Value> values;
    values.reserve(table.columns.size());
    for (const auto& column : table.columns) {
        values.push_back(value_of(column, entity));
    }
    return values;
}

SqlFragment insert_statement(const Table& table, const void* entity, Dialect dialect) {
    SqlFragment out;

    std::string columns;
    std::string placeholders;
    for (const auto& column : table.columns) {
        // An identity column is the engine's to fill. Sending the field's
        // current value would hand it a zero and claim that as the key.
        if (column.identity) {
            continue;
        }
        if (!columns.empty()) {
            columns += ", ";
            placeholders += ", ";
        }
        columns += quote_identifier(column.name, dialect);
        placeholders += "?";

        // Refused before the statement exists, so every engine gives the
        // same answer: without this SQLite and the servers each refused a
        // non-finite double in their own words, and SQLite would have kept
        // an infinity the servers reject.
        Value value = value_of(column, entity);
        detail::require_storable(value, table, column);
        out.params.push_back(std::move(value));
    }

    if (columns.empty()) {
        // A table whose only column is its generated key. The two engines
        // spell "insert a row of defaults" differently.
        out.text = is_mysql_family(dialect)
                       ? detail::format("INSERT INTO {} () VALUES ()",
                                        quote_identifier(table.name, dialect))
                       : detail::format("INSERT INTO {} DEFAULT VALUES",
                                        quote_identifier(table.name, dialect));
        return out;
    }

    out.text = detail::format("INSERT INTO {} ({}) VALUES ({})",
                              quote_identifier(table.name, dialect), columns, placeholders);
    return out;
}

std::optional<SqlFragment> update_statement(const Table& table, const void* entity,
                                            const std::vector<Value>& before,
                                            Dialect                   dialect) {
    require_matching_shape(table, before);

    SqlFragment out;
    std::string assignments;

    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        const Column& column = table.columns[i];
        const Value   now    = value_of(column, entity);

        if (column.primary_key) {
            // The key identifies the row. Changing it would move the row
            // rather than update it, and would silently address the wrong
            // one, so it is refused rather than quietly ignored.
            if (!(now == before[i])) {
                throw query_build_error(detail::format(
                    "schemata: '{}.{}' is part of the primary key and was changed on a "
                    "tracked entity; delete the row and insert the new one instead",
                    table.name, column.name));
            }
            continue;
        }
        if (column.identity || now == before[i]) {
            continue;
        }

        if (!assignments.empty()) {
            assignments += ", ";
        }
        // Only a column that changed is checked, and only it is written: a
        // row read back holding a value some other writer stored is not this
        // update's to refuse.
        detail::require_storable(now, table, column);
        assignments += quote_identifier(column.name, dialect);
        assignments += " = ?";
        out.params.push_back(now);
    }

    if (assignments.empty()) {
        // Nothing changed, so nothing is sent. A no-op UPDATE would cost a
        // round trip and touch any ON UPDATE timestamp the table carries.
        return std::nullopt;
    }

    out.text = detail::format("UPDATE {} SET {}", quote_identifier(table.name, dialect),
                              assignments);
    append_key_predicate(out, table, before, dialect);
    return out;
}

SqlFragment delete_statement(const Table& table, const void* entity, Dialect dialect) {
    return delete_statement(table, capture(table, entity), dialect);
}

SqlFragment delete_statement(const Table& table, const std::vector<Value>& before,
                             Dialect dialect) {
    require_matching_shape(table, before);

    SqlFragment out;
    out.text = detail::format("DELETE FROM {}", quote_identifier(table.name, dialect));
    append_key_predicate(out, table, before, dialect);
    return out;
}

} // namespace schemata
