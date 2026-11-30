#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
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

	/// <summary>An account name from a wire field, lowercased as accounts are stored.</summary>
	/// <tags>login, account name, wire field</tags>
	template <std::size_t N>
	[[nodiscard]] std::string account_name_text(const char (&field)[N])
	{
		std::string name(wire_text(field));
		for (char& letter : name)
		{
			letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
		}
		return name;
	}

	/// <summary>Whether text leaves room for the terminator in a field of this size.</summary>
	/// <tags>login, wire field, length</tags>
	/// <remarks>False for a wire field sent with no NUL. Such text is refused, never cut to fit: cut, it could match another account, character or password.</remarks>
	[[nodiscard]] constexpr bool fits_field(std::string_view text, std::size_t field_size)
	{
		return text.size() < field_size;
	}
}
