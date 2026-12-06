// bot_world_view.h: what one bot knows of the moving parts of its map: players, NPCs, blocking dynamic objects and tiles the server
// refused.

#pragma once

#include "bot_clock.h"
#include "bot_map.h"
#include "packet/packet_entity.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace hb::bot_host
{

/// <summary>The tiles a bot must not plan through beyond the terrain, as learnt from the server's map data and entity updates.</summary>
/// <tags>world view, entities, blockers</tags>
/// <remarks>What blocks a step on the server (map.cpp get_moveable): a tile owner (any living player or NPC), and a temporary
/// move block, which only the dynamic objects Mineral1, Mineral2, AresdenFlag1 and ElvineFlag1 set (dynamic_object_manager.cpp).
/// Corpses, items and other dynamic objects do not. Invisible players are not seen, so a blocked_entity refusal adds a short-lived
/// block on its tile instead.</remarks>
class world_view
{
public:
	/// <summary>Forgets everything: a new map (init data). own_id is the bot's own object id, never a blocker.</summary>
	void reset(std::uint16_t own_id);

	/// <summary>Applies a map-data block (init data or a MoveConfirm's new edge); entries are relative to origin. False when it does not parse whole.</summary>
	bool apply_map_block(tile_pos origin, const char* data, std::size_t size);

	/// <summary>Applies an EntityUpdates message (header included); a frame that does not decode is ignored whole.</summary>
	void apply_entity_updates(const char* data, std::size_t size);

	/// <summary>Applies a DynamicObject event: Confirm adds, Reject removes.</summary>
	void apply_dynamic_object(const char* data, std::size_t size);

	/// <summary>Treats a tile as blocked until until_ms (a blocked_entity refusal on an unseen owner).</summary>
	void block_until(tile_pos tile, bot_time until_ms);

	/// <summary>Treats a tile as blocked while the bot stays on this map (a blocked_terrain refusal the .amd did not predict).</summary>
	void block_for_map(tile_pos tile);

	/// <summary>Drops entities farther from the bot than the server's view radius (its leave may have been missed) and expired blocks.</summary>
	void prune(tile_pos self, bot_time now);

	/// <summary>Whether a living player or NPC is known to stand on the tile.</summary>
	bool occupied(int x, int y) const { return m_occupied.contains(key(x, y)); }

	/// <summary>Whether the tile is blocked by an entity, a blocking dynamic object or a refusal block still in force.</summary>
	bool blocked(int x, int y, bot_time now) const;

	std::size_t entity_count() const { return m_entities.size(); }

	/// <summary>The tiles of the other players in view (object ids below the NPC range; the bot itself is never listed).</summary>
	std::vector<tile_pos> player_tiles() const;

private:
	static std::uint32_t key(int x, int y) { return (static_cast<std::uint32_t>(x) << 16) | (static_cast<std::uint32_t>(y) & 0xFFFF); }

	void place(std::uint16_t id, tile_pos tile);
	void remove(std::uint16_t id);

	std::uint16_t m_own_id = 0;
	std::unordered_map<std::uint16_t, tile_pos> m_entities;      // living players and NPCs by object id
	std::unordered_map<std::uint32_t, int> m_occupied;           // tile key -> living entities on it
	std::unordered_map<std::uint32_t, std::uint16_t> m_dynamic;  // tile key -> blocking dynamic object id
	std::unordered_map<std::uint32_t, std::optional<bot_time>> m_blocked_until;   // tile key -> expiry (nullopt: for the map visit)
	std::vector<hb::net::entity_entry> m_entries;   // decode buffer, reused for every EntityUpdates
};

} // namespace hb::bot_host
