#pragma once

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace hb::server
{
	/// <summary>The text in a fixed char field: everything before its first NUL, or the whole field when it has none.</summary>
	/// <tags>text, wire field, boundary, security</tags>
	/// <remarks>A peer can send a field with no terminator, so a wire field is read only through this, never as a C string. The view points into the field: copy it to keep it past the message.</remarks>
	template <std::size_t N>
	[[nodiscard]] std::string_view wire_text(const char (&field)[N])
	{
		const char* const end = std::find(field, field + N, '\0');
		return std::string_view(field, static_cast<std::size_t>(end - field));
	}
}
