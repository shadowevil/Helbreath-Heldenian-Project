// text_lib_ext.h: Game-side extensions for TextLib
//
// Includes text_lib.h and adds game-specific overloads.
// Game code should include this instead of text_lib.h directly.

#pragma once

#include "text_lib.h"
#include "common_types.h"
#include <string_view>


namespace hb::shared::text {

/// <summary>Overload of draw_text taking a hb::shared::render::Color.</summary>
inline void draw_text(int fontId, int x, int y, std::string_view text, const hb::shared::render::Color& color) {
	draw_text(fontId, x, y, text, TextStyle::from_color(color));
}

/// <summary>Overload of draw_text_aligned taking a hb::shared::geometry::GameRectangle.</summary>
inline void draw_text_aligned(int fontId, const hb::shared::geometry::GameRectangle& rect, std::string_view text,
                            const TextStyle& style, Align alignment = Align::TopLeft) {
	draw_text_aligned(fontId, rect.x, rect.y, rect.width, rect.height, text, style, alignment);
}

/// <summary>Overload of draw_text_aligned taking a hb::shared::geometry::GameRectangle and a hb::shared::render::Color.</summary>
inline void draw_text_aligned(int fontId, const hb::shared::geometry::GameRectangle& rect, std::string_view text,
                            const hb::shared::render::Color& color, Align alignment = Align::TopLeft) {
	draw_text_aligned(fontId, rect, text, TextStyle::from_color(color), alignment);
}

/// <summary>Overload of draw_text_aligned taking a hb::shared::render::Color.</summary>
inline void draw_text_aligned(int fontId, int x, int y, int width, int height, std::string_view text,
                            const hb::shared::render::Color& color, Align alignment = Align::TopLeft) {
	draw_text_aligned(fontId, x, y, width, height, text, TextStyle::from_color(color), alignment);
}

} // namespace hb::shared::text
