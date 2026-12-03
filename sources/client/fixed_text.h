#pragma once

#include <algorithm>
#include <span>
#include <string_view>

namespace hb::client
{
	/// <summary>The text of a fixed char field or of the rest of a message: the characters up to its NUL, or all of it when it has none.</summary>
	/// <tags>packet, fixed field, text, terminator</tags>
	/// <remarks>The view points into the field: copy it to keep it longer.</remarks>
	inline std::string_view read_fixed_text(std::span<const char> field)
	{
		const std::string_view text(field.data(), field.size());
		return text.substr(0, text.find('\0'));
	}

	/// <summary>Writes text and its NUL into a fixed char field, cut to the field's size less one. The bytes after the NUL keep their value.</summary>
	/// <tags>packet, fixed field, text, terminator, truncation</tags>
	inline void write_fixed_text(std::span<char> field, std::string_view text)
	{
		if (field.empty()) return;
		text = text.substr(0, text.find('\0')).substr(0, field.size() - 1);
		*std::ranges::copy(text, field.begin()).out = '\0';
	}
}
