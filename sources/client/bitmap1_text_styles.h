#pragma once

// GameFont::Bitmap1 (Black Chancery) keeps its 3.82 colouring (d-048, HH-0161), the exception to the unified
// dialog styles of d-046 (dialog_text_styles.h), which cover the default face. 3.82 drew this face with
// PutString_SprFont: the black sheet-000 glyphs with a tint added per channel in RGB565 units (clamped to
// 1..31 / 1..63), over a copy at +1,0 tinted 11,7,6 more. TextStyle::with_highlight draws that copy, its
// colour raised by +90, +28, +49 in 8 bits (text_lib GetHighlightColor). Unlike 3.82 the copy is raised from the
// clamped colour, so a channel tinted 0 comes out up to one RGB565 step brighter on the copy.

#include "primitive_types.h"
#include "text_lib.h"

#include <algorithm>
#include <cstdint>

namespace hb::client::bitmap1_text
{
	/// <summary>Returns the colour a PutString_SprFont tint gave the black glyphs; tint 0,0,0 drew the sprite
	/// untinted (black).</summary>
	/// <tags>bitmap1 font, 3.82 tint, rgb565</tags>
	constexpr hb::shared::render::Color from_tint(int r, int g, int b)
	{
		if (r == 0 && g == 0 && b == 0)
			return hb::shared::render::Color::Black();
		const auto expand = [](int tint, int max)
		{
			return static_cast<uint8_t>((std::clamp(tint, 1, max) * 255 + max / 2) / max);
		};
		return {expand(r, 31), expand(g, 63), expand(b, 31)};
	}

	/// <summary>Returns the colour PutString_SprFont2 gave an RGB: cut to RGB565 (ColorTransferRGB) and added as the tint.</summary>
	/// <tags>bitmap1 font, 3.82 tint, rgb565</tags>
	constexpr hb::shared::render::Color from_rgb(int r, int g, int b)
	{
		return from_tint(r >> 3, g >> 2, b >> 3);
	}

	// The 3.82 tints, by use (the PutString_SprFont arguments in the comment)
	constexpr hb::shared::render::Color spell_name = from_tint(1, 1, 8);              // RGB(8,4,66): castable, or not yet learned in the shop
	constexpr hb::shared::render::Color spell_name_hover = from_tint(250, 250, 250);  // white: under the cursor
	constexpr hb::shared::render::Color spell_name_dim = from_tint(5, 5, 5);          // RGB(41,20,41): too little mana, or learned in the shop
	constexpr hb::shared::render::Color button = from_tint(0, 0, 7);                  // RGB(8,4,58): a text button at rest
	constexpr hb::shared::render::Color button_hover = from_tint(6, 6, 20);           // RGB(49,24,165): under the cursor; Manufacture's "Try Now!" at rest
	constexpr hb::shared::render::Color button_off = from_tint(15, 15, 15);           // RGB(123,61,123): Exchange while it cannot be pressed
	constexpr hb::shared::render::Color manufacture_off = from_tint(10, 10, 10);      // RGB(82,40,82): Manufacture without a valid recipe
	constexpr hb::shared::render::Color try_now_hover = from_tint(16, 16, 30);        // RGB(132,65,247): Manufacture's "Try Now!" under the cursor
	constexpr hb::shared::render::Color creating = from_tint(20, 6, 6);               // RGB(165,24,49): "Creating..."
	constexpr hb::shared::render::Color fishing_chance = from_tint(10, 0, 0);         // RGB(82,4,8): the fishing chance
	// PutString_SprFont2 (the integrated shadow): the super attack count, weapon mastered or not
	constexpr hb::shared::render::Color super_attack = from_rgb(220, 200, 200);       // RGB(222,202,206)
	constexpr hb::shared::render::Color super_attack_unmastered = from_rgb(10, 10, 10); // RGB(8,8,8)

	// Not in 3.82 (the INT requirement is ours): the dark red 3.82 gave its warning notices, RGB(100,10,10)
	constexpr hb::shared::render::Color spell_name_int_low{100, 10, 10};

	static_assert(spell_name.r == 8 && spell_name.g == 4 && spell_name.b == 66);
	static_assert(spell_name_dim.r == 41 && spell_name_dim.g == 20 && spell_name_dim.b == 41);

	/// <summary>Returns the face's 3.82 text style (PutString_SprFont): the colour over its +1,0 highlight copy, tinted
	/// 11,7,6 more.</summary>
	/// <tags>bitmap1 font, highlight, text style</tags>
	constexpr hb::shared::text::TextStyle style(const hb::shared::render::Color& color)
	{
		return hb::shared::text::TextStyle::with_highlight(color);
	}
}
