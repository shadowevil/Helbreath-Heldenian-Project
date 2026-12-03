#pragma once

#include <cstdint>

/// <summary>One map cell as the map file gives it, its pictures already translated (world_art, HH-0609).</summary>
/// <remarks>A default cell is what the map file's pair (0, 0) translates to: ground tile 0, no object.</remarks>
class CTileSpr
{
public:
	/// <summary>The ground picture: an m_tile_spr slot (world_art::no_slot for none) and a frame of it.</summary>
	std::uint16_t m_ground_slot = 0;
	std::uint16_t m_ground_frame = 0;
	/// <summary>The object on the cell: a world_art object id, 0 for none.</summary>
	std::uint16_t m_object = 0;
	bool m_bIsMoveAllowed = true;
	bool m_bIsTeleport = false;
};
