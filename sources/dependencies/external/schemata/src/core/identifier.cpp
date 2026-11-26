#include <schemata/core/identifier.h>

#include <schemata/core/error.h>
#include <schemata/core/hash.h>

#include <format>
#include <string>
#include <optional>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "core/format.h"

namespace schemata {
namespace {

[[nodiscard]] bool is_control(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return u < 0x20 || u == 0x7F;
}

} // namespace

std::string generated_identifier(std::string name, Dialect d) {
    const std::size_t limit = max_identifier_length(d);

    // Where each character starts. A continuation byte is 10xxxxxx; anything
    // else begins one. Ill-formed text is `identifier_problem`'s to report.
    std::vector<std::size_t> starts;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if ((static_cast<unsigned char>(name[i]) & 0xC0) != 0x80) {
            starts.push_back(i);
        }
    }
    if (starts.size() <= limit) {
        return name;
    }

    std::string suffix = "_" + detail::Fnv1a{}.add(name).hex().substr(0, 8);
    const std::size_t keep = limit - suffix.size();
    name.resize(starts[keep]);
    return name + suffix;
}

std::string quote_identifier(std::string_view name, Dialect d) {
    if (name.empty()) {
        throw std::invalid_argument("schemata: empty SQL identifier");
    }
    if (name.find('\0') != std::string_view::npos) {
        throw std::invalid_argument(
            detail::format("schemata: SQL identifier contains a NUL byte: '{}'", name));
    }

    const char delim = identifier_delimiter(d);

    std::string out;
    // One delimiter each end, plus room for a few doubled delimiters before
    // the string has to grow again.
    out.reserve(name.size() + 4);

    out.push_back(delim);
    for (const char c : name) {
        // Doubling the delimiter is the complete escape in both families.
        if (c == delim) {
            out.push_back(delim);
        }
        out.push_back(c);
    }
    out.push_back(delim);

    return out;
}

/// What one pass over a name can tell us about it.
struct Utf8Scan {
    std::size_t                characters = 0;
    bool                       has_astral = false;
    std::optional<std::string> problem;
};

/// Decode `text` as UTF-8, counting characters and refusing what is not.
///
/// Strict about the things that are not merely unusual but genuinely
/// ill-formed: a continuation byte with nothing to continue, a sequence that
/// runs off the end, an overlong encoding, a surrogate half, or a lead byte
/// for a code point past U+10FFFF. Every one of them is a byte string that no
/// engine can agree with another about, and an identifier is the one place
/// that cannot be shrugged off -- it reaches the DDL as syntax, and what the
/// server stores is what the differ has to find again.
[[nodiscard]] Utf8Scan scan_utf8(std::string_view text) {
    Utf8Scan out;

    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);

        std::size_t  length = 0;
        std::int32_t code   = 0;
        if (lead < 0x80) {
            length = 1;
            code   = lead;
        } else if ((lead & 0xE0) == 0xC0) {
            length = 2;
            code   = lead & 0x1F;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
            code   = lead & 0x0F;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
            code   = lead & 0x07;
        } else if ((lead & 0xC0) == 0x80) {
            out.problem = detail::format(
                "identifier is not valid UTF-8: byte {} is 0x{:02X}, a continuation byte "
                "with no character to continue",
                i, lead);
            return out;
        } else {
            out.problem = detail::format(
                "identifier is not valid UTF-8: byte {} is 0x{:02X}, which cannot begin a "
                "character",
                i, lead);
            return out;
        }

        if (i + length > text.size()) {
            out.problem = detail::format(
                "identifier is not valid UTF-8: the character starting at byte {} needs {} "
                "bytes and the name ends after {}",
                i, length, text.size() - i);
            return out;
        }

        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) {
                out.problem = detail::format(
                    "identifier is not valid UTF-8: byte {} is 0x{:02X} where a "
                    "continuation byte was expected",
                    i + k, next);
                return out;
            }
            code = (code << 6) | (next & 0x3F);
        }

        // An overlong encoding spells a small code point in more bytes than
        // it needs. Every engine and every library disagrees about what to do
        // with one, which is reason enough not to have any.
        static constexpr std::int32_t smallest[] = {0, 0x00, 0x80, 0x800, 0x10000};
        if (length > 1 && code < smallest[length]) {
            out.problem = detail::format(
                "identifier is not valid UTF-8: the character starting at byte {} is "
                "written in {} bytes but needs fewer, which no two decoders treat alike",
                i, length);
            return out;
        }

        if (code >= 0xD800 && code <= 0xDFFF) {
            out.problem = detail::format(
                "identifier is not valid UTF-8: the character starting at byte {} is half "
                "of a surrogate pair, which UTF-8 has no encoding for",
                i);
            return out;
        }

        if (code > 0x10FFFF) {
            out.problem = detail::format(
                "identifier is not valid UTF-8: the character starting at byte {} is past "
                "the last code point Unicode defines",
                i);
            return out;
        }

        out.has_astral = out.has_astral || code > 0xFFFF;
        ++out.characters;
        i += length;
    }

    return out;
}

std::optional<std::string> identifier_problem(std::string_view name, Dialect d) {
    if (name.empty()) {
        return "identifier is empty";
    }

    // One walk, decoding properly, because three separate questions turn on
    // it: is this text at all, how many characters is it, and does any of
    // them sit outside the Basic Multilingual Plane.
    const Utf8Scan scan = scan_utf8(name);

    // Validity first. A byte string that is not UTF-8 has no character count
    // worth reporting, and reporting one would describe the wrong problem.
    //
    // Refused on every engine, not just the ones that notice. MySQL takes
    // `CREATE TABLE` with an ill-formed name, silently drops the offending
    // byte, and stores a shorter name -- so the model asks for `caf\xE9`, the
    // database has `caf`, and the diff proposes adding one and dropping the
    // other on every run. Both are destructive, so ensure_schema then refuses
    // the whole diff and the schema cannot be healed at all. MariaDB rejects
    // it outright (error 1300) and SQLite keeps the bytes without caring, so
    // the same name means three different things -- which is exactly the kind
    // of divergence this library exists to remove.
    if (scan.problem) {
        return scan.problem;
    }

    // Counted the way the servers count. MySQL and MariaDB cap an identifier
    // at 64 *characters*, so measuring bytes refused names both engines
    // accept -- a 64-character name of two-byte characters is 128 bytes and
    // perfectly legal, and scaffolding a database containing one produced a
    // model that ensure_schema then would not apply.
    const auto limit = max_identifier_length(d);
    if (scan.characters > limit) {
        return detail::format("identifier is {} characters, limit is {}", scan.characters,
                              limit);
    }

    if (name.find('\0') != std::string_view::npos) {
        return "identifier contains a NUL byte";
    }

    // A character outside the Basic Multilingual Plane -- an emoji, most
    // often -- can be stored in a utf8mb4 column perfectly well, but these
    // servers describe their own schema in utf8mb3: information_schema and
    // SHOW CREATE TABLE both render it as a question mark. So the name can be
    // created and then never read back, and the differ compares what the
    // model says against a '?' forever, proposing a change that cannot settle
    // it. MariaDB refuses such an identifier outright anyway (error 1300).
    //
    // Refusing here turns a permanently red deploy gate into one message. It
    // is only the *metadata* that cannot carry these: stored values are
    // untouched by this, and round-trip byte for byte.
    if (is_mysql_family(d) && scan.has_astral) {
        return "identifier contains a character outside the Basic Multilingual "
               "Plane, which MySQL and MariaDB cannot describe in their own "
               "schema metadata even though they can store it in a column";
    }

    for (const char c : name) {
        if (is_control(c)) {
            return "identifier contains a control character";
        }
    }

    // MySQL rejects trailing spaces outright. SQLite tolerates them, but a
    // name that differs from another only by invisible whitespace is a
    // defect wherever it appears, so the stricter rule applies everywhere.
    //
    // Only trailing, and that asymmetry is the engines' rather than an
    // oversight: a leading space is legal in a quoted identifier on both
    // families, so refusing it would reject a name the servers accept. Odd
    // is not the same as wrong.
    if (name.back() == ' ') {
        return "identifier ends with a space";
    }

    return std::nullopt;
}

std::optional<std::string> collation_problem(std::string_view name) {
    if (name.empty()) {
        return "collation name is empty";
    }

    // Not a length rule and not a spelling rule: this is the whole of the
    // defence. A collation goes into DDL unquoted because there is no
    // quoting that both families accept, so anything that is not a bare word
    // is refused rather than escaped.
    for (const char c : name) {
        const bool word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') || c == '_';
        if (!word) {
            // Printed up to a NUL alone, or what() would end there without the reason.
            return detail::format("collation name '{}' is not a bare word; "
                                  "letters, digits and underscores only",
                                  detail::before_nul(name));
        }
    }

    return std::nullopt;
}

namespace detail {

void require_quotable(std::string_view name, std::string_view what) {
    if (name.empty()) {
        throw query_build_error(
            detail::format("schemata: {} is empty, and no identifier on any engine is", what));
    }
    if (const auto nul = name.find('\0'); nul != std::string_view::npos) {
        if (nul == 0) {
            throw query_build_error(detail::format(
                "schemata: {} starts with a NUL byte, and no identifier can", what));
        }
        // Printed up to the NUL alone, so the message stays a C string.
        throw query_build_error(detail::format(
            "schemata: {} holds a NUL byte after '{}', and no identifier can", what,
            before_nul(name)));
    }
}

} // namespace detail

} // namespace schemata
