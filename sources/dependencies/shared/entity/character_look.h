#pragma once

/// <summary>The looks a player may choose for a new character; the client offers exactly these and the server accepts no others (HH-0452).</summary>
/// <tags>character creation, appearance, gender, skin, hair, underwear, validation</tags>
namespace hb::shared::character_look
{
	constexpr int first_gender = 1;
	constexpr int last_gender = 2;
	constexpr int first_skin = 1;
	constexpr int last_skin = 3;
	constexpr int first_hair_style = 0;
	constexpr int last_hair_style = 7;
	constexpr int first_hair_color = 32; // the hair range of the colour palette
	constexpr int last_hair_color = 47;
	constexpr int first_underwear = 0;
	constexpr int last_underwear = 7;

	[[nodiscard]] constexpr bool is_gender(int value) { return value >= first_gender && value <= last_gender; }
	[[nodiscard]] constexpr bool is_skin(int value) { return value >= first_skin && value <= last_skin; }
	[[nodiscard]] constexpr bool is_hair_style(int value) { return value >= first_hair_style && value <= last_hair_style; }
	[[nodiscard]] constexpr bool is_new_hair_color(int value) { return value >= first_hair_color && value <= last_hair_color; }
	[[nodiscard]] constexpr bool is_underwear(int value) { return value >= first_underwear && value <= last_underwear; }

	/// <summary>Puts each part of a stored look that a client cannot draw on its first value. The hair colour is no part of it: a colour without a tint draws untinted.</summary>
	/// <tags>character load, character list, appearance, validation</tags>
	constexpr void bound_stored(int& gender, int& skin, int& hair_style, int& underwear)
	{
		if (!is_gender(gender)) gender = first_gender;
		if (!is_skin(skin)) skin = first_skin;
		if (!is_hair_style(hair_style)) hair_style = first_hair_style;
		if (!is_underwear(underwear)) underwear = first_underwear;
	}
}
