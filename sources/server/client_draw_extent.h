#pragma once

#include "net_constants.h"

namespace hb::server
{

/// <summary>The furthest tile from the player the client draws, and so the furthest it can cast the rod at.</summary>
/// <tags>fishing rod, range, view</tags>
/// <remarks>The client computes its draw window in pixels (screen_on_game_draw_objects.cpp, visMinX to visMaxY, at 800x600) and holds no tile value to share. At rest that is column -13 to +12 and row -10 to +10; mid-step the camera trails the player's tile by up to 32 pixels, which adds one tile: column -14 to +13, row -11 to +11. That is the view plus two.</remarks>
namespace client_draw_extent
{
	constexpr int columns = hb::shared::view::RangeX + 2;
	constexpr int rows = hb::shared::view::CenterY + 2;
	static_assert(columns == 14 && rows == 11, "the view changed: work out the client's draw window again");
}

/// <summary>True when the tile this far from the player (tile minus player) is one the client can draw.</summary>
/// <tags>fishing rod, range, view</tags>
constexpr bool in_client_draw_extent(int offset_x, int offset_y)
{
	return offset_x >= -client_draw_extent::columns && offset_x <= client_draw_extent::columns
		&& offset_y >= -client_draw_extent::rows && offset_y <= client_draw_extent::rows;
}

} // namespace hb::server
