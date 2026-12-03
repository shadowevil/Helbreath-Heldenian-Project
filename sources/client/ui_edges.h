#pragma once

#include "global_def.h"   // before renderer_factory.h: render_constants.h defines LOGICAL_WIDTH unless it comes first
#include "renderer_factory.h"
#include <algorithm>
#include <cmath>

namespace hb::client
{

/// <summary>The window's edges in whole UI units, for screen-space UI that docks to the window rather than the 800x600 UI rect.</summary>
/// <tags>widescreen, window edges, ui scaling</tags>
/// <remarks>Exactly 0..800 x 0..600 when the window shows the UI rect alone (4:3, letterbox), wider in a widescreen window or stretch (about -134..934 at 16:9), taller in a window narrower than 4:3.</remarks>
struct window_edges
{
	int left = 0;
	int right = 0;   // one past the last unit, as the logical width is
	int top = 0;
	int bottom = 0;  // one past the last unit

	bool operator==(const window_edges&) const = default;

	/// <summary>Returns x for a box w wide, moved only as far as it takes to stay inside the window; left wins when it cannot fit.</summary>
	int clamp_x(int x, int w) const { return std::max(left, std::min(x, right - w)); }
	int clamp_y(int y, int h) const { return std::max(top, std::min(y, bottom - h)); }

	/// <summary>Keeps a box placed at x, y inside the window, with LOGICAL_MAX_X / LOGICAL_MAX_Y as the last whole unit.</summary>
	/// <remarks>The NPC-dialog placement rule, unchanged at 4:3.</remarks>
	template<typename T>
	void place_inside(T& x, T& y, int w, int h) const
	{
		x = static_cast<T>(clamp_x(x, w + 1));
		y = static_cast<T>(clamp_y(y, h + 1));
	}
};

/// <summary>Returns the window's edges from the renderer's screen extent, rounded outward to whole units; with no renderer, the UI rect.</summary>
/// <tags>widescreen, window edges, ui scaling</tags>
/// <remarks>An edge within snap of a whole unit is that unit, so float residue never moves a 4:3 edge by 1.</remarks>
inline window_edges ui_edges()
{
	window_edges edges{0, LOGICAL_WIDTH(), 0, LOGICAL_HEIGHT()};
	if (const hb::shared::render::IRenderer* renderer = hb::shared::render::Renderer::get())
	{
		const hb::shared::render::screen_extent extent = renderer->get_screen_extent();
		if (extent.width > 0.0f && extent.height > 0.0f)
		{
			constexpr float snap = 0.01f;
			edges.left = static_cast<int>(std::floor(extent.x + snap));
			edges.right = static_cast<int>(std::ceil(extent.x + extent.width - snap));
			edges.top = static_cast<int>(std::floor(extent.y + snap));
			edges.bottom = static_cast<int>(std::ceil(extent.y + extent.height - snap));
		}
	}
	return edges;
}

/// <summary>Returns the chat input line's x: its place on the UI rect, moved with the window's left edge.</summary>
/// <tags>chat input, widescreen</tags>
inline int chat_input_x()
{
	return ui_edges().left + CHAT_INPUT_X();
}

} // namespace hb::client
