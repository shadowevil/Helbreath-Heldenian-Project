// cast_range.h: how far spells and bow shots reach (d-103: one range for both).
//
// The server clamps a spell's aim to it and refuses a bow shot aimed past it; the client does not shoot past it. Change
// a value here and all of them move.

#pragma once

#include <algorithm>
#include "net_constants.h"

namespace hb::shared::action
{

/// <summary>The tiles a spell or a bow shot reaches from its caster: the view, less its bottom row.</summary>
/// <tags>spell, bow, range, view</tags>
/// <remarks>The rows are not symmetric: the view shows one more above the player than RangeY.</remarks>
namespace cast_range
{
	constexpr int columns = hb::shared::view::RangeX;
	constexpr int rows_up = hb::shared::view::RangeY + 1;
	constexpr int rows_down = hb::shared::view::RangeY;
}

/// <summary>True when the tile this far from the caster (tile minus caster) is in the cast range.</summary>
/// <tags>spell, bow, range</tags>
constexpr bool in_cast_range(int offset_x, int offset_y)
{
	return offset_x >= -cast_range::columns && offset_x <= cast_range::columns
		&& offset_y >= -cast_range::rows_up && offset_y <= cast_range::rows_down;
}

/// <summary>The column nearest to x that the caster's range reaches.</summary>
/// <tags>spell, range, clamp</tags>
constexpr int clamp_cast_column(int x, int caster_x)
{
	return std::clamp(x, caster_x - cast_range::columns, caster_x + cast_range::columns);
}

/// <summary>The row nearest to y that the caster's range reaches.</summary>
/// <tags>spell, range, clamp</tags>
constexpr int clamp_cast_row(int y, int caster_y)
{
	return std::clamp(y, caster_y - cast_range::rows_up, caster_y + cast_range::rows_down);
}

} // namespace hb::shared::action
