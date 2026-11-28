// map_data.h: interface for the CMapData class.
//
//////////////////////////////////////////////////////////////////////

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
	bool open_map_data_file(char * fn);  // false when the file cannot be opened (the map is left as it was)
	void get_owner_status_by_object_id(uint16_t object_id, char * owner_type, direction * dir, hb::shared::entity::PlayerAppearance * appearance, hb::shared::entity::PlayerStatus * status, std::string& name);
	void clear_dead_chat_msg(short sX, short sY);
	void clear_chat_msg(short sX, short sY);
	void shift_map_data(direction dir);
	void decode_map_info(char * header);
	bool set_chat_msg_owner(uint16_t object_id, short sX, short sY, int index);
	bool set_dead_owner(uint16_t object_id, short sX, short sY, short type, direction dir, const hb::shared::entity::PlayerAppearance& appearance, const hb::shared::entity::PlayerStatus& status, std::string& name, short npcConfigId = -1);
	bool set_owner(uint16_t object_id, int sX, int sY, int type, direction dir, const hb::shared::entity::PlayerAppearance& appearance, const hb::shared::entity::PlayerStatus& status, std::string& name, short action, short v1, short v2, short v3, int pre_loc = 0, int frame = 0, short npcConfigId = -1);
	bool get_owner(short sX, short sY, std::string& name, short * owner_type, hb::shared::entity::PlayerStatus * owner_status, uint16_t * object_id, short* npc_config_id = nullptr);
	bool set_dynamic_object(short sX, short sY, uint16_t id, short type, bool is_event);
	bool is_teleport_loc(short sX, short sY);
	bool get_is_locatable(short sX, short sY);
	bool set_item(short sX, short sY, short item_id, const hb::shared::item::item_instance_data& data, bool drop_effect = true);
	bool holds_owner(uint16_t object_id) const; // a live or dead body of the id is on a tile
	int  object_frame_counter(const std::string& player_name, short view_point_x, short view_point_y);

private:
	// An entity the client had to take off, or keep off, the map while the server holds it as known (HH-0252): evicted
	// by another owner, or refused because the local player holds its tile. set_owner places it again at its next
	// update that names a tile, by an update that names none once its stored tile is free (HH-0255), or when the
	// local player leaves that tile; a leave or a new map discards it. Debug journals owner_pending,
	// owner_pending_placed and owner_pending_cleared.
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
	void hold_pending(uint16_t object_id, pending_owner owner, const char* why);
	void drop_pending(uint16_t object_id, const char* why);
	// True when map tile (x, y) is in the window and holds no live owner
	bool tile_is_free(int x, int y) const;
	// Places each pending entity whose stored tile is free, through set_owner (HH-0255); runs after the local
	// player's own placement, which is how it leaves a tile
	void place_pending_on_free_tiles();
	std::unordered_map<uint16_t, pending_owner> m_pending_owners;

	// Clears the live owner on map cell (x, y) and its id's cache, so object_id, which the server put there, can take
	// the cell (HH-0248); the occupant is held pending. Two live owners never share a tile; Debug journals
	// owner_evicted.
	void evict_owner(int x, int y, uint16_t object_id);
	// The frame events of the tile's clip on the frames its last update crossed (HH-0140).
	void fire_frame_events(int dX, int dY, int dist, long pan);
	// One frame event of the tile (dX, dY); it reads its own frame, not the frame the update landed on.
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
};
