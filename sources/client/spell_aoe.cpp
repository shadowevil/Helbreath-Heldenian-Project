// spell_aoe.cpp: Spell area-of-effect tile calculator
//
// Calculates which tiles are affected by a spell based on server logic.
// Used by the debug spell targeting overlay.

#include "spell_aoe.h"
#include "magic.h"
#include "game_geometry.h"
#include <cstdlib>

/// <summary>Adds a tile unless it is already present or the list is full; returns the new count.</summary>
static int add_unique(spell_aoe_tile* tiles, int count, int maxCount, int x, int y)
{
	if (count >= maxCount) return count;
	for (int i = 0; i < count; i++) {
		if (tiles[i].m_x == x && tiles[i].m_y == y) return count;
	}
	tiles[count].m_x = x;
	tiles[count].m_y = y;
	return count + 1;
}

/// <summary>Adds the rectangular area from (cx-rx, cy-ry) to (cx+rx, cy+ry).</summary>
static int add_area(spell_aoe_tile* tiles, int count, int maxCount,
	int cx, int cy, int rx, int ry)
{
	for (int iy = cy - ry; iy <= cy + ry; iy++)
		for (int ix = cx - rx; ix <= cx + rx; ix++)
			count = add_unique(tiles, count, maxCount, ix, iy);
	return count;
}

/// <summary>Returns the direction 1-8 (compass) from (sX, sY) to (dX, dY), or 0 for the same position.</summary>
/// <remarks>Mirrors the server's get_next_move_dir.</remarks>
static int get_move_dir(int sX, int sY, int dX, int dY)
{
	int absX = sX - dX;
	int absY = sY - dY;
	int ret = 0;

	if (absX == 0 && absY == 0) return 0;
	if (absX == 0) { return (absY > 0) ? 1 : 5; }
	if (absY == 0) { return (absX > 0) ? 7 : 3; }
	if (absX > 0 && absY > 0) return 8;
	if (absX < 0 && absY > 0) return 2;
	if (absX > 0 && absY < 0) return 6;
	if (absX < 0 && absY < 0) return 4;
	return ret;
}

/// <summary>Returns the perpendicular wall offset for a direction.</summary>
/// <remarks>Same as the server's switch.</remarks>
static void get_wall_offset(int dir, int& rx, int& ry)
{
	switch (dir) {
	case 1:  rx = 1;  ry = 0;  break;
	case 2:  rx = 1;  ry = 1;  break;
	case 3:  rx = 0;  ry = 1;  break;
	case 4:  rx = -1; ry = 1;  break;
	case 5:  rx = 1;  ry = 0;  break;
	case 6:  rx = -1; ry = -1; break;
	case 7:  rx = 0;  ry = -1; break;
	case 8:  rx = 1;  ry = -1; break;
	default: rx = 0;  ry = 0;  break;
	}
}

/// <summary>One spell cast and the list its tiles go to.</summary>
/// <tags>spell area, targeting overlay</tags>
struct spell_cast
{
	const spell_aoe_params& params;
	int casterX, casterY;
	int targetX, targetY;
	int radiusX, radiusY;
	spell_aoe_tile* outTiles;
	int outMax;
};

/// <summary>Linear spells: Bresenham line (steps 2-9) with cross pattern, plus a rectangular area at the destination point.</summary>
static int linear_tiles(const spell_cast& cast)
{
	int count = 0;
	for (int i = 2; i < 10; i++) {
		int err = 0;
		int tX, tY;
		hb::shared::geometry::GetPoint2(cast.casterX, cast.casterY, cast.targetX, cast.targetY, &tX, &tY, &err, i);

		count = add_unique(cast.outTiles, count, cast.outMax, tX, tY);
		count = add_unique(cast.outTiles, count, cast.outMax, tX - 1, tY);
		count = add_unique(cast.outTiles, count, cast.outMax, tX + 1, tY);
		count = add_unique(cast.outTiles, count, cast.outMax, tX, tY - 1);
		count = add_unique(cast.outTiles, count, cast.outMax, tX, tY + 1);

		if ((std::abs(tX - cast.targetX) <= 1) && (std::abs(tY - cast.targetY) <= 1)) break;
	}

	// Area at destination (server uses m_value_2 for X, m_value_3 for Y)
	if (cast.radiusX > 0 || cast.radiusY > 0) {
		count = add_area(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY, cast.radiusX, cast.radiusY);
	}

	count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY);
	return count;
}

/// <summary>Area spells with center damage: rectangular AoE + center hit.</summary>
/// <remarks>Server: center tile gets m_value_4/5/6, area gets m_sValue7/8/9.</remarks>
static int centered_area_tiles(const spell_cast& cast)
{
	int count = 0;
	count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY);
	if (cast.radiusX > 0 || cast.radiusY > 0) {
		count = add_area(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY, cast.radiusX, cast.radiusY);
	}
	return count;
}

/// <summary>Area spells without center damage (no-spot) and area confusion: the area, or the target tile when it has none.</summary>
static int area_tiles(const spell_cast& cast)
{
	int count = 0;
	if (cast.radiusX > 0 || cast.radiusY > 0) {
		count = add_area(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY, cast.radiusX, cast.radiusY);
	} else {
		// Fallback: at least show the target tile
		count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY);
	}
	return count;
}

/// <summary>The target tile alone.</summary>
static int target_tile(const spell_cast& cast)
{
	return add_unique(cast.outTiles, 0, cast.outMax, cast.targetX, cast.targetY);
}

/// <summary>Wall type: perpendicular to the caster to target direction.</summary>
static int wall_tiles(const spell_cast& cast, int dynRadius)
{
	int count = 0;
	int dir = get_move_dir(cast.casterX, cast.casterY, cast.targetX, cast.targetY);
	int rx, ry;
	get_wall_offset(dir, rx, ry);

	count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY);

	for (int i = 1; i <= dynRadius; i++) {
		count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX + i * rx, cast.targetY + i * ry);
		count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX - i * rx, cast.targetY - i * ry);
	}
	return count;
}

/// <summary>CREATE_DYNAMIC (Firewall, Firefield, Spikefield, Poison Cloud): the pattern depends on m_sValue11, 1=wall, 2=field.</summary>
static int dynamic_tiles(const spell_cast& cast)
{
	int dynRadius = cast.params.m_dynamic_radius;
	if (dynRadius <= 0) dynRadius = 1;

	switch (cast.params.m_dynamic_pattern)
	{
	case 1: return wall_tiles(cast, dynRadius);
	case 2: return add_area(cast.outTiles, 0, cast.outMax, cast.targetX, cast.targetY, dynRadius, dynRadius);
	default: return target_tile(cast); // Single tile (e.g., Ice Storm)
	}
}

int SpellAoE::calculate_tiles(const spell_aoe_params& params,
	int casterX, int casterY,
	int targetX, int targetY,
	spell_aoe_tile* outTiles, int outMax)
{
	const spell_cast cast{ params, casterX, casterY, targetX, targetY, params.m_aoe_radius_x, params.m_aoe_radius_y, outTiles, outMax };

	switch (params.m_magic_type)
	{
	case hb::shared::magic::DamageLinear:
	case hb::shared::magic::IceLinear:
	case hb::shared::magic::DamageLinearSpDown:
		return linear_tiles(cast);

	case hb::shared::magic::DamageArea:
	case hb::shared::magic::SpDownArea:
	case hb::shared::magic::SpUpArea:
	case hb::shared::magic::Tremor:
	case hb::shared::magic::Ice:
		return centered_area_tiles(cast);

	case hb::shared::magic::DamageAreaNoSpot:
	case hb::shared::magic::DamageAreaNoSpotSpDown:
	case hb::shared::magic::DamageAreaArmorBreak:
	case hb::shared::magic::Confuse: // Mass Illusion etc.: uses AoE radius, affects area
		return area_tiles(cast);

	case hb::shared::magic::CreateDynamic:
		return dynamic_tiles(cast);

	// Single target spells, and self/utility spells with the target tile as a simple indicator
	case hb::shared::magic::DamageSpot:
	case hb::shared::magic::HpUpSpot:
	case hb::shared::magic::SpDownSpot:
	case hb::shared::magic::SpUpSpot:
	case hb::shared::magic::HoldObject:
	case hb::shared::magic::Possession:
	case hb::shared::magic::Poison:
	case hb::shared::magic::Inhibition:
	case hb::shared::magic::Cancellation:
	case hb::shared::magic::Berserk:
	case hb::shared::magic::Protect:
	case hb::shared::magic::Polymorph:
	case hb::shared::magic::Resurrection:
	case hb::shared::magic::Scan:
	case hb::shared::magic::Invisibility:
	case hb::shared::magic::Teleport:
	case hb::shared::magic::Summon:
	case hb::shared::magic::Create:
		return target_tile(cast);

	default:
		return 0;
	}
}
