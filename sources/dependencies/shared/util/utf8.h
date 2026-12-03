#pragma once

#include <cstddef>
#include <string_view>

namespace hb::shared::utf8
{
	/// <summary>Returns the largest prefix of UTF-8 text within the given byte limit.</summary>
	constexpr std::size_t prefix_size(std::string_view text, std::size_t limit)
	{
		if (limit >= text.size())
			return text.size();

		while (limit > 0 && (static_cast<unsigned char>(text[limit]) & 0xc0) == 0x80)
			--limit;
		return limit;
	}

	/// <summary>Returns the byte size of the first code point in UTF-8 text.</summary>
	constexpr std::size_t first_size(std::string_view text)
	{
		if (text.empty())
			return 0;

		std::size_t size = 1;
		while (size < text.size() && (static_cast<unsigned char>(text[size]) & 0xc0) == 0x80)
			++size;
		return size;
	}
}
