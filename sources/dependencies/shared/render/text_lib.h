// text_lib.h: Unified text rendering API for Helbreath
//
// This is the single entry point for all text rendering in the game.
// The game should only use hb::shared::text:: functions for text rendering.
// Engines provide ITextRenderer (TTF) and IBitmapFont implementations.

#pragma once

#include "text_renderer.h"
#include "bitmap_font.h"
#include "bitmap_font_factory.h"
#include "primitive_types.h"
#include <algorithm>
#include <string_view>

namespace hb::shared::text {

// ============== Font ID System ==============
// TextLib uses integer font IDs. The game defines its own enum that maps to these.
// Font ID 0 is reserved for the default TTF font.
// Bitmap fonts use IDs 1 and up.

constexpr int FONT_ID_DEFAULT = 0;      // TTF font (bundled_font_path, Wine Tahoma)
constexpr int MAX_BITMAP_FONTS = 16;    // Maximum number of bitmap fonts

// ============== Shadow Styles ==============

enum class ShadowStyle {
	None,           // No shadow
	Highlight,      // +1,0 offset with brightened color (PutString_SprFont style)
	TwoPoint,       // 0,+1 and +1,+1 offsets in black (PutString_SprFont3 style)
	ThreePoint,     // +1,+1, 0,+1, +1,0 offsets in black (PutString2 style)
	DropShadow,     // +1,+1 offset in black (simple drop shadow)
	Integrated      // Font handles shadow internally (PutString_SprFont2 style)
};

// ============== Text Style ==============

struct TextStyle
{
	hb::shared::render::Color color{255, 255, 255};
	float alpha = 1.0f;
	ShadowStyle shadow = ShadowStyle::None;
	int fontSize = 0;  // 0 = use default size, ignored for bitmap fonts
	font_weight::type weight = font_weight::regular;  // TTF only, ignored for bitmap fonts
	bool useAdditive = false;  // Use additive blending for bright text on dark sprites
	bool solid_edge = false;   // a left-aligned TTF text's first solid column is at its box's edge when scaled

	constexpr TextStyle() = default;

	constexpr TextStyle(const hb::shared::render::Color& c)
		: color(c) {}

	constexpr TextStyle(const hb::shared::render::Color& c, ShadowStyle s)
		: color(c), shadow(s) {}

	constexpr TextStyle(const hb::shared::render::Color& c, float a)
		: color(c), alpha(a) {}

	constexpr TextStyle(const hb::shared::render::Color& c, float a, ShadowStyle s)
		: color(c), alpha(a), shadow(s) {}

	constexpr TextStyle(const hb::shared::render::Color& c, float a, ShadowStyle s, int size)
		: color(c), alpha(a), shadow(s), fontSize(size) {}

	constexpr TextStyle(const hb::shared::render::Color& c, float a, ShadowStyle s, int size, bool additive, font_weight::type w = font_weight::regular)
		: color(c), alpha(a), shadow(s), fontSize(size), weight(w), useAdditive(additive) {}

	// ============== Factory Methods ==============

	static constexpr TextStyle from_color(const hb::shared::render::Color& c) {
		return TextStyle(c);
	}

	/// <summary>hb::shared::render::Color with 3-point shadow (like PutString2).</summary>
	/// <tags>text shadow, original fidelity, putstring2</tags>
	static constexpr TextStyle with_shadow(const hb::shared::render::Color& c) {
		return TextStyle(c, ShadowStyle::ThreePoint);
	}

	/// <summary>hb::shared::render::Color with 2-point shadow (0,+1 and +1,+1) (like PutString_SprFont3).</summary>
	/// <tags>text shadow, putstring_sprfont3</tags>
	static constexpr TextStyle with_two_point_shadow(const hb::shared::render::Color& c) {
		return TextStyle(c, ShadowStyle::TwoPoint);
	}

	static constexpr TextStyle with_drop_shadow(const hb::shared::render::Color& c) {
		return TextStyle(c, ShadowStyle::DropShadow);
	}

	/// <summary>hb::shared::render::Color with highlight effect (like PutString_SprFont).</summary>
	/// <tags>text highlight, putstring_sprfont</tags>
	static constexpr TextStyle with_highlight(const hb::shared::render::Color& c) {
		return TextStyle(c, ShadowStyle::Highlight);
	}

	/// <summary>hb::shared::render::Color with integrated shadow (like PutString_SprFont2).</summary>
	/// <tags>text shadow, putstring_sprfont2</tags>
	static constexpr TextStyle with_integrated_shadow(const hb::shared::render::Color& c) {
		return TextStyle(c, ShadowStyle::Integrated);
	}

	static constexpr TextStyle transparent(const hb::shared::render::Color& c, float alpha) {
		return TextStyle(c, alpha);
	}

	// ============== Modifier Methods ==============

	constexpr TextStyle with_shadow_style(ShadowStyle s) const {
		return TextStyle(color, alpha, s, fontSize, useAdditive, weight);
	}

	constexpr TextStyle with_alpha(float a) const {
		return TextStyle(color, a, shadow, fontSize, useAdditive, weight);
	}

	constexpr TextStyle with_font_size(int size) const {
		return TextStyle(color, alpha, shadow, size, useAdditive, weight);
	}

	/// <summary>Create a copy with additive blending enabled Use this for bright text (damage numbers) that needs DDraw-like
	/// brightness.</summary>
	/// <tags>damage numbers, additive text, brightness</tags>
	constexpr TextStyle with_additive() const {
		return TextStyle(color, alpha, shadow, fontSize, true, weight);
	}

	constexpr TextStyle with_weight(font_weight::type w) const {
		return TextStyle(color, alpha, shadow, fontSize, useAdditive, w);
	}

	/// <summary>Returns the style for a column of values; the other with_ functions drop it, so it comes last.</summary>
	constexpr TextStyle with_solid_edge() const {
		TextStyle style = *this;
		style.solid_edge = true;
		return style;
	}
};

// ============== Bitmap Font Management ==============

/// <summary>Load and register a bitmap font with explicit character widths TextLib takes ownership of the font - no need to
/// store it elsewhere.</summary>
/// <tags>bitmap font, glyph widths, text rendering</tags>
void load_bitmap_font(int fontId, hb::shared::sprite::ISprite* sprite, char firstChar, char lastChar,
                    int frameOffset, const FontSpacing& spacing);

/// <summary>Load and register a bitmap font with dynamic spacing (width from sprite frames).</summary>
/// <tags>bitmap font, variable spacing, sprite frames</tags>
void load_bitmap_font_dynamic(int fontId, hb::shared::sprite::ISprite* sprite, char firstChar, char lastChar,
                           int frameOffset);

/// <summary>Load and register a pixel font: a TTF recreation of a bitmap font (ITextRenderer::load_pixel_face) that draws,
/// measures and wraps like the bitmap font it replaces, under the same id range. pixel_size is the face's design
/// grid, baseline the px from the draw position to the baseline, space_advance the bitmap font's width for a space.
/// False when the renderer cannot load the face.</summary>
/// <tags>pixel font, ttf, bitmap font recreation</tags>
bool load_pixel_font(int fontId, const char* path, int pixel_size, int baseline, int space_advance);

bool is_bitmap_font_loaded(int fontId);

/// <summary>get a registered bitmap font (for internal use).</summary>
IBitmapFont* get_bitmap_font(int fontId);

// ============== Text Rendering API ==============

/// <summary>fontId: FONT_ID_DEFAULT for TTF, or game-defined bitmap font ID.</summary>
/// <tags>text drawing, font selection, default font</tags>
void draw_text(int fontId, int x, int y, std::string_view text, const TextStyle& style);

/// <summary>draw text aligned within a rectangle (x, y, width, height) — single line, no wrapping Use Align flags:
/// Align::Left, Align::HCenter, Align::Right, Align::Top, Align::VCenter, Align::Bottom Combine with bitwise OR:
/// Align::HCenter | Align::VCenter, or use presets: Align::Center.</summary>
/// <tags>text alignment, centre, right align, single line</tags>
void draw_text_aligned(int fontId, int x, int y, int width, int height, std::string_view text,
                     const TextStyle& style, Align alignment = Align::TopLeft);

/// <summary>draw text with word-wrapping within a rectangle — splits long text into multiple lines.</summary>
/// <tags>word wrap, multi-line text, text box</tags>
void draw_text_wrapped(int fontId, int x, int y, int width, int height, std::string_view text,
                     const TextStyle& style, Align alignment = Align::TopLeft);

// ============== Text Measurement ==============

TextMetrics measure_text(int fontId, std::string_view text);

/// <summary>Measures text as a draw with style lays it out: a TTF font at the style's fontSize (0 = the font's own).</summary>
/// <tags>text measurement, font size, text fit</tags>
/// <remarks>The width is truncated; it counts the style's weight, not the shadow. Pixel and bitmap fonts have one size, so for those this is
/// measure_text(fontId, text).</remarks>
TextMetrics measure_text(int fontId, std::string_view text, const TextStyle& style);

/// <summary>The width a draw with style gives the text at the UI scale in force (ITextRenderer::measure_drawn_width). Pixel
/// and bitmap fonts draw as wide as they measure.</summary>
/// <tags>text measurement, ui scale, text fit</tags>
int measure_drawn_width(int fontId, std::string_view text, const TextStyle& style = {});

/// <summary>A pixel font's text at x, centred vertically on its glyphs' ink (not its line box) in the band top..top + height,
/// logical px; nothing for any other font.</summary>
/// <tags>pixel font, vertical centring, ink bounds, labels</tags>
void draw_pixel_text_centred(int fontId, int x, int top, int height, std::string_view text, const TextStyle& style);

int get_fitting_char_count(int fontId, std::string_view text, int maxWidth, font_weight::type weight = font_weight::regular);

int get_line_height(int fontId);

int measure_wrapped_text_height(int fontId, std::string_view text, int maxWidth, font_weight::type weight = font_weight::regular);

// ============== Batching ==============
// For DDraw, text rendering requires DC acquisition. Wrap multiple text calls
// in Begin/End for better performance. SFML ignores these (no-op).

void begin_batch();
void end_batch();

class ScopedBatch
{
public:
	ScopedBatch() { begin_batch(); }
	~ScopedBatch() { end_batch(); }

	ScopedBatch(const ScopedBatch&) = delete;
	ScopedBatch& operator=(const ScopedBatch&) = delete;
};

} // namespace hb::shared::text
