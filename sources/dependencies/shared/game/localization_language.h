#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace hb::shared
{
	enum class localization_language : std::uint8_t
	{
		english = 0
	};

	inline constexpr std::array supported_localization_languages{localization_language::english};

	/// <summary>Checks a language ID received from settings or the network.</summary>
	constexpr bool is_supported_localization_language(localization_language language)
	{
		for (const auto supported : supported_localization_languages)
		{
			if (language == supported) return true;
		}
		return false;
	}

	/// <summary>Returns the language pack's locale code.</summary>
	constexpr std::string_view localization_locale_code(localization_language language)
	{
		switch (language)
		{
		case localization_language::english: return "enUS";
		}
		return {};
	}

	/// <summary>Returns the language's name for the language selector.</summary>
	constexpr std::string_view localization_language_display_name(localization_language language)
	{
		switch (language)
		{
		case localization_language::english: return "English";
		}
		return {};
	}
}
