#pragma once

#include <array>
#include <cstddef>
#include <string_view>

#include "net_constants.h"

/// <summary>What a name or password may be when it is set: account and character creation and a password change.</summary>
/// <tags>login, account name, character name, password, validation</tags>
/// <remarks>Login, enter game and delete never apply these rules: whatever is already stored keeps working (d-093, d-094).</remarks>
namespace hb::shared::credentials
{
	constexpr std::size_t max_name_length = 10;
	constexpr std::size_t min_new_password_length = 8;
	constexpr std::size_t max_password_length = 10;

	static_assert(max_name_length == hb::shared::limits::AccountNameLen - 1);
	static_assert(max_name_length == hb::shared::limits::CharNameLen - 1);
	static_assert(max_password_length == hb::shared::limits::AccountPassLen - 1);

	/// <summary>Whether a name may contain this character: an ASCII letter or digit.</summary>
	/// <tags>name, character filter</tags>
	[[nodiscard]] constexpr bool is_name_char(char letter)
	{
		return (letter >= 'A' && letter <= 'Z') || (letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9');
	}

	/// <summary>Whether a password may contain this character: printable ASCII, space included.</summary>
	/// <tags>password</tags>
	[[nodiscard]] constexpr bool is_password_char(char letter)
	{
		return letter >= ' ' && letter <= '~';
	}

	/// <summary>Whether this is a printable ASCII character other than space.</summary>
	/// <tags>login, name, e-mail, character filter</tags>
	[[nodiscard]] constexpr bool is_visible_char(char letter)
	{
		return letter > ' ' && letter <= '~';
	}

	namespace detail
	{
		/// <summary>How many ASCII characters a predicate accepts.</summary>
		template <bool (*accepts)(char)>
		[[nodiscard]] consteval std::size_t accepted_count()
		{
			std::size_t count = 0;
			for (int code = 0; code < 128; ++code)
			{
				count += accepts(static_cast<char>(code)) ? 1 : 0;
			}
			return count;
		}

		/// <summary>The ASCII characters a predicate accepts, in order.</summary>
		template <bool (*accepts)(char)>
		[[nodiscard]] consteval auto accepted_chars()
		{
			std::array<char, accepted_count<accepts>()> chars{};
			std::size_t count = 0;
			for (int code = 0; code < 128; ++code)
			{
				if (accepts(static_cast<char>(code)))
				{
					chars[count++] = static_cast<char>(code);
				}
			}
			return chars;
		}

		inline constexpr auto name_char_list = accepted_chars<is_name_char>();
		inline constexpr auto visible_char_list = accepted_chars<is_visible_char>();
	}

	/// <summary>Every character is_name_char accepts, for an input filter.</summary>
	/// <tags>name, character filter</tags>
	inline constexpr std::string_view name_chars{detail::name_char_list.data(), detail::name_char_list.size()};

	/// <summary>Every character is_visible_char accepts, for the login name's input filter.</summary>
	/// <tags>login, name, character filter</tags>
	/// <remarks>Wider than name_chars, so a name stored under an earlier rule can still be entered.</remarks>
	inline constexpr std::string_view visible_chars{detail::visible_char_list.data(), detail::visible_char_list.size()};

	/// <summary>Whether a new account or character may have this name: 1 to 10 letters and digits.</summary>
	/// <tags>create account, create character, name</tags>
	[[nodiscard]] constexpr bool is_valid_new_name(std::string_view name)
	{
		if (name.empty() || name.size() > max_name_length)
		{
			return false;
		}
		for (const char letter : name)
		{
			if (!is_name_char(letter))
			{
				return false;
			}
		}
		return true;
	}

	/// <summary>Whether this may be set as a password: 8 to 10 printable ASCII characters.</summary>
	/// <tags>create account, change password, password</tags>
	/// <remarks>A password is taken exactly as given: spaces at either end are part of it.</remarks>
	[[nodiscard]] constexpr bool is_valid_new_password(std::string_view password)
	{
		if (password.size() < min_new_password_length || password.size() > max_password_length)
		{
			return false;
		}
		for (const char letter : password)
		{
			if (!is_password_char(letter))
			{
				return false;
			}
		}
		return true;
	}
}
