#include <schemata/query/materialise.h>

#include <format>

#include <charconv>
#include <string>
#include <string_view>

#include <schemata/core/error.h>

#include "core/format.h"

namespace schemata {
namespace {

/// Read the digits a DECIMAL column hands back.
///
/// `from_chars` rather than `strtod` or a stream: neither of those can be
/// stopped from following the host program's global C locale, where a comma
/// is the decimal separator -- and `12.34` parsed under one of those locales
/// stops at the point and silently becomes 12. A library has no business
/// depending on what its caller set that to.
[[nodiscard]] double parse_decimal(std::string_view text) {
    double value = 0.0;
    const auto* first = text.data();
    const auto* last  = first + text.size();

    // The whole text, not a number at the front of it. SQLite keeps whatever
    // an application stored, and a DECIMAL column holding '12abc' read back
    // as 12 -- a wrong value with nothing to say so.
    //
    // A conversion_error, which is D11's type for a stored value that cannot
    // be read as its column's type: something did reach the server and nothing
    // there went wrong, the text simply is not what a decimal column is
    // supposed to hand back. It used to be std::invalid_argument, which is the
    // type D11 keeps for programmer errors, and which a caller catching
    // schemata::error never saw.
    const auto result = std::from_chars(first, last, value);
    if (result.ec != std::errc{} || result.ptr != last) {
        throw conversion_error(detail::format(
            "schemata: '{}' came back from a decimal column and is not a number",
            text));
    }
    return value;
}

/// Read the number a boolean column holds, refusing anything that is not one.
///
/// Through the text rather than the integer accessor, because SQLite answers
/// that accessor with zero for any text at all: a BOOLEAN column an
/// application filled with 'true' and 'false' -- or 't' and 'f', as Rails
/// used to -- read as false on every row. Whether the number is one a bool can
/// hold is the converter's question, not this one.
[[nodiscard]] std::int64_t parse_boolean(std::string_view text) {
    std::int64_t value = 0;
    const auto*  first = text.data();
    const auto*  last  = first + text.size();

    const auto result = std::from_chars(first, last, value);
    if (result.ec != std::errc{} || result.ptr != last) {
        throw conversion_error(detail::format(
            "schemata: '{}' came back from a boolean column and is not a number", text));
    }
    return value;
}

/// Compare two names, folding ASCII letters and nothing else.
///
/// Deliberately not std::tolower, which follows the host program's global C
/// locale -- something a library has no control over. Under tr_TR on glibc it
/// maps 'I' to a dotless i, so a column named `ID` would stop matching `id`
/// depending on what the calling program set the locale to.
[[nodiscard]] bool equal_ascii_ignoring_case(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    const auto fold = [](char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    };
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (fold(a[i]) != fold(b[i])) {
            return false;
        }
    }
    return true;
}

} // namespace

namespace {

/// Set one column of an entity from the row, naming the column when its
/// value cannot be read.
///
/// The parsers and the converters see a value and not where it came from, so a
/// stored `0000-00-00` said only that it was not a valid date, a decimal
/// holding 'abc' only that it was not a number, and a 5 read into a bool only
/// that a bool holds 0 and 1 -- half an answer in a table with a dozen such
/// columns, and none at all in a log.
///
/// Each refusal is re-raised as the type it arrived as. Reading a stored value
/// that cannot be read as its column's type is a `conversion_error` (D11); a
/// row that does not match what the model maps at all is Schemata refusing,
/// which is a `query_build_error`.
void read_into(const Table& table, const Column& column, const driver::Statement& row,
               int index, void* entity) {
    const auto named = [&](std::string_view said) {
        constexpr std::string_view prefix = "schemata: ";
        if (said.starts_with(prefix)) {
            said.remove_prefix(prefix.size());
        }
        return detail::format("schemata: reading '{}.{}': {}", table.name, column.name, said);
    };

    try {
        column.set(entity, read_column(row, index, column.type));
    } catch (const conversion_error& e) {
        throw conversion_error(named(e.what()));
    } catch (const query_build_error& e) {
        throw query_build_error(named(e.what()));
    }
}

} // namespace

Value read_column(const driver::Statement& row, int index, ColumnType type) {
    if (row.is_null(index)) {
        return Value{};
    }

    switch (type) {
        case ColumnType::boolean:
            // Read as an integer rather than through get_bool: both engines
            // store a boolean as a number, and the converter is where the
            // narrowing belongs. Through its text, so a column holding
            // something that is not a number says so -- see parse_boolean.
            return Value{parse_boolean(row.get_string(index))};

        case ColumnType::int8:
        case ColumnType::int16:
        case ColumnType::int32:
        case ColumnType::int64:
        case ColumnType::uint8:
        case ColumnType::uint16:
        case ColumnType::uint32:
        case ColumnType::uint64:
            // All of them arrive as a 64-bit integer and the converter
            // narrows. A uint64 above 2^63 is the one value this cannot
            // carry, which is why the drivers refuse to store one rather
            // than letting it come back wrong.
            return Value{row.get_int64(index)};

        case ColumnType::real32:
        case ColumnType::real:
            return Value{row.get_double(index)};

        case ColumnType::decimal:
            // Read as text and converted here rather than fetched as a
            // double. MySQL hands a DECIMAL back as digits precisely so that
            // the client library does not round it on the way, and taking it
            // as a double would throw that away before anything could look at
            // it. `validate()` has already refused any precision a double
            // cannot carry, so this conversion is exact for every DECIMAL a
            // model is allowed to declare.
            return Value{parse_decimal(row.get_string(index))};

        case ColumnType::timestamp:
        case ColumnType::date:
            // Carried as text in the engines' own format, which
            // parse_timestamp and parse_date read back.
            return Value{row.get_string(index)};

        case ColumnType::text:
            return Value{row.get_string(index)};

        case ColumnType::blob:
            return Value{row.get_blob(index)};
    }

    throw query_build_error(detail::format(
        "schemata: column {} has an unknown type; the model is corrupt", index));
}

void materialise(const Table& table, const driver::Statement& row, void* entity) {
    materialise_at(table, row, 0, entity);
}

void materialise_at(const Table& table, const driver::Statement& row, int first,
                    void* entity) {
    // Checked once rather than trusted: fed a statement with fewer columns,
    // the SQLite driver's accessors have no bounds check and quietly yield
    // NULL, while the MySQL driver throws std::out_of_range -- an unmapped
    // type outside the D11 hierarchy. Neither is a useful answer.
    if (first < 0 || row.column_count() - first < static_cast<int>(table.columns.size())) {
        throw query_build_error(detail::format(
            "schemata: '{}' has {} mapped column(s) but the result has {}; "
            "the statement does not select what this entity maps",
            table.name, table.columns.size(), row.column_count() - (first < 0 ? 0 : first)));
    }

    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        const Column& column = table.columns[i];
        if (!column.set) {
            // A column with no setter cannot be read back into an entity.
            // describe() always installs one, so reaching this means the
            // table was assembled by something else.
            throw query_build_error(detail::format(
                "schemata: column '{}.{}' has no accessor and cannot be materialised",
                table.name, column.name));
        }
        read_into(table, column, row, first + static_cast<int>(i), entity);
    }
}

void materialise_by_name(const Table& table, const driver::Statement& row, void* entity) {
    const int count = row.column_count();

    std::vector<std::string> names;
    names.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        names.push_back(row.column_name(i));
    }

    for (const Column& column : table.columns) {
        if (!column.set) {
            throw query_build_error(detail::format(
                "schemata: column '{}.{}' has no accessor and cannot be materialised",
                table.name, column.name));
        }

        int found = -1;
        for (int i = 0; i < count; ++i) {
            if (names[static_cast<std::size_t>(i)] == column.name) {
                found = i;
                break;
            }
        }

        if (found < 0) {
            // The engines disagree about column-name case and about nothing
            // else here, so a fold is tried before giving up. An ambiguous
            // fold is reported rather than resolved: picking one of two
            // columns that differ only in case is a guess, and a guess in a
            // materialiser is a value in the wrong field.
            int matches = 0;
            for (int i = 0; i < count; ++i) {
                if (equal_ascii_ignoring_case(names[static_cast<std::size_t>(i)],
                                              column.name)) {
                    ++matches;
                    found = i;
                }
            }
            if (matches > 1) {
                throw query_build_error(detail::format(
                    "schemata: the result has {} columns whose names differ from '{}' only "
                    "in case, so which one maps to '{}.{}' is not decidable; alias them "
                    "apart in the SELECT",
                    matches, column.name, table.name, column.name));
            }
            if (matches == 0) {
                found = -1;
            }
        }

        if (found < 0) {
            throw query_build_error(detail::format(
                "schemata: the result has no column named '{}', which '{}' maps; a raw "
                "SELECT must name every mapped column, aliased to the column's own name "
                "where it is computed",
                column.name, table.name));
        }

        read_into(table, column, row, found, entity);
    }
}

namespace detail {

void materialise_row(const Table& table, const driver::Statement& row, void* entity) {
    materialise(table, row, entity);
}

} // namespace detail

} // namespace schemata
