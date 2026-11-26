#pragma once

#include <format>
#include <string>
#include <string_view>

namespace schemata::detail {

/// std::vformat, compiled once, in core/format.cpp.
///
/// The library writes its SQL and its messages with std::format, some seven
/// hundred calls. std::format is a template whose body is std::vformat, and
/// std::vformat is inline: every object that calls it compiled the whole of
/// the formatting machinery -- the parser, a formatter for each argument type,
/// the output buffer -- and an MSVC Debug archive kept every object's copy
/// (SCH-0032). Here it is compiled in one object, and each call keeps only
/// the packing of its arguments. Code in src/ calls detail::format, never
/// std::format; the debug_archive_size test notices when it does at scale.
[[nodiscard]] std::string vformat(std::string_view fmt, std::format_args args);

/// std::format, by way of the one vformat above. The format string is
/// checked against the arguments at compile time, as std::format's is.
template <class... Args>
[[nodiscard]] std::string format(std::format_string<Args...> fmt, Args&&... args) {
    return detail::vformat(fmt.get(), std::make_format_args(args...));
}

} // namespace schemata::detail
