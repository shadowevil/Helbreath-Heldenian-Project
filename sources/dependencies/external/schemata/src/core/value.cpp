#include <schemata/core/value.h>

#include <charconv>
#include <format>

#include <schemata/core/error.h>

#include "core/format.h"

namespace schemata {
namespace {

// Every refusal below is a conversion_error. These read what an engine hands
// back, so text that is not a date is stored data somebody else wrote, and a
// caller has to be able to catch it as a schemata::error -- not a programmer's
// mistake to be reported outside the hierarchy.

/// Read exactly `count` decimal digits starting at `pos`, advancing it.
[[nodiscard]] int take_digits(std::string_view text, std::size_t& pos, std::size_t count,
                              std::string_view what) {
    if (pos + count > text.size()) {
        throw conversion_error(
            detail::format("schemata: '{}' is not a valid timestamp: {} is truncated", text, what));
    }
    int        value = 0;
    const auto first = text.data() + pos;
    const auto result = std::from_chars(first, first + count, value);
    if (result.ec != std::errc{} || result.ptr != first + count) {
        throw conversion_error(
            detail::format("schemata: '{}' is not a valid timestamp: {} is not numeric", text, what));
    }
    pos += count;
    return value;
}

void expect(std::string_view text, std::size_t& pos, char wanted) {
    if (pos >= text.size() || text[pos] != wanted) {
        throw conversion_error(detail::format(
            "schemata: '{}' is not a valid timestamp: expected '{}' at offset {}",
            text, wanted, pos));
    }
    ++pos;
}

[[nodiscard]] std::chrono::sys_days read_date_part(std::string_view text, std::size_t& pos) {
    const int y = take_digits(text, pos, 4, "year");
    expect(text, pos, '-');
    const unsigned mo = static_cast<unsigned>(take_digits(text, pos, 2, "month"));
    expect(text, pos, '-');
    const unsigned d = static_cast<unsigned>(take_digits(text, pos, 2, "day"));

    const std::chrono::year_month_day ymd{std::chrono::year{y},
                                          std::chrono::month{mo},
                                          std::chrono::day{d}};
    if (!ymd.ok()) {
        throw conversion_error(
            detail::format("schemata: '{}' is not a valid date", text));
    }
    return std::chrono::sys_days{ymd};
}

} // namespace

ColumnType Value::kind() const {
    return std::visit(
        [](const auto& v) -> ColumnType {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, bool>) {
                return ColumnType::boolean;
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return ColumnType::int64;
            } else if constexpr (std::is_same_v<T, std::uint64_t>) {
                return ColumnType::uint64;
            } else if constexpr (std::is_same_v<T, double>) {
                return ColumnType::real;
            } else if constexpr (std::is_same_v<T, std::string>) {
                return ColumnType::text;
            } else if constexpr (std::is_same_v<T, Blob>) {
                return ColumnType::blob;
            } else {
                // monostate: null carries no type of its own.
                return ColumnType::text;
            }
        },
        storage_);
}

// ---------------------------------------------------------------------------

std::string format_timestamp(timestamp value) {
    // floor rounds toward negative infinity, so the remainder below is never
    // negative even for instants before the epoch.
    const auto days = std::chrono::floor<std::chrono::days>(value);
    const std::chrono::year_month_day ymd{days};

    auto rest = value - days;
    const auto h = std::chrono::duration_cast<std::chrono::hours>(rest);
    rest -= h;
    const auto m = std::chrono::duration_cast<std::chrono::minutes>(rest);
    rest -= m;
    const auto s = std::chrono::duration_cast<std::chrono::seconds>(rest);
    rest -= s;

    return detail::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:06}",
                          static_cast<int>(ymd.year()),
                          static_cast<unsigned>(ymd.month()),
                          static_cast<unsigned>(ymd.day()),
                          h.count(),
                          m.count(),
                          s.count(),
                          rest.count());
}

std::string format_date(date value) {
    return detail::format("{:04}-{:02}-{:02}",
                          static_cast<int>(value.year()),
                          static_cast<unsigned>(value.month()),
                          static_cast<unsigned>(value.day()));
}

timestamp parse_timestamp(std::string_view text) {
    std::size_t pos  = 0;
    const auto  days = read_date_part(text, pos);

    // A bare date is a valid timestamp at midnight, which is what a DATE
    // column read into a timestamp field produces.
    if (pos >= text.size()) {
        return timestamp{std::chrono::duration_cast<std::chrono::microseconds>(
            days.time_since_epoch())};
    }

    // Both separators appear in the wild: MySQL hands back a space, ISO-8601
    // and some tooling use 'T'.
    if (text[pos] == ' ' || text[pos] == 'T') {
        ++pos;
    } else {
        throw conversion_error(detail::format(
            "schemata: '{}' is not a valid timestamp: expected a date/time separator", text));
    }

    const int h = take_digits(text, pos, 2, "hour");
    expect(text, pos, ':');
    const int mi = take_digits(text, pos, 2, "minute");
    expect(text, pos, ':');
    const int s = take_digits(text, pos, 2, "second");

    // The fractional part is optional and of any length: engines trim
    // trailing zeroes, and a column declared without a scale has none at all.
    std::int64_t micros = 0;
    if (pos < text.size() && text[pos] == '.') {
        ++pos;
        int digits = 0;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            if (digits < 6) {
                micros = micros * 10 + (text[pos] - '0');
                ++digits;
            }
            // Anything beyond microseconds is discarded rather than rounded:
            // the storage cannot hold it either.
            ++pos;
        }
        for (; digits < 6; ++digits) {
            micros *= 10;
        }
    }

    if (pos != text.size()) {
        throw conversion_error(detail::format(
            "schemata: '{}' is not a valid timestamp: trailing text at offset {}", text, pos));
    }

    if (h > 23 || mi > 59 || s > 60) {
        // 60 is tolerated for a leap second, which some sources emit.
        throw conversion_error(
            detail::format("schemata: '{}' is not a valid time of day", text));
    }

    return timestamp{std::chrono::duration_cast<std::chrono::microseconds>(
                         days.time_since_epoch()) +
                     std::chrono::hours{h} + std::chrono::minutes{mi} +
                     std::chrono::seconds{s} + std::chrono::microseconds{micros}};
}

date parse_date(std::string_view text) {
    std::size_t pos = 0;
    const auto  days = read_date_part(text, pos);
    // A trailing time part is ignored: reading a DATETIME column into a date
    // field is a narrowing the caller asked for.
    return date{days};
}

} // namespace schemata
