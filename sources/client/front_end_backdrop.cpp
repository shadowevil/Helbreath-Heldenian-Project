// front_end_backdrop.cpp: The 1920x1080 picture behind a front-end screen

#include "front_end_backdrop.h"
#include "renderer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace hb::client
{
	constexpr float picture_w = 1920.0f;
	constexpr float picture_h = 1080.0f;
	constexpr float fade_share = 0.11f;      // of the picture's width, on each side; no menu art is that near to its edge
	constexpr float fade_per_bar = 3.0f;     // at most this many times the black bar, so a resize eases it in
	constexpr float least_bar_px = 0.99f;    // one window pixel, less rounding
	constexpr int fade_strips = 32;          // straight pieces of the curve, less than half a level from it

	/// <summary>The black over the picture, 0 to 255, at a share of the fade's width from the picture's edge (smoothstep).</summary>
	static std::uint8_t fade_alpha(float share)
	{
		return static_cast<std::uint8_t>(std::lround((1.0f - share * share * (3.0f - 2.0f * share)) * 255.0f));
	}

	/// <summary>Fades the picture inward from its edge at x, width UI units (negative: leftward).</summary>
	static void draw_edge_fade(hb::shared::render::IRenderer& renderer, float x, float width, float y, float h)
	{
		const auto at = [&](int strip) { return x + width * static_cast<float>(strip) / static_cast<float>(fade_strips); };
		const auto black = [](int strip)
		{
			return hb::shared::render::Color(0, 0, 0, fade_alpha(static_cast<float>(strip) / static_cast<float>(fade_strips)));
		};
		// Past the edge too, so no part of a pixel of the picture is left beside it
		const float beside = width > 0.0f ? x - 1.0f : x;
		renderer.draw_gradient_rect(beside, y, 1.0f, h, black(0), black(0));
		for (int strip = 0; strip < fade_strips; strip++)
		{
			// Left to right, whichever way the fade runs
			const int left = width > 0.0f ? strip : strip + 1;
			const int right = width > 0.0f ? strip + 1 : strip;
			renderer.draw_gradient_rect(at(left), y, at(right) - at(left), h, black(left), black(right));
		}
	}

	void draw_front_end_backdrop(hb::shared::render::IRenderer& renderer, hb::shared::render::ITexture* picture,
		const hb::shared::render::art_fit& fit, float src_x, float src_y)
	{
		if (!picture)
			return;
		const float width = picture_w * fit.scale;
		const float height = picture_h * fit.scale;
		renderer.draw_texture_region(picture, src_x, src_y, picture_w, picture_h, fit.origin_x, fit.origin_y, width, height);

		const float bar = fit.origin_x - renderer.get_screen_extent().x;
		if (bar * renderer.ui_scale() < least_bar_px)
			return;
		const float fade = (std::min)(width * fade_share, bar * fade_per_bar);
		draw_edge_fade(renderer, fit.origin_x, fade, fit.origin_y, height);
		draw_edge_fade(renderer, fit.origin_x + width, -fade, fit.origin_y, height);
	}
}
