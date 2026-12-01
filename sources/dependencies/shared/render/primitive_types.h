// primitive_types.h: Shared types for primitive rendering
//
// Color and BlendMode used by IRenderer primitive drawing methods.

#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

namespace hb::shared::render {

struct Color
{
	uint8_t r = 0, g = 0, b = 0, a = 255;

	constexpr Color() = default;
	constexpr Color(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255)
		: r(r_), g(g_), b(b_), a(a_) {}

	static constexpr Color Black(uint8_t a = 255) { return {0, 0, 0, a}; }
	static constexpr Color White(uint8_t a = 255) { return {255, 255, 255, a}; }
};

enum class BlendMode : uint8_t
{
	Alpha,      // Normal alpha blending (default)
	Additive    // Additive blending (glow effects)
};

/// <summary>Sampling of a texture loaded with IRenderer::create_texture_from_file. smooth: bilinear with mipmaps (scaled art).
/// nearest: no filtering and no mipmaps, so stretched 1 px rows and 9-slice edges stay sharp and atlas neighbours
/// never bleed in (pixel-art kits).</summary>
/// <tags>texture sampling, mipmaps, bilinear, pixel art</tags>
enum class texture_filter : uint8_t
{
	smooth,
	nearest
};

/// <summary>The window pixels a target's UI view draws on (IRenderer::ui_pixel_grid).</summary>
/// <tags>pixel snapping, ui scale, crisp rendering</tags>
/// <remarks>Pixel n's left edge is at UI unit x + n * unit_x, its top edge at y + n * unit_y, in the target's real (whole)
/// viewport, so a draw between those units covers whole pixels.</remarks>
struct pixel_grid
{
	float x = 0.0f;
	float y = 0.0f;
	float unit_x = 1.0f;
	float unit_y = 1.0f;
	float scale = 0.0f;   // IRenderer::ui_scale
};

/// <summary>An image in memory: rgba holds width * height * 4 bytes, row by row (straight alpha).</summary>
/// <tags>image loading, pixels, baked texture</tags>
struct image_pixels
{
	int width = 0;
	int height = 0;
	std::vector<uint8_t> rgba;
};

/// <summary>Colour and blend of an IRenderer::draw_texture_region call.</summary>
/// <tags>vertex colour, blend, tint, ui art</tags>
/// <remarks>The colour multiplies every texel (white = unchanged; tint white masks, not black ones) and its alpha multiplies
/// the draw's alpha. Alpha blending draws over the target; additive adds texel * colour * alpha to it.</remarks>
struct draw_tint
{
	Color color = Color::White();
	BlendMode blend = BlendMode::Alpha;
};

/// <summary>The window's visible area in UI units (IRenderer::get_screen_extent); fractional in stretch.</summary>
/// <tags>screen space, window area, letterbox, ui units</tags>
struct screen_extent
{
	float x = 0.0f;
	float y = 0.0f;
	float width = 0.0f;
	float height = 0.0f;
};

/// <summary>Window pixel of UI unit 0 (IRenderer::ui_origin); fractional when the UI rect is centred on an odd leftover.</summary>
/// <tags>pixel snapping, ui origin, crisp rendering</tags>
struct pixel_origin
{
	float x = 0.0f;
	float y = 0.0f;
};

/// <summary>A UI position (unit) snapped to a whole window pixel: a unit lands at origin + unit * scale, so round that sum,
/// not the unit alone. origin is ui_origin().x or .y, scale is ui_scale().</summary>
/// <tags>pixel snapping, crisp, ui scale</tags>
inline float snap_to_pixel(float unit, float origin, float scale)
{
	return (std::round(origin + unit * scale) - origin) / scale;
}

/// <summary>A source image of art_w x art_h pixels fitted to an extent's height, centred across: UI units = origin + art
/// pixels * scale.</summary>
/// <tags>height fit, crop, background art, ui scale</tags>
/// <remarks>Its sides are cropped by an extent narrower than it, and end in black beside it in a wider one (d-125).</remarks>
struct art_fit
{
	float scale = 1.0f;
	float origin_x = 0.0f;
	float origin_y = 0.0f;

	float x(float art_x) const { return origin_x + art_x * scale; }
	float y(float art_y) const { return origin_y + art_y * scale; }
};

inline art_fit height_fit(const screen_extent& extent, float art_w, float art_h)
{
	art_fit fit;
	fit.scale = extent.height / art_h;
	fit.origin_x = extent.x + (extent.width - art_w * fit.scale) / 2.0f;
	fit.origin_y = extent.y + (extent.height - art_h * fit.scale) / 2.0f;
	return fit;
}

} // namespace hb::shared::render
