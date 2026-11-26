#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <schemata/driver/driver.h>
#include <schemata/model/model.h>
#include <schemata/schema/differ.h>
#include <schemata/sql/dialect.h>

namespace schemata::detail {

/// `STRICT` for the library's own two tables, where this engine has it.
///
/// The meta table and the migration history are Schemata's, so they are held
/// to what Schemata asks of anyone else's: every column of both is already a
/// storage class, and nothing but this library writes to either. A database
/// whose tables are all STRICT bar these two is a question somebody has to
/// answer, and the pilot's changelog had to.
///
/// New tables only. Both are created with `CREATE TABLE IF NOT EXISTS`, which
/// leaves one an older release wrote exactly as it is -- loose, and correct,
/// since the values in it were written by this library either way.
[[nodiscard]] inline std::string_view sqlite_strict_suffix(driver::Connection& c) {
    if (is_mysql_family(c.dialect())) {
        return {};
    }
    const auto version = parse_server_version(c.server_version());
    return !version.known() || version >= ServerVersion{3, 37, 0} ? " STRICT" : "";
}

/// What `__schemata_meta` records of a model's schema bindings: one
/// `alias=name` a line, in alias order, for every alias its keys name, or
/// empty when no key names another schema. Compared whole by the
/// fingerprint's fast path, so the database is read again when any alias has
/// moved.
///
/// \param folds_names whether the server folds schema names
///        (`lower_case_table_names` non-zero). The names are then recorded
///        with ASCII upper case lowered, as the server compares them, so
///        `World_X` and `world_x` are one binding there and changing one
///        spelling for the other is not a move.
[[nodiscard]] std::string binding_record(const Model& model, const SchemaBindings& bindings,
                                         bool folds_names);

/// Whether `text` is well-formed UTF-8: no stray continuation byte, no
/// truncated or overlong sequence, no surrogate, nothing past U+10FFFF. A
/// migration's note, who applied it and a migration file's name are held to
/// it: the history records them as text.
[[nodiscard]] inline bool valid_utf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto    lead   = static_cast<unsigned char>(text[i]);
        std::size_t   length = 0;
        std::uint32_t point  = 0;
        if (lead < 0x80) {
            ++i;
            continue;
        }
        if ((lead & 0xE0) == 0xC0) {
            length = 2;
            point  = lead & 0x1F;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
            point  = lead & 0x0F;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
            point  = lead & 0x07;
        } else {
            return false;
        }
        if (i + length > text.size()) {
            return false;
        }
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) {
                return false;
            }
            point = (point << 6) | (next & 0x3F);
        }
        const std::uint32_t least = length == 2 ? 0x80 : length == 3 ? 0x800 : 0x10000;
        if (point < least || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF)) {
            return false;
        }
        i += length;
    }
    return true;
}

} // namespace schemata::detail
