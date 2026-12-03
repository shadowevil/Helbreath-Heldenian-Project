#pragma once

#include <cstdio>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include "common_types.h"
#include "tile.h"
#include "item/item_instance_data.h"
#include "action_id.h"
#include "game.h"
#include "tile_spr.h"
#include "action_id_client.h"
#include "object_id_range.h"
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

using hb::shared::direction::direction;

namespace hb::client::animation
{
struct frame_event;
}

namespace hb::client::config
{
constexpr int MapDataSizeX = 60;
constexpr int MapDataSizeY = 55;
} // namespace hb::client::config

class CMapData
{
public:
	CMapData(class CGame * game);
	virtual ~CMapData();
	void init();
	/// <summary>Forgets the map: init(), no tiles, size 0.</summary>
	/// <tags>map, session, logout, tiles</tags>
	void unload();
	/// <summary>Sets the map tile of window cell (0, 0), which ends the not-loaded state init() starts.</summary>
	/// <remarks>Any value is a real one, negative ones included: it is below 0 near a map's west and north edges.</remarks>
	/// <tags>map window, pivot, map edge, loaded</tags>
	void set_pivot(short x, short y);
	/// <summary>Reads a map data file. Returns false, leaving the map as it was, when the file cannot be opened, is shorter than its header's size needs, or names a size below 0 or past the tile array.</summary>
	bool open_map_data_file(const std::string& fn);
	void get_owner_status_by_object_id(uint16_t object_id, char * owner_type, direction * dir, hb::shared::entity::PlayerAppearance * appearance, hb::shared::entity::PlayerStatus * status, std::string& name);
	void clear_dead_chat_msg(short sX, short sY);
	void clear_chat_msg(short sX, short sY);
	/// <summary>Shifts the tile window one tile in dir, keeping the overlapping tiles, and moves the pivot. A dir outside 1..8 changes nothing.</summary>
	void shift_map_data(direction dir);
	/// <summary>Reads MAPSIZEX and MAPSIZEY from a map file's 256-byte header.</summary>
	void decode_map_info(char * header);
	/// <summary>Attaches a floating chat message index to the live or dead owner with object_id, searching near (sX, sY) first.</summary>
	bool set_chat_msg_owner(uint16_t object_id, short sX, short sY, int index);
	/// <summary>Places a corpse (dead owner) of the named entity on the tile, first clearing any older corpse of the same name.</summary>
	/// <returns>False when the object id is NpcMax or more (nothing changes), or when the tile is outside the map window (the named corpse is still cleared).</returns>
	/// <tags>corpse, dead owner, map tiles</tags>
	bool set_dead_owner(uint16_t object_id, short sX, short sY, short type, direction dir, const hb::shared::entity::PlayerAppearance& appearance, const hb::shared::entity::PlayerStatus& status, std::string& name, short npcConfigId = -1);
	/// <summary>Places or moves an entity (player, NPC or corpse) on the tile map from a server update, or removes it when it left the view.</summary>
	/// <remarks>Finds the entity's old tile through the object-id cache (then a local search), carries its chat,
	/// effect and slide state to the new tile and starts the clip and tile slide for the action. An entity the
	/// server names on a tile held by another live owner evicts that owner; one refused because the local player
	/// holds the tile is kept pending (HH-0252, HH-0255). pre_loc 1 places a corpse on the dead layer.
	/// Debug journals every dropped placement with a reason (HH-0247).</remarks>
	/// <returns>False when the entity was removed, dropped or held pending instead of placed.</returns>
	/// <tags>entity placement, tile map, owner, pending, eviction</tags>
	bool set_owner(uint16_t object_id, int sX, int sY, int type, direction dir, const hb::shared::entity::PlayerAppearance& appearance, const hb::shared::entity::PlayerStatus& status, std::string& name, short action, short v1, short v2, short v3, int pre_loc = 0, int frame = 0, short npcConfigId = -1);
	bool get_owner(short sX, short sY, std::string& name, short * owner_type, hb::shared::entity::PlayerStatus * owner_status, uint16_t * object_id, short* npc_config_id = nullptr);
	/// <summary>Sets the tile's dynamic object (fire, clouds, fish, flags) with a random start frame; type 0 removes it, with a smoke burst for fire or a cloud end.</summary>
	bool set_dynamic_object(short sX, short sY, uint16_t id, short type, bool is_event);
	bool is_teleport_loc(short sX, short sY);
	/// <summary>True when the map file forbids moving onto the tile, or the tile is outside the tile array.</summary>
	bool is_move_blocked(int x, int y) const;
	/// <summary>True when a unit can walk onto the tile: inside the window, not blocked, no live owner (a dying one is passable), no mineral, and no Wyvern, Fire Wyvern, Abaddon or Gate on or beside it.</summary>
	bool get_is_locatable(short sX, short sY);
	/// <summary>Stores a ground item on the tile and, when drop_effect is set and the item is not empty, plays the drop sound and footprint effects.</summary>
	bool set_item(short sX, short sY, short item_id, const hb::shared::item::item_instance_data& data, bool drop_effect = true);
	/// <summary>True when a live or dead body of the object id is on a tile.</summary>
	bool holds_owner(uint16_t object_id) const;
	/// <summary>Per-frame tile update: advances effect and dynamic-object frames, corpse fades and entity animations for the tiles near the view, firing their frame events.</summary>
	/// <remarks>Only about 35x30 of the 60x55 tiles are processed (the view plus a buffer for effects).
	/// Returns 1 when the named local player's frame changed, 2 when its clip finished, -1 when another tile
	/// changed (so the caller redraws), otherwise 0.</remarks>
	/// <tags>animation, frame events, corpse fade, dynamic objects</tags>
	int  object_frame_counter(const std::string& player_name, short view_point_x, short view_point_y);

private:
	/// <summary>An entity the client had to take off, or keep off, the map while the server still holds it as known.</summary>
	/// <remarks>It was evicted by another owner, or refused because the local player holds its tile (HH-0252).
	/// set_owner places it again at its next update that names a tile, by an update that names none once its
	/// stored tile is free (HH-0255), or when the local player leaves that tile; a leave or a new map discards it.
	/// Debug journals owner_pending, owner_pending_placed and owner_pending_cleared.</remarks>
	/// <tags>owner, pending, eviction, tile occupancy</tags>
	struct pending_owner
	{
		int x = 0; // the tile (map coordinates) the server named: the refused destination, or the evicted tile
		int y = 0;
		direction dir = {};
		short type = 0;
		short npc_config_id = -1;
		hb::shared::entity::PlayerAppearance appearance;
		hb::shared::entity::PlayerStatus status;
		std::string name;
		bool server_named = false; // the tile is one the server named (a refusal), not the client's stale view (an eviction)
	};
	static constexpr std::size_t pending_owner_capacity = 64;
	void hold_pending(uint16_t object_id, pending_owner owner, std::string_view why);
	void drop_pending(uint16_t object_id, std::string_view why);
	/// <summary>True when map tile (x, y) is in the window and holds no live owner.</summary>
	bool tile_is_free(int x, int y) const;
	/// <summary>Places each pending entity whose stored tile is free, through set_owner (HH-0255).</summary>
	/// <remarks>Runs after the local player's own placement, which is how the player leaves a tile.</remarks>
	void place_pending_on_free_tiles();
	std::unordered_map<uint16_t, pending_owner> m_pending_owners;

	/// <summary>Clears the live owner on map cell (x, y) and its id's cache so object_id, which the server put there, can take the cell; the occupant is held pending.</summary>
	/// <remarks>Two live owners never share a tile (HH-0248). Debug journals owner_evicted.</remarks>
	void evict_owner(int x, int y, uint16_t object_id);
	/// <summary>Fires the frame events of the tile's clip on the frames its last update crossed (HH-0140).</summary>
	void fire_frame_events(int dX, int dY, int dist, long pan);
	/// <summary>Fires one frame event of the tile (dX, dY); it reads its own frame, not the frame the update landed on.</summary>
	/// <remarks>Each kind is the body of one of the old per-frame switches of object_frame_counter; a body that read the current frame reads the event's frame.</remarks>
	/// <tags>animation, frame events, sound, effects</tags>
	void fire_frame_event(int dX, int dY, const hb::client::animation::frame_event& event, int dist, long pan);

public:
	class CTile m_data[hb::client::config::MapDataSizeX][hb::client::config::MapDataSizeY];
	class CTile m_tmp_data[hb::client::config::MapDataSizeX][hb::client::config::MapDataSizeY];
	class CTileSpr m_tile[752][752];
	class CGame * m_game;

	uint32_t m_frame_time;
	uint32_t m_dynamic_object_frame_time;
	uint32_t m_frame_check_time;
	int m_object_id_cache_loc_x[hb::shared::object_id::NpcMax];
	int m_object_id_cache_loc_y[hb::shared::object_id::NpcMax];
	uint32_t m_frame_adjust_time;
	short m_map_size_x, m_map_size_y;
	short m_rect_x, m_rect_y;
	short m_pivot_x, m_pivot_y;

private:
	bool m_loaded = false; // set_pivot has been called since init(); set_owner places nothing before that
};
