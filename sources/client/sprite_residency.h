// sprite_residency.h: Which sprites stay loaded, which are released, and the holiday tile swap

#pragma once

#include <cstdint>

class CGame;

namespace hb::client
{
	/// <summary>Swaps the holiday tile variants in or out when the Christmas state changes.</summary>
	/// <tags>holiday, christmas, tiles</tags>
	void update_holiday_tiles(CGame* game);

	/// <summary>Unloads sprites idle for five minutes and, past a 512 MB texture budget, the least recently drawn idle ones too; also updates audio.</summary>
	/// <tags>sprites, memory, texture budget, idle release</tags>
	/// <remarks>A released sprite reloads on its next draw: a decode on the game thread, a visible hitch when a monster or spell comes back into view (HH-0141). Only sprites idle for the full period go, so a revisited area or a monster that walked off screen a few minutes ago draws without one. The budget is a soft cap on video memory (textures only; the collision copies are system memory): past it, idle sprites go least recently drawn first, down to the budget, though never one drawn in the last few seconds.</remarks>
	void release_unused_sprites(CGame* game);

	/// <summary>Marks the tile sprites the loaded map draws so release_unused_sprites never unloads them, and preloads the ones around the start position.</summary>
	/// <tags>sprites, tiles, preload, memory, map entry</tags>
	/// <remarks>The map-data window around the start is drawn in the first frames anyway, so it loads now, behind the map-entry fade, instead of on those frames. The rest loads on first sight and then stays. HH-0141. Call after the map file and pivot are set.</remarks>
	void pin_map_tile_sprites(CGame* game);

	/// <summary>Runs release_unused_sprites every 30 seconds.</summary>
	/// <tags>sprites, memory, timer</tags>
	void release_unused_sprites_when_due(CGame* game, uint32_t time);
}
