// The game's font ids and the pixel-font table; TextLib owns the font objects, the game owns the ids.

#pragma once

#include "text_lib.h"

// Plain enum, not enum class, so the ids convert to int implicitly.
namespace GameFont
{
	enum ID : int
	{
		// TTF Font (hb::shared::text::bundled_font_path, Wine Tahoma)
		Default = hb::shared::text::FONT_ID_DEFAULT,

		// Pixel fonts (loaded during Screen_Loading): the TTFs that replaced sprite_fonts sheets 000 and 001
		Bitmap1 = 1,        // data/general/fonts/black_chancery_lining.ttf - the main interface font
		Bitmap2 = 2,        // data/general/fonts/avqest.ttf - the secondary font
		Numbers = 3,        // data/general/fonts/wine_tahoma_bold.ttf - the HP / MP / SP numbers (was sprite_fonts 002's digits)
		// Pixel fonts: TTF recreations of the old sprite_fonts sheet 003
		SprFont3_0 = 4,     // large, data/general/fonts/deathblow.ttf
		SprFont3_1 = 5,     // medium, data/general/fonts/woundcut.ttf
		SprFont3_2 = 6,     // small, data/general/fonts/scratchmark.ttf
	};

	/// <summary>A pixel font's face and the bitmap layout it keeps: its pixel size, the baseline below the draw position, and the 5 px space of the old bitmap fonts.</summary>
	/// <tags>ttf, bitmap font layout, 3.82 match</tags>
	/// <remarks>The size is the design grid of the traced fonts; for Black Chancery and AvQest it is the size that matches the old glyph heights.</remarks>
	struct pixel_font_spec
	{
		ID id;
		const char* path;
		int size;
		int baseline;
	};
	constexpr int pixel_font_space = 5;
	inline constexpr pixel_font_spec pixel_fonts[] = {
		// Black Chancery with lining digits: cap height 12 px (old sheet 000), baseline 15 px below the top
		{Bitmap1, "data/general/fonts/black_chancery_lining.ttf", 18, 15},
		// AvQest: caps 11 px (old sheet 001), baseline 13 px below the top
		{Bitmap2, "data/general/fonts/avqest.ttf", 18, 13},
		{SprFont3_0, "data/general/fonts/deathblow.ttf", 16, 11},
		{SprFont3_1, "data/general/fonts/woundcut.ttf", 16, 11},
		{SprFont3_2, "data/general/fonts/scratchmark.ttf", 16, 9},
		// The HP / MP / SP numbers (was the digit strip in sprite_fonts 002): Wine Tahoma Bold, digits 8 px tall like
		// the old strip, baseline 9. A real bold replaces the fake bold, which split into two copies at higher
		// resolutions (user, 2026-11-26)
		{Numbers, "data/general/fonts/wine_tahoma_bold.ttf", 11, 9},
	};

	/// <summary>Registers every pixel font with TextLib; returns the path of the first that fails to load, or nullptr.</summary>
	/// <tags>ttf, loading screen</tags>
	inline const char* load_pixel_fonts()
	{
		const char* failed = nullptr;
		for (const pixel_font_spec& spec : pixel_fonts)
		{
			if (!hb::shared::text::load_pixel_font(spec.id, spec.path, spec.size, spec.baseline, pixel_font_space)
				&& !failed)
				failed = spec.path;
		}
		return failed;
	}
}
