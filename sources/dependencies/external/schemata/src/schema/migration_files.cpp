#include <schemata/schema/migration_files.h>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <schemata/core/error.h>
#include <schemata/core/hash.h>
#include <schemata/sql/script.h>

#include "bookkeeping.h"
#include "core/format.h"

namespace schemata {
namespace {

constexpr std::string_view byte_order_mark = "\xEF\xBB\xBF";

/// UTF-16's byte order marks, little- and big-endian.
constexpr std::string_view utf16_little = "\xFF\xFE";
constexpr std::string_view utf16_big    = "\xFE\xFF";

[[nodiscard]] char lower(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] std::string lowered(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), lower);
    return out;
}

[[nodiscard]] std::string_view trimmed(std::string_view text) noexcept {
    constexpr std::string_view blanks = " \t\r\n\f\v";
    const auto                 first  = text.find_first_not_of(blanks);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(blanks) - first + 1);
}

[[nodiscard]] bool is_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

/// A file the directory lists, with what its name and header say.
struct MigrationFile {
    std::filesystem::path path;
    std::string           id;

    /// The leading number without its leading zeros, so that two spellings
    /// of one number compare equal: empty for zero.
    std::string number;

    std::string                   description;
    std::optional<MigrationPhase> phase;
    std::optional<std::string>    note;
    bool                          baseline = false;

    /// Why a header line with no space after its `--` refuses the file: kept
    /// until the newest baseline is known, since only a file from it onward
    /// is handed over to run.
    std::optional<std::string> unspaced;
};

/// The path's name as UTF-8, on every platform: `path::string()` is the
/// ANSI code page's on Windows, which throws for a character outside it and
/// gives the bytes of that page for one inside -- not the id a Linux listing
/// of the same directory records.
[[nodiscard]] std::string utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

/// `text` with each byte outside printable ASCII as `\xHH`: a name that is
/// no UTF-8, shown as the bytes it is.
[[nodiscard]] std::string escaped(std::string_view text) {
    std::string out;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte > 0x7E) {
            out += detail::format("\\x{:02X}", byte);
        } else {
            out += c;
        }
    }
    return out;
}

/// The path as a message names it: UTF-8, with each byte outside printable
/// ASCII as `\xHH` where the name's bytes are no UTF-8, or where even bytes
/// cannot be had -- a Windows name holding half a surrogate pair -- as near
/// as can be said.
[[nodiscard]] std::string shown(const std::filesystem::path& path) {
    try {
        auto name = utf8(path);
        return detail::valid_utf8(name) ? name : escaped(name);
    } catch (...) {
        return "(a path that is not valid Unicode)";
    }
}

/// Thrown past `migrations_from_directory()`'s own handlers, which turn a
/// filesystem failure into a `migration_error`: a failure of the caller's
/// `DirectoryOptions::hash_function` is the caller's, and reaches it as it
/// was thrown.
struct HashFailure {
    std::exception_ptr error;
};

[[nodiscard]] migration_history_error refusal(const std::string& what, MigrationRefusal kind,
                                              std::string id) {
    return migration_history_error("schemata: migrations_from_directory(): " + what, kind,
                                   std::move(id));
}

[[nodiscard]] migration_error unreadable(std::string_view             what,
                                         const std::filesystem::path& path) {
    return migration_error(
        detail::format("schemata: migrations_from_directory(): cannot {} "
                       "migration file {}",
                       what, shown(path)));
}

/// Every byte of the file, read in binary.
[[nodiscard]] std::string read_bytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw unreadable("open", path);
    }
    std::string bytes;
    std::string buffer(64 * 1024, '\0');
    while (file.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) ||
           file.gcount() > 0) {
        bytes.append(buffer.data(), static_cast<std::size_t>(file.gcount()));
    }
    if (file.bad()) {
        throw unreadable("read", path);
    }
    return bytes;
}

/// Read the header block of `file` -- its leading lines that are blank or
/// start with `--` -- into it, and nothing past it.
///
/// A directive's `--` is followed by a space, a tab or the end of the line,
/// on every dialect: MySQL and MariaDB read `--` as a comment only so, and
/// `--phase: any` would reach the server as the start of the first
/// statement. Such a line spelling a directive refuses the file; any other is
/// a comment on SQLite, and refuses it on the MySQL family, whose server
/// would refuse the statement it begins. The refusal is kept in
/// `file.unspaced`, not thrown: it holds only for a file handed over to run.
void read_header(MigrationFile& file, std::string_view note_key, Dialect dialect) {
    std::ifstream in(file.path, std::ios::binary);
    if (!in) {
        throw unreadable("open", file.path);
    }
    bool        first = true;
    std::string text;
    while (std::getline(in, text)) {
        std::string_view line = text;
        if (first && (line.starts_with(utf16_little) || line.starts_with(utf16_big))) {
            throw refusal(detail::format("migration file {} begins with a UTF-16 byte order "
                                         "mark. A migration file is read as UTF-8: save it as "
                                         "UTF-8.",
                                         shown(file.path)),
                          MigrationRefusal::malformed, file.id);
        }
        if (first && line.starts_with(byte_order_mark)) {
            line.remove_prefix(byte_order_mark.size());
        }
        first = false;
        line  = trimmed(line);
        if (line.empty()) {
            continue;
        }
        if (!line.starts_with("--")) {
            break;
        }
        const std::string_view written = line;
        line.remove_prefix(2);
        const auto colon     = line.find(':');
        const bool has_value = colon != std::string_view::npos;
        const auto key       = lowered(trimmed(line.substr(0, colon)));
        const auto value = has_value ? trimmed(line.substr(colon + 1)) : std::string_view{};

        const bool spaced = line.empty() || static_cast<unsigned char>(line.front()) <= ' ';
        const bool spells_directive =
            key == "phase" || key == "baseline" || (!note_key.empty() && key == note_key);
        if (!spaced) {
            // Refused only once the file is known to be one handed over:
            // `list_directory()` does, for the newest baseline onward.
            if (file.unspaced) {
                continue;
            }
            if (spells_directive) {
                file.unspaced = detail::format(
                    "migration file {} gives '{}' with no space after '--'. Put a space after "
                    "'--': MySQL and MariaDB do not read it as a comment, and the line would "
                    "begin the first statement.",
                    shown(file.path), written);
            } else if (is_mysql_family(dialect)) {
                file.unspaced = detail::format(
                    "migration file {} has the line '{}' in its header, with no space after "
                    "'--'. MySQL and MariaDB read '--' as a comment only before a space, a "
                    "tab or the end of the line, so the server would take this one as the "
                    "start of the first statement and refuse it. Put a space after '--'.",
                    shown(file.path), written);
            }
            continue;  // SQLite's comment: `--` alone begins one
        }

        const auto twice = [&](std::string_view directive) {
            return refusal(
                detail::format("migration file {} gives '-- {}' twice; give it once.",
                               shown(file.path), directive),
                MigrationRefusal::malformed, file.id);
        };
        if (key == "phase") {
            if (file.phase) {
                throw twice("phase");
            }
            const auto phase = lowered(value);
            if (phase == "any") {
                file.phase = MigrationPhase::any;
            } else if (phase == "before_schema") {
                file.phase = MigrationPhase::before_schema;
            } else if (phase == "after_schema") {
                file.phase = MigrationPhase::after_schema;
            } else if (phase == "after_columns") {
                file.phase = MigrationPhase::after_columns;
            } else {
                throw refusal(
                    detail::format(
                        "migration file {} declares '-- phase: {}', and a phase is one "
                        "of any, before_schema, after_columns and after_schema.",
                        shown(file.path), value),
                    MigrationRefusal::malformed, file.id);
            }
        } else if (key == "baseline") {
            if (has_value) {
                throw refusal(
                    detail::format("migration file {} gives '-- baseline' a value, "
                                   "'{}'. A baseline is marked by '-- baseline' alone, "
                                   "and a file that is none leaves the line out.",
                                   shown(file.path), value),
                    MigrationRefusal::malformed, file.id);
            }
            if (file.baseline) {
                throw twice("baseline");
            }
            file.baseline = true;
        } else if (!note_key.empty() && key == note_key) {
            if (file.note) {
                throw twice(note_key);
            }
            file.note = std::string(value);
        }
    }
    if (in.bad()) {
        throw unreadable("read", file.path);
    }
}

/// Whether `path` names a `.sql` file, the extension in any case.
[[nodiscard]] bool is_sql(const std::filesystem::path& path) {
    return lowered(utf8(path.extension())) == ".sql";
}

/// The file named by `name`, if it is one: `^[0-9]+_[^.]+\.sql$`, the
/// extension in any case. Refuses a `.sql` file named otherwise. The id and
/// description are the name's UTF-8, on every platform, and a path that is
/// none -- a POSIX name is whatever bytes it was given -- is refused.
[[nodiscard]] std::optional<MigrationFile> listed(const std::filesystem::path& path) {
    if (!is_sql(path)) {
        return std::nullopt;
    }
    if (const auto whole = utf8(path); !detail::valid_utf8(whole)) {
        throw migration_error(detail::format(
            "schemata: migrations_from_directory(): migration file {} is not "
            "named in UTF-8 (each byte outside printable ASCII shown as \\xHH). "
            "Its id, description and origin are recorded and reported as UTF-8 "
            "text: rename it, or its directory, in UTF-8.",
            escaped(whole)));
    }
    const auto extension = utf8(path.extension());
    const auto name      = utf8(path.filename());
    const auto stem      = std::string_view(name).substr(0, name.size() - extension.size());

    std::size_t digits = 0;
    while (digits < stem.size() && is_digit(stem[digits])) {
        ++digits;
    }
    const bool named = digits > 0 && digits + 1 < stem.size() && stem[digits] == '_' &&
                       stem.find('.') == std::string_view::npos;
    if (!named) {
        throw refusal(
            detail::format("migration file {} is not named as one: digits, an underscore "
                           "and a name holding no dot, then .sql -- "
                           "'0004_seed_world_content.sql'. Rename it, or give it "
                           "another extension to keep it beside the migrations.",
                           shown(path)),
            MigrationRefusal::malformed, std::string(stem));
    }
    MigrationFile file;
    file.path              = path;
    file.id                = std::string(stem);
    file.description       = std::string(stem.substr(digits + 1));
    const auto significant = std::min(stem.find_first_not_of('0'), digits);
    file.number            = std::string(stem.substr(significant, digits - significant));
    return file;
}

/// Whether `a`'s number is below `b`'s: fewer digits, or as many and lower.
[[nodiscard]] bool number_below(const MigrationFile& a, const MigrationFile& b) noexcept {
    if (a.number.size() != b.number.size()) {
        return a.number.size() < b.number.size();
    }
    return a.number < b.number;
}

[[nodiscard]] std::string hash_of(std::string_view bytes, const DirectoryOptions& options) {
    if (options.hash_function) {
        return options.hash_function(bytes);
    }
    switch (options.hash) {
        case FileHash::fnv1a64:
            return detail::fnv1a64_standard(bytes);
        case FileHash::schemata:
            break;
    }
    return detail::Fnv1a().add(bytes).hex();
}

/// `list_migration_directory()`, but for turning a filesystem failure into a
/// `migration_error` naming the path.
DirectoryListing list_directory(const std::filesystem::path& directory, Dialect dialect,
                                const DirectoryOptions& options) {
    const auto note_key = lowered(trimmed(options.note_directive));
    if (note_key == "phase" || note_key == "baseline") {
        throw migration_error(detail::format(
            "schemata: migrations_from_directory(): DirectoryOptions::note_directive is "
            "'{}', which is the directive '-- {}' itself. Name the note's directive "
            "something else -- 'release', say.",
            options.note_directive, note_key));
    }

    std::error_code ec;
    if (!std::filesystem::is_directory(directory, ec)) {
        throw migration_error(detail::format(
            "schemata: migrations_from_directory(): {} is not a directory{}", shown(directory),
            ec ? detail::format(" ({})", ec.message()) : std::string{}));
    }

    std::vector<MigrationFile> files;
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code kind;
        if (!it->is_regular_file(kind)) {
            if (!is_sql(it->path())) {
                continue;
            }
            // A link to nothing is no file to skip: whatever it pointed at is
            // missing, and running the rest without it would say otherwise.
            std::error_code link;
            std::error_code target;
            const bool missing = !std::filesystem::exists(it->path(), target) &&
                                 (!target || target == std::errc::no_such_file_or_directory);
            if (it->is_symlink(link) && missing) {
                throw migration_error(detail::format(
                    "schemata: migrations_from_directory(): migration file {} is a symbolic "
                    "link to nothing: its target is not there.",
                    shown(it->path())));
            }
            // Nor is one whose kind cannot be had: it may be a migration.
            if (kind) {
                throw migration_error(detail::format(
                    "schemata: migrations_from_directory(): cannot tell whether migration "
                    "file {} is a file: {}",
                    shown(it->path()), kind.message()));
            }
            continue;
        }
        if (auto file = listed(it->path())) {
            files.push_back(std::move(*file));
        }
    }
    if (ec) {
        throw migration_error(
            detail::format("schemata: migrations_from_directory(): cannot list {}: {}",
                           shown(directory), ec.message()));
    }

    std::ranges::sort(files, [](const MigrationFile& a, const MigrationFile& b) {
        if (number_below(a, b) || number_below(b, a)) {
            return number_below(a, b);
        }
        return a.id < b.id;
    });
    for (std::size_t i = 1; i < files.size(); ++i) {
        const auto& before = files[i - 1];
        const auto& after  = files[i];
        if (!number_below(before, after)) {
            throw refusal(
                detail::format("migration files {} and {} share the number {}. Each "
                               "file's number is its place in the order: renumber one.",
                               shown(before.path), shown(after.path),
                               after.number.empty() ? "0" : after.number),
                MigrationRefusal::duplicate, after.id);
        }
        if (!(before.id < after.id)) {
            throw refusal(
                detail::format("migration files {} and {} are numbered in one order, "
                               "and migrate() orders ids as text, which puts '{}' "
                               "first. Give the numbers one width -- 0999 and 1000.",
                               shown(before.path), shown(after.path), after.id),
                MigrationRefusal::malformed, after.id);
        }
    }

    std::size_t from = 0;
    for (std::size_t i = 0; i < files.size(); ++i) {
        read_header(files[i], note_key, dialect);
        if (files[i].baseline) {
            from = i;
        }
    }
    for (std::size_t i = from; i < files.size(); ++i) {
        if (files[i].unspaced) {
            throw refusal(*files[i].unspaced, MigrationRefusal::malformed, files[i].id);
        }
    }

    DirectoryListing listing;

    // The files the newest baseline replaced: there, named by the rules and
    // their headers read, so each is a migration the directory still knows
    // though it hands over none of it.
    listing.superseded.reserve(from);
    for (std::size_t i = 0; i < from; ++i) {
        listing.superseded.push_back(files[i].id);
    }

    auto& out = listing.migrations;
    out.reserve(files.size() - from);
    for (std::size_t i = from; i < files.size(); ++i) {
        auto&      file  = files[i];
        const auto bytes = read_bytes(file.path);

        Migration migration;
        migration.id              = file.id;
        migration.description     = file.description;
        migration.origin          = shown(file.path);
        migration.phase           = file.phase.value_or(options.default_phase);
        migration.note            = file.note.value_or(std::string{});
        try {
            migration.content_hash = hash_of(bytes, options);
        } catch (...) {
            throw HashFailure{std::current_exception()};
        }
        migration.load_statements = [path = file.path, expected = migration.content_hash,
                                     options, dialect] {
            const auto content = read_bytes(path);
            if (hash_of(content, options) != expected) {
                throw migration_error(detail::format(
                    "schemata: migration file {} changed on disk since it was listed: its "
                    "bytes no longer hash to {}. List the directory again to run what it "
                    "holds now.",
                    shown(path), expected));
            }
            std::string_view script = content;
            if (script.starts_with(byte_order_mark)) {
                script.remove_prefix(byte_order_mark.size());
            }
            return split_script(script, dialect);
        };
        out.push_back(std::move(migration));
    }
    return listing;
}

} // namespace

DirectoryListing list_migration_directory(const std::filesystem::path& directory,
                                          Dialect                      dialect,
                                          const DirectoryOptions&      options) {
    try {
        return list_directory(directory, dialect, options);
    } catch (const HashFailure& failure) {
        std::rethrow_exception(failure.error);
    } catch (const std::filesystem::filesystem_error& e) {
        throw migration_error(detail::format(
            "schemata: migrations_from_directory(): cannot read {}: {}",
            shown(e.path1().empty() ? directory : e.path1()), e.code().message()));
    } catch (const std::system_error& e) {
        // A name the platform cannot convert: a Windows one holding half a
        // surrogate pair, which has no UTF-8.
        throw migration_error(detail::format(
            "schemata: migrations_from_directory(): cannot read a name in {}: {}",
            shown(directory), e.code().message()));
    }
}

std::vector<Migration> migrations_from_directory(const std::filesystem::path& directory,
                                                 Dialect                      dialect,
                                                 const DirectoryOptions&      options) {
    return list_migration_directory(directory, dialect, options).migrations;
}

} // namespace schemata
