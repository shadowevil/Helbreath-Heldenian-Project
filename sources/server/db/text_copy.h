#pragma once

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>

namespace hb::server::db
{
	/// <summary>Copies text into a fixed char field of a struct that still holds names as arrays, truncating to fit.</summary>
	/// <tags>text, boundary, legacy field</tags>
	/// <remarks>Stops at the first NUL of the text, always NUL-terminates and zeroes the rest of the field; an empty span is left alone. Drops out once the owning struct holds a std::string.</remarks>
	inline void copy_text(std::span<char> dest, std::string_view text)
	{
		if (dest.empty())
			return;
		const std::string_view clipped = text.substr(0, text.find('\0'));
		const std::size_t count = (std::min)(clipped.size(), dest.size() - 1);
		std::copy_n(clipped.data(), count, dest.begin());
		std::fill(dest.begin() + count, dest.end(), '\0');
	}

	/// <summary>The same copy for a char array.</summary>
	template <std::size_t N>
	void copy_text(char (&dest)[N], std::string_view text)
	{
		copy_text(std::span<char>(dest, N), text);
	}
}
