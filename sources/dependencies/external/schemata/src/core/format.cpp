#include "core/format.h"

namespace schemata::detail {

std::string vformat(std::string_view fmt, std::format_args args) {
    return std::vformat(fmt, args);
}

} // namespace schemata::detail
