// game_fonts.h: Game-specific font identifiers and spacing data
//
// Defines the font IDs used by the game. These IDs are passed to TextLib
// functions. TextLib owns the font objects, game owns the ID definitions.
//////////////////////////////////////////////////////////////////////

#pragma once

#include "text_lib.h"

// Game-specific font identifiers
// Using plain enum (not enum class) for implicit conversion to int
namespace GameFont
{
	enum ID : int
	{
		// TTF Font (hb::shared::text::bundled_font_path, Wine Tahoma)
		Default = hb::shared::text::FONT_ID_DEFAULT,

		// Pixel fonts (loaded during Screen_Loading): the TTFs that replaced sprite_fonts sheets 000 and 001
		Bitmap1 = 1,        // fonts/black_chancery_lining.ttf - the main interface font
		Bitmap2 = 2,        // fonts/avqest.ttf - the secondary font
		// The one bitmap font left: the number font from sprite_fonts sheet 002, frames 30-39
		Numbers = 3,
		// Pixel fonts: TTF recreations of the old sprite_fonts sheet 003
		SprFont3_0 = 4,     // large, fonts/deathblow.ttf
		SprFont3_1 = 5,     // medium, fonts/woundcut.ttf
		SprFont3_2 = 6,     // small, fonts/scratchmark.ttf
	};

	// A pixel font's face and the bitmap layout it keeps: its pixel size (the design grid of the traced
	// fonts; for Black Chancery and AvQest the size that matches the old glyph heights), the baseline below
	// the draw position, and the 5 px space of the old bitmap fonts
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
		{Bitmap1, "fonts/black_chancery_lining.ttf", 18, 15},
		// AvQest: caps 11 px (old sheet 001), baseline 13 px below the top
		{Bitmap2, "fonts/avqest.ttf", 18, 13},
		{SprFont3_0, "fonts/deathblow.ttf", 16, 11},
		{SprFont3_1, "fonts/woundcut.ttf", 16, 11},
		{SprFont3_2, "fonts/scratchmark.ttf", 16, 9},
	};

	// Register every pixel font with TextLib; the path of the first that fails to load, or nullptr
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

	// Font spacing data for Numbers ('0' to '9')
	inline const int NumbersWidths[] = { 6, 4, 6, 6, 6, 6, 6, 6, 6, 6 };

	// get FontSpacing for a given font ID
	// Returns spacing data for fonts that need explicit widths
	// Returns empty spacing (useDynamicSpacing=true) for dynamic-width fonts
	inline hb::shared::text::FontSpacing GetFontSpacing(ID fontId)
	{
		hb::shared::text::FontSpacing spacing;

		switch (fontId)
		{
			case Numbers:
				spacing.charWidths.assign(NumbersWidths,
					NumbersWidths + sizeof(NumbersWidths) / sizeof(NumbersWidths[0]));
				spacing.defaultWidth = 6;
				break;

			default:
				// Dynamic-width fonts
				spacing.useDynamicSpacing = true;
				break;
		}

		return spacing;
	}
}
