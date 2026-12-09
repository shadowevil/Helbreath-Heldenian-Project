#include "common_types.h"
#include "map.h"
#include "string_compat.h"
#include "game.h"
#include <cstdlib>
#include <cstring>
#include "log.h"
#include "wire_text.h"
#include "db/text_copy.h"
#include "random_util.h"
#include "entity_stream.h"
#include "server_config.h"
using namespace hb::server::map;
using namespace hb::server::config;
using namespace hb::shared::direction;
namespace smap = hb::server::map;


CMap::CMap(class CGame* game)
	: m_is_snow_enabled(false)
{
	for(int i = 0; i < MaxTeleportLoc; i++)
		m_teleport_loc[i] = 0;

	for(int i = 0; i < MaxWaypointCfg; i++) {
		m_waypoint_list[i].x = -1;
		m_waypoint_list[i].y = -1;
	}

	for(int i = 0; i < MaxMgar; i++) {
		m_mob_generator_avoid_rect[i].y = -1;
		m_mob_generator_avoid_rect[i].x = -1;
	}

	for(int i = 0; i < MaxNmr; i++) {
		m_no_attack_rect[i].y = -1;
		m_no_attack_rect[i].x = -1;
	}

	for(int i = 0; i < MaxSpotMobGenerator; i++) {
		m_spot_mob_generator[i].is_defined = false;
		m_spot_mob_generator[i].total_active_mob = 0;
	}

	for(int i = 0; i < MaxFishPoint; i++) {
		m_fish_point_list[i].x = -1;
		m_fish_point_list[i].y = -1;
	}

	for(int i = 0; i < MaxMineralPoint; i++) {
		m_mineral_point_list[i].x = -1;
		m_mineral_point_list[i].y = -1;
	}

	for(int i = 0; i < MaxInitialPoint; i++) {
		m_initial_point[i].x = -1;
		m_initial_point[i].y = -1;
	}

	for(int i = 0; i < 1000; i++)
		m_naming_value_using_status[i] = false;

	for(int i = 0; i < MaxOccupyFlag; i++)
		m_occupy_flag[i] = 0;

	for(int i = 0; i < MaxStrategicPoints; i++)
		m_strategic_point_list[i] = 0;

	for(int i = 0; i < MaxEnergySpheres; i++) {
		m_energy_sphere_creation_list[i].type = 0;
		m_energy_sphere_goal_list[i].result = 0;
	}

	m_is_heldenian_map = false;
	m_total_active_object = 0;
	m_total_alive_object = 0;
	m_maximum_object = 1000;  // Default max objects per map (can be overridden by config)
	m_total_item_events = 0;
	m_mob_event_amount = 15;

	m_is_fixed_day_mode = false;

	m_total_fish_point = 0;
	m_max_fish = 0;
	m_cur_fish = 0;

	m_total_mineral_point = 0;
	m_max_mineral = 0;
	m_cur_mineral = 0;

	m_tile = 0;

	m_weather_status = 0;
	m_type = MapType::Normal;

	m_game = game;

	m_level_requirement = 0;
	m_upper_level_limit = 0; // v1.4
	m_mineral_generator = false;

	m_total_occupy_flags = 0;

	m_is_attack_enabled = true;
	m_random_mob_generator_level = 0;

	m_is_fight_zone = false;

	m_total_energy_sphere_creation_point = 0;
	m_total_energy_sphere_goal_point = 0;

	m_is_energy_sphere_goal_enabled = false;
	m_cur_energy_sphere_goal_point_index = -1;

	for(int ix = 0; ix < MaxSectors; ix++)
		for(int iy = 0; iy < MaxSectors; iy++) {
			m_sector_info[ix][iy].neutral_activity = 0;
			m_sector_info[ix][iy].aresden_activity = 0;
			m_sector_info[ix][iy].elvine_activity = 0;
			m_sector_info[ix][iy].monster_activity = 0;
			m_sector_info[ix][iy].player_activity = 0;

			m_temp_sector_info[ix][iy].neutral_activity = 0;
			m_temp_sector_info[ix][iy].aresden_activity = 0;
			m_temp_sector_info[ix][iy].elvine_activity = 0;
			m_temp_sector_info[ix][iy].monster_activity = 0;
			m_temp_sector_info[ix][iy].player_activity = 0;
		}

	m_top_neutral_sector_x = m_top_neutral_sector_y = m_top_aresden_sector_x = m_top_aresden_sector_y = m_top_elvine_sector_x = m_top_elvine_sector_y = m_top_monster_sector_x = m_top_monster_sector_y = m_top_player_sector_x = m_top_player_sector_y = 0;

	for(int i = 0; i < MaxHeldenianDoor; i++) {
		m_heldenian_gate_door[i].dir = direction{};
		m_heldenian_gate_door[i].x = 0;
		m_heldenian_gate_door[i].y = 0;
	}

	for(int i = 0; i < MaxHeldenianTower; i++) {
		m_heldenian_tower[i].type_id = 0;
		m_heldenian_tower[i].x = 0;
		m_heldenian_tower[i].y = 0;
		m_heldenian_tower[i].side = 0;
	}

	for(int i = 0; i < MaxStrikePoints; i++) {
		m_strike_point[i].x = 0;
		m_strike_point[i].y = 0;
		m_strike_point[i].hp = 0;
		m_strike_point[i].init_hp = 0;
		m_strike_point[i].map_index = -1;
		std::memset(m_strike_point[i].related_map_name, 0, sizeof(m_strike_point[i].related_map_name));
	}
	m_total_strike_points = 0;
	m_is_disabled = false;

	for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++) {
		m_crusade_structure_info[i].type = 0;
		m_crusade_structure_info[i].side = 0;
		m_crusade_structure_info[i].x = 0;
		m_crusade_structure_info[i].y = 0;
	}
	m_total_crusade_structures = 0;
	m_total_agriculture = 0;

	// initialize boolean members that may not be set in map config files
	m_random_mob_generator = false;
	m_is_citizen_limit = false;
	m_is_energy_sphere_auto_creation = false;
	m_is_recall_impossible = false;
	m_is_apocalypse_map = false;

	for(int i = 0; i < MaxDynamicGates; i++) {
		m_dynamic_gate_coords[i].is_gate_map = false;
		m_dynamic_gate_coords[i].dynamic_gate_x = 0;
		m_dynamic_gate_coords[i].dynamic_gate_y = 0;
		std::memset(m_dynamic_gate_coords[i].dynamic_gate_map, 0, sizeof(m_dynamic_gate_coords[i].dynamic_gate_map));
	}
}

CMap::~CMap()
{

	

	if (m_tile != 0)
		delete[]m_tile;

	for(int i = 0; i < MaxTeleportLoc; i++)
		if (m_teleport_loc[i] != 0) delete m_teleport_loc[i];

	for(int i = 0; i < MaxOccupyFlag; i++)
		if (m_occupy_flag[i] != 0) delete m_occupy_flag[i];

	for(int i = 0; i < MaxStrategicPoints; i++)
		if (m_strategic_point_list[i] != 0) delete m_strategic_point_list[i];
}

void CMap::set_owner(short owner, char owner_class, short sX, short sY)
{
	class CTile* tile;

	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return;

	tile = (class CTile*)(m_tile + sX + sY * m_size_x);
	tile->m_owner = owner;
	tile->m_owner_class = owner_class;
}

void CMap::set_dead_owner(short owner, char owner_class, short sX, short sY)
{
	class CTile* tile;

	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return;

	tile = (class CTile*)(m_tile + sX + sY * m_size_x);
	tile->m_dead_owner = owner;
	tile->m_dead_owner_class = owner_class;
}

void CMap::get_owner(short* owner, char* owner_class, short sX, short sY)
{
	class CTile* tile;

	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) {
		*owner = 0;
		*owner_class = 0;
		return;
	}

	tile = (class CTile*)(m_tile + sX + sY * m_size_x);
	*owner = tile->m_owner;
	*owner_class = tile->m_owner_class;

	if ((*owner_class == 1) && (*owner >= MaxClients)) {
		*owner = 0;
		*owner_class = 0;
		return;
	}

	if (tile->m_owner == 0) *owner_class = 0;
}

void CMap::get_dead_owner(short* owner, char* owner_class, short sX, short sY)
{
	class CTile* tile;

	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) {
		*owner = 0;
		*owner_class = 0;
		return;
	}

	tile = (class CTile*)(m_tile + sX + sY * m_size_x);
	*owner = tile->m_dead_owner;
	*owner_class = tile->m_dead_owner_class;
}

bool CMap::get_moveable(short dX, short dY, short* d_otype, short* top_item)
{
	class CTile* tile;

	if ((dX < 20) || (dX >= m_size_x - 20) || (dY < 20) || (dY >= m_size_y - 20)) return false;
	tile = (class CTile*)(m_tile + dX + dY * m_size_x);

	if (d_otype != 0) *d_otype = tile->m_dynamic_object_type;
	if (top_item != 0) *top_item = tile->m_total_item;

	if (tile->m_owner != 0) return false;
	if (tile->m_is_move_allowed == false) return false;
	if (tile->m_is_temp_move_allowed == false) return false;

	return true;
}

bool CMap::get_is_move_allowed_tile(short dX, short dY)
{
	class CTile* tile;

	if ((dX < 20) || (dX >= m_size_x - 20) || (dY < 20) || (dY >= m_size_y - 20)) return false;

	tile = (class CTile*)(m_tile + dX + dY * m_size_x);

	if (tile->m_is_move_allowed == false) return false;
	if (tile->m_is_temp_move_allowed == false) return false;

	return true;
}

bool CMap::get_is_teleport(short dX, short dY)
{
	class CTile* tile;

	if ((dX < 14) || (dX >= m_size_x - 16) || (dY < 12) || (dY >= m_size_y - 14)) return false;

	tile = (class CTile*)(m_tile + dX + dY * m_size_x);

	if (tile->m_is_teleport == false) return false;

	return true;
}

void CMap::clear_owner(int debug_code, short owner_h, char owner_type, short sX, short sY)
{
	class CTile* tile;

	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return;

	tile = (class CTile*)(m_tile + sX + sY * m_size_x);

	if ((tile->m_owner == owner_h) && (tile->m_owner_class == owner_type)) {
		tile->m_owner = 0;
		tile->m_owner_class = 0;
	}

	if ((tile->m_dead_owner == owner_h) && (tile->m_dead_owner_class == owner_type)) {
		tile->m_dead_owner = 0;
		tile->m_dead_owner_class = 0;
	}
}

void CMap::clear_dead_owner(short sX, short sY)
{
	class CTile* tile;

	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return;

	tile = (class CTile*)(m_tile + sX + sY * m_size_x);
	tile->m_dead_owner = 0;
	tile->m_dead_owner_class = 0;
}

bool CMap::set_item(short sX, short sY, CItem* item, std::optional<uint32_t> landed_ms)
{
	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return false;

	const int tile_index = sX + sY * m_size_x;
	CTile* tile = m_tile + tile_index;
	auto& landed = m_item_landed[tile_index];

	if (tile->m_item[TilePerItems - 1] != nullptr)
		delete tile->m_item[TilePerItems - 1];
	else tile->m_total_item++;

	for (int i = TilePerItems - 2; i >= 0; i--)
	{
		tile->m_item[i + 1] = tile->m_item[i];
		landed[i + 1] = landed[i];
	}

	tile->m_item[0] = item;
	landed[0] = landed_ms.value_or(GameClock::GetTimeMS());
	return true;
}

CItem* CMap::get_item(short sX, short sY, CItem** remain, uint32_t* landed_ms)
{
	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return nullptr;

	const int tile_index = sX + sY * m_size_x;
	CTile* tile = m_tile + tile_index;
	if (tile->m_total_item == 0) return nullptr;

	CItem* item = tile->m_item[0];
	auto& landed = m_item_landed[tile_index];
	if (landed_ms)
		*landed_ms = landed[0];

	for (int i = 0; i <= TilePerItems - 2; i++)
	{
		tile->m_item[i] = tile->m_item[i + 1];
		landed[i] = landed[i + 1];
	}
	tile->m_total_item--;
	tile->m_item[tile->m_total_item] = nullptr;
	if (tile->m_total_item == 0)
		m_item_landed.erase(tile_index);

	if (remain)
		*remain = tile->m_item[0]; // next item on tile, or nullptr if empty

	return item;
}

void CMap::expire_items(uint32_t now, uint32_t lifetime_ms, std::vector<hb::shared::geometry::GamePoint>& top_changed)
{
	for (auto it = m_item_landed.begin(); it != m_item_landed.end(); )
	{
		CTile* tile = m_tile + it->first;
		auto& landed = it->second;

		// The whole pile is scanned: an item put back keeps its old landing time on top, so the pile is not strictly
		// newest first. The difference is signed so an item stamped after now (later in the same tick) is not yet due.
		bool top_removed = false;
		int kept = 0;
		for (int i = 0; i < tile->m_total_item; i++)
		{
			if (static_cast<int32_t>(now - landed[i]) >= static_cast<int32_t>(lifetime_ms))
			{
				delete tile->m_item[i];
				top_removed = top_removed || (i == 0);
				continue;
			}
			tile->m_item[kept] = tile->m_item[i];
			landed[kept] = landed[i];
			kept++;
		}
		for (int i = kept; i < tile->m_total_item; i++)
			tile->m_item[i] = nullptr;
		tile->m_total_item = static_cast<char>(kept);

		if (top_removed)
			top_changed.emplace_back(it->first % m_size_x, it->first / m_size_x);

		if (kept == 0) it = m_item_landed.erase(it);
		else ++it;
	}
}

int CMap::check_item(short sX, short sY)
{
	class CTile* tile;
	CItem* item;

	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return 0;

	tile = (class CTile*)(m_tile + sX + sY * m_size_x);
	item = tile->m_item[0];
	if (tile->m_total_item == 0) return 0;

	return item->m_id_num;
}

bool CMap::is_valid_loc(short sX, short sY)
{
	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return false;
	return true;
}

bool CMap::init(std::string_view name)
{
	if (!hb::server::fits_field(name, sizeof(m_name)))
	{
		hb::logger::error("Map refused: the name '{}' is longer than {} bytes", name, sizeof(m_name) - 1);
		return false;
	}
	hb::server::db::copy_text(m_name, name);

	std::memset(m_location_name, 0, sizeof(m_location_name));

	if (decode_map_data_file_contents() == false)
		return false;

	for(int i = 0; i < MaxTeleportLoc; i++)
		m_teleport_loc[i] = 0;

	return true;
}

bool CMap::decode_map_data_file_contents()
{
	FILE* map_file;
	char  map_file_name[256], header[260], temp[100];
	size_t nRead;
	char* token, * context, read_mode;
	char seps[] = "= \t\r\n";
	class CTile* tile;

	std::memset(map_file_name, 0, sizeof(map_file_name));
	strcat(map_file_name, "mapdata/");
	strcat(map_file_name, m_name);
	strcat(map_file_name, ".amd");

	map_file = fopen(map_file_name, "rb");
	if (!map_file) return false;

	std::memset(header, 0, sizeof(header));
	nRead = fread(header, 1, 256, map_file);

	for(int i = 0; i < 256; i++)
		if (header[i] == 0) header[i] = ' ';

	read_mode = 0;

	token = strtok_s(header, seps, &context);
	while (token != 0) {

		if (read_mode != 0) {
			switch (read_mode) {
			case 1:
				m_size_x = atoi(token);
				read_mode = 0;
				break;
			case 2:
				m_size_y = atoi(token);
				read_mode = 0;
				break;
			case 3:
				m_tile_data_size = atoi(token);
				read_mode = 0;
				break;
			}
		}
		else {
			if (memcmp(token, "MAPSIZEX", 8) == 0) read_mode = 1;
			if (memcmp(token, "MAPSIZEY", 8) == 0) read_mode = 2;
			if (memcmp(token, "TILESIZE", 8) == 0) read_mode = 3;
		}

		token = strtok_s(NULL, seps, &context);
	}

	m_tile = (class CTile*)new class CTile[m_size_x * m_size_y];

	for(int iy = 0; iy < m_size_y; iy++)
		for(int ix = 0; ix < m_size_x; ix++) {
			nRead = fread(temp, 1, m_tile_data_size, map_file);
			tile = (class CTile*)(m_tile + ix + iy * m_size_x);
			if ((temp[8] & 0x80) != 0) {
				tile->m_is_move_allowed = false;
			}
			else tile->m_is_move_allowed = true;

			if ((temp[8] & 0x40) != 0) {
				tile->m_is_teleport = true;
			}
			else tile->m_is_teleport = false;

			if ((temp[8] & 0x20) != 0) {
				tile->m_is_farm = true;
			}
			else tile->m_is_farm = false;

			short tile_id;
			std::memcpy(&tile_id, &temp[0], sizeof(short));
			if (tile_id == 19) {
				tile->m_is_water = true;
			}
			else tile->m_is_water = false;

		}

	fclose(map_file);

	return true;
}

bool CMap::search_teleport_dest(int sX, int sY, char* map_name, int* dx, int* dy, direction* dir)
{
	int matches[MaxTeleportLoc];
	int matchCount = 0;

	for (int i = 0; i < MaxTeleportLoc; i++) {
		if ((m_teleport_loc[i] != 0) && (m_teleport_loc[i]->m_src_x == sX) && (m_teleport_loc[i]->m_src_y == sY)) {
			matches[matchCount++] = i;
		}
	}

	if (matchCount == 0) return false;

	int pick = matches[hb::server::random_util::below(matchCount)];
	memcpy(map_name, m_teleport_loc[pick]->m_dest_map_name, 10);
	*dx = m_teleport_loc[pick]->m_dest_x;
	*dy = m_teleport_loc[pick]->m_dest_y;
	*dir = m_teleport_loc[pick]->m_dir;
	return true;
}

void CMap::set_dynamic_object(uint16_t id, short type, short sX, short sY, uint32_t register_time)
{
	class CTile* tile;

	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return;

	tile = (class CTile*)(m_tile + sX + sY * m_size_x);

	tile->m_dynamic_object_id = id;
	tile->m_dynamic_object_type = type;
	tile->m_dynamic_object_register_time = register_time;
}

bool CMap::get_dynamic_object(short sX, short sY, short* type, uint32_t* register_time, int* index)
{
	class CTile* tile;

	*type = 0;
	*register_time = 0;
	if (index != 0) *index = 0;

	if ((sX < 0) || (sX >= m_size_x) || (sY < 0) || (sY >= m_size_y)) return false;

	tile = (class CTile*)(m_tile + sX + sY * m_size_x);

	*type = tile->m_dynamic_object_type;
	*register_time = tile->m_dynamic_object_register_time;
	if (index != 0) *index = tile->m_dynamic_object_id;

	return true;
}

int CMap::get_empty_naming_value()
{
	

	for(int i = 0; i < 1000; i++)
		if (m_naming_value_using_status[i] == false) {

			m_naming_value_using_status[i] = true;
			return i;
		}

	return -1;
}

void CMap::set_naming_value_empty(int value)
{
	m_naming_value_using_status[value] = false;
}

bool CMap::get_is_water(short dX, short dY)
{
	class CTile* tile;

	if ((dX < 14) || (dX >= m_size_x - 16) || (dY < 12) || (dY >= m_size_y - 14)) return false;

	tile = (class CTile*)(m_tile + dX + dY * m_size_x);

	if (tile->m_is_water == false) return false;

	return true;
}

bool CMap::remove_crops_total_sum()
{
	if (m_total_agriculture > 0)
	{
		m_total_agriculture--;
		return true;
	}
	return false;
}

bool CMap::add_crops_total_sum()
{
	if (m_total_agriculture < MaxAgriculture)
	{
		m_total_agriculture++;
		return true;
	}
	return false;
}

bool CMap::get_is_farm(short tX, short tY)
{
	class CTile* tile;

	if ((tX < 14) || (tX >= m_size_x - 16) || (tY < 12) || (tY >= m_size_y - 14)) return false;

	tile = (class CTile*)(m_tile + tX + tY * m_size_x);

	if (tile->m_is_farm == false) return false;

	return true;
}

int CMap::analyze(char type, int* pX, int* pY, int* v1, int* v2, int* v3)
{

	switch (type) {
	case 1:

		break;

	}

	return 0;
}

void CMap::set_temp_move_allowed_flag(int dX, int dY, bool flag)
{
	class CTile* tile;

	if ((dX < 20) || (dX >= m_size_x - 20) || (dY < 20) || (dY >= m_size_y - 20)) return;

	tile = (class CTile*)(m_tile + dX + dY * m_size_x);
	tile->m_is_temp_move_allowed = flag;
}

int CMap::register_occupy_flag(int dX, int dY, int side, int ek_num, int doi)
{
	

	if ((dX < 20) || (dX >= m_size_x - 20) || (dY < 20) || (dY >= m_size_y - 20)) return -1;

	for(int i = 1; i < MaxOccupyFlag; i++)
		if (m_occupy_flag[i] == 0) {
			m_occupy_flag[i] = new class COccupyFlag(dX, dY, side, ek_num, doi);
			if (m_occupy_flag == 0) return -1;
			else return i;
		}

	return -1;
}

void CMap::clear_sector_info()
{
	for(int ix = 0; ix < MaxSectors; ix++)
		for(int iy = 0; iy < MaxSectors; iy++) {
			m_sector_info[ix][iy].neutral_activity = 0;
			m_sector_info[ix][iy].aresden_activity = 0;
			m_sector_info[ix][iy].elvine_activity = 0;
			m_sector_info[ix][iy].monster_activity = 0;
			m_sector_info[ix][iy].player_activity = 0;
		}
}

void CMap::clear_temp_sector_info()
{
	for(int ix = 0; ix < MaxSectors; ix++)
		for(int iy = 0; iy < MaxSectors; iy++) {
			m_temp_sector_info[ix][iy].neutral_activity = 0;
			m_temp_sector_info[ix][iy].aresden_activity = 0;
			m_temp_sector_info[ix][iy].elvine_activity = 0;
			m_temp_sector_info[ix][iy].monster_activity = 0;
			m_temp_sector_info[ix][iy].player_activity = 0;
		}
}

void CMap::setup_no_attack_area()
{
	class CTile* tile;

	for(int i = 0; i < MaxNmr; i++) {
		if ((m_no_attack_rect[i].y > 0)) {
			for(int ix = m_no_attack_rect[i].Left(); ix <= m_no_attack_rect[i].Right(); ix++)
				for(int iy = m_no_attack_rect[i].Top(); iy <= m_no_attack_rect[i].Bottom(); iy++) {
					if ((ix < 0) || (ix >= m_size_x) || (iy < 0) || (iy >= m_size_y)) continue;
					tile = (class CTile*)(m_tile + ix + iy * m_size_x);
					tile->m_attribute = tile->m_attribute | 0x00000004;
				}
		}
		else if (m_no_attack_rect[i].y == -10) {
			for(int ix = 0; ix < m_size_x; ix++)
				for(int iy = 0; iy < m_size_y; iy++) {
					tile = (class CTile*)(m_tile + ix + iy * m_size_x);
					tile->m_attribute = tile->m_attribute | 0x00000004;
				}
		}
	}
}

int CMap::get_attribute(int dX, int dY, int bit_mask)
{
	class CTile* tile;

	if ((dX < 20) || (dX >= m_size_x - 20) || (dY < 20) || (dY >= m_size_y - 20)) return -1;

	tile = (class CTile*)(m_tile + dX + dY * m_size_x);
	return (tile->m_attribute & bit_mask);
}

bool CMap::add_crusade_structure_info(char type, short sX, short sY, char side)
{
	

	for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++)
		if (m_crusade_structure_info[i].type == 0) {
			m_crusade_structure_info[i].type = type;
			m_crusade_structure_info[i].side = side;
			m_crusade_structure_info[i].x = sX;
			m_crusade_structure_info[i].y = sY;

			m_total_crusade_structures++;
			return true;
		}

	return false;
}

bool CMap::remove_crusade_structure_info(short sX, short sY)
{
	

	bool found = false;
	for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++)
		if ((m_crusade_structure_info[i].x == sX) && (m_crusade_structure_info[i].y == sY)) {
			m_crusade_structure_info[i].type = 0;
			m_crusade_structure_info[i].side = 0;
			m_crusade_structure_info[i].x = 0;
			m_crusade_structure_info[i].y = 0;
			found = true;
			break;
		}

	if (!found) return false;

	for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures - 1; i++)
		if ((m_crusade_structure_info[i].type == 0) && (m_crusade_structure_info[i + 1].type != 0)) {
			m_crusade_structure_info[i].type = m_crusade_structure_info[i + 1].type;
			m_crusade_structure_info[i].side = m_crusade_structure_info[i + 1].side;
			m_crusade_structure_info[i].x = m_crusade_structure_info[i + 1].x;
			m_crusade_structure_info[i].y = m_crusade_structure_info[i + 1].y;

			m_crusade_structure_info[i + 1].type = 0;
			m_crusade_structure_info[i + 1].side = 0;
			m_crusade_structure_info[i + 1].x = 0;
			m_crusade_structure_info[i + 1].y = 0;
		}

	m_total_crusade_structures--;
	return true;
}

void CMap::restore_strike_points()
{
	

	for(int i = 0; i < MaxStrikePoints; i++) {
		m_strike_point[i].hp = m_strike_point[i].init_hp;
	}
}

namespace hb::server::map
{

static constexpr char _tmp_cEmptyPosX[] = { 0, 1, 1, 0, -1, -1, -1, 0 ,1, 2, 2, 2, 2, 1, 0, -1, -2, -2, -2, -2, -2, -1, 0, 1, 2 };
static constexpr char _tmp_cEmptyPosY[] = { 0, 0, 1, 1, 1, 0, -1, -1, -1, -1, 0, 1, 2, 2, 2, 2, 2, 1, 0, -1, -2, -2, -2, -2, -2 };

bool get_empty_position(CGame& game, short* pX, short* pY, char map_index)
{
	CMap& map = *game.m_map_list[map_index];
	const auto is_free = [&map](int x, int y)
	{
		return map.get_moveable(static_cast<short>(x), static_cast<short>(y)) && !map.get_is_teleport(static_cast<short>(x), static_cast<short>(y));
	};

	for(int i = 0; i < 25; i++)
		if (is_free(*pX + _tmp_cEmptyPosX[i], *pY + _tmp_cEmptyPosY[i])) {
			*pX = static_cast<short>(*pX + _tmp_cEmptyPosX[i]);
			*pY = static_cast<short>(*pY + _tmp_cEmptyPosY[i]);
			return true;
		}

	// No free tile near the target: fall back to the map's initial point, and search outward from it for a tile that is
	// free, so the player is not stacked on another one (HH-0290)
	short sX = *pX, sY = *pY;
	get_map_initial_point(game, map_index, &sX, &sY);
	constexpr int search_radius = 12;
	for (int radius = 0; radius <= search_radius; radius++)
		for (int dy = -radius; dy <= radius; dy++)
			for (int dx = -radius; dx <= radius; dx++)
			{
				if ((std::abs(dx) != radius) && (std::abs(dy) != radius)) continue; // the ring only; inner tiles were tried
				if (!is_free(sX + dx, sY + dy)) continue;
				*pX = static_cast<short>(sX + dx);
				*pY = static_cast<short>(sY + dy);
				return false; // still the fallback path: the NPC spawn reads false as abort (2.20); players ignore it
			}

	*pX = sX;
	*pY = sY;

	return false;
}

int get_player_number_on_spot(CGame& game, short dX, short dY, char map_index, char range)
{
	int sum = 0;
	short owner_h;
	char  owner_type;

	for(int ix = dX - range; ix <= dX + range; ix++)
		for(int iy = dY - range; iy <= dY + range; iy++) {
			game.m_map_list[map_index]->get_owner(&owner_h, &owner_type, ix, iy);
			if ((owner_h != 0) && (owner_type == hb::shared::owner_class::Player))
				sum++;
		}

	return sum;
}

int calc_player_num(CGame& game, char map_index, short dX, short dY, char radius)
{
	int ret;
	class CTile* tile;

	if ((map_index < 0) || (map_index >= MaxMaps)) return 0;
	if (game.m_map_list[map_index] == 0) return 0;

	ret = 0;
	for(int ix = dX - radius; ix <= dX + radius; ix++)
		for(int iy = dY - radius; iy <= dY + radius; iy++) {
			if ((ix < 0) || (ix >= game.m_map_list[map_index]->m_size_x) ||
				(iy < 0) || (iy >= game.m_map_list[map_index]->m_size_y)) {
			}
			else {
				tile = (class CTile*)(game.m_map_list[map_index]->m_tile + ix + iy * game.m_map_list[map_index]->m_size_x);
				if ((tile->m_owner != 0) && (tile->m_owner_class == hb::shared::owner_class::Player))
					ret++;
			}
		}

	return ret;
}

int get_map_index(CGame& game, std::string_view map_name)
{
	int map_index = -1;
	for(int i = 0; i < MaxMaps; i++)
		if (game.m_map_list[i] != 0) {
			if (hb::server::wire_text(game.m_map_list[i]->m_name) == map_name)
				map_index = i;
		}

	return map_index;
}

void get_map_initial_point(CGame& game, int map_index, short* pX, short* pY, char* player_location)
{
	int total_point = 0;

	hb::shared::geometry::GamePoint list[smap::MaxInitialPoint];

	if (game.m_map_list[map_index] == 0)
		return;
	for (int i = 0; i < smap::MaxInitialPoint; i++)
		if (game.m_map_list[map_index]->m_initial_point[i].x != -1) {
			list[total_point].x = game.m_map_list[map_index]->m_initial_point[i].x;
			list[total_point].y = game.m_map_list[map_index]->m_initial_point[i].y;
			total_point++;
		}
	if (total_point == 0) return;
	int index = 0;
	if ((player_location != 0) && (memcmp(player_location, "NONE", 4) != 0))
		index = hb::server::random_util::dice(1, total_point) - 1;

	*pX = static_cast<short>(list[index].x);
	*pY = static_cast<short>(list[index].y);
}

void update_map_sector_info(CGame& game)
{
	int max_neutral_activity, max_aresden_activity, max_elvine_activity, max_monster_activity, max_player_activity;

	for(int i = 0; i < MaxMaps; i++)
		if (game.m_map_list[i] != 0) {

			max_neutral_activity = max_aresden_activity = max_elvine_activity = max_monster_activity = max_player_activity = 0;
			game.m_map_list[i]->m_top_neutral_sector_x = game.m_map_list[i]->m_top_neutral_sector_y = game.m_map_list[i]->m_top_aresden_sector_x = game.m_map_list[i]->m_top_aresden_sector_y = 0;
			game.m_map_list[i]->m_top_elvine_sector_x = game.m_map_list[i]->m_top_elvine_sector_y = game.m_map_list[i]->m_top_monster_sector_x = game.m_map_list[i]->m_top_monster_sector_y = 0;
			game.m_map_list[i]->m_top_player_sector_x = game.m_map_list[i]->m_top_player_sector_y = 0;

			for(int ix = 0; ix < smap::MaxSectors; ix++)
				for(int iy = 0; iy < smap::MaxSectors; iy++) {
					if (game.m_map_list[i]->m_temp_sector_info[ix][iy].neutral_activity > max_neutral_activity) {
						max_neutral_activity = game.m_map_list[i]->m_temp_sector_info[ix][iy].neutral_activity;
						game.m_map_list[i]->m_top_neutral_sector_x = ix;
						game.m_map_list[i]->m_top_neutral_sector_y = iy;
					}

					if (game.m_map_list[i]->m_temp_sector_info[ix][iy].aresden_activity > max_aresden_activity) {
						max_aresden_activity = game.m_map_list[i]->m_temp_sector_info[ix][iy].aresden_activity;
						game.m_map_list[i]->m_top_aresden_sector_x = ix;
						game.m_map_list[i]->m_top_aresden_sector_y = iy;
					}

					if (game.m_map_list[i]->m_temp_sector_info[ix][iy].elvine_activity > max_elvine_activity) {
						max_elvine_activity = game.m_map_list[i]->m_temp_sector_info[ix][iy].elvine_activity;
						game.m_map_list[i]->m_top_elvine_sector_x = ix;
						game.m_map_list[i]->m_top_elvine_sector_y = iy;
					}

					if (game.m_map_list[i]->m_temp_sector_info[ix][iy].monster_activity > max_monster_activity) {
						max_monster_activity = game.m_map_list[i]->m_temp_sector_info[ix][iy].monster_activity;
						game.m_map_list[i]->m_top_monster_sector_x = ix;
						game.m_map_list[i]->m_top_monster_sector_y = iy;
					}

					if (game.m_map_list[i]->m_temp_sector_info[ix][iy].player_activity > max_player_activity) {
						max_player_activity = game.m_map_list[i]->m_temp_sector_info[ix][iy].player_activity;
						game.m_map_list[i]->m_top_player_sector_x = ix;
						game.m_map_list[i]->m_top_player_sector_y = iy;
					}
				}

			game.m_map_list[i]->clear_temp_sector_info();

			if (game.m_map_list[i]->m_top_neutral_sector_x > 0) game.m_map_list[i]->m_sector_info[game.m_map_list[i]->m_top_neutral_sector_x][game.m_map_list[i]->m_top_neutral_sector_y].neutral_activity++;
			if (game.m_map_list[i]->m_top_aresden_sector_x > 0) game.m_map_list[i]->m_sector_info[game.m_map_list[i]->m_top_aresden_sector_x][game.m_map_list[i]->m_top_aresden_sector_y].aresden_activity++;
			if (game.m_map_list[i]->m_top_elvine_sector_x > 0) game.m_map_list[i]->m_sector_info[game.m_map_list[i]->m_top_elvine_sector_x][game.m_map_list[i]->m_top_elvine_sector_y].elvine_activity++;
			if (game.m_map_list[i]->m_top_monster_sector_x > 0) game.m_map_list[i]->m_sector_info[game.m_map_list[i]->m_top_monster_sector_x][game.m_map_list[i]->m_top_monster_sector_y].monster_activity++;
			if (game.m_map_list[i]->m_top_player_sector_x > 0) game.m_map_list[i]->m_sector_info[game.m_map_list[i]->m_top_player_sector_x][game.m_map_list[i]->m_top_player_sector_y].player_activity++;
		}
}

void aging_map_sector_info(CGame& game)
{
	for(int i = 0; i < MaxMaps; i++)
		if (game.m_map_list[i] != 0) {
			for(int ix = 0; ix < smap::MaxSectors; ix++)
				for(int iy = 0; iy < smap::MaxSectors; iy++) {
					game.m_map_list[i]->m_sector_info[ix][iy].neutral_activity--;
					game.m_map_list[i]->m_sector_info[ix][iy].aresden_activity--;
					game.m_map_list[i]->m_sector_info[ix][iy].elvine_activity--;
					game.m_map_list[i]->m_sector_info[ix][iy].monster_activity--;
					game.m_map_list[i]->m_sector_info[ix][iy].player_activity--;

					if (game.m_map_list[i]->m_sector_info[ix][iy].neutral_activity < 0) game.m_map_list[i]->m_sector_info[ix][iy].neutral_activity = 0;
					if (game.m_map_list[i]->m_sector_info[ix][iy].aresden_activity < 0) game.m_map_list[i]->m_sector_info[ix][iy].aresden_activity = 0;
					if (game.m_map_list[i]->m_sector_info[ix][iy].elvine_activity < 0) game.m_map_list[i]->m_sector_info[ix][iy].elvine_activity = 0;
					if (game.m_map_list[i]->m_sector_info[ix][iy].monster_activity < 0) game.m_map_list[i]->m_sector_info[ix][iy].monster_activity = 0;
					if (game.m_map_list[i]->m_sector_info[ix][iy].player_activity < 0) game.m_map_list[i]->m_sector_info[ix][iy].player_activity = 0;
				}
		}
}

void expire_ground_items(CGame& game)
{
	// Read here, not at the top of the tick, so no drop made earlier in this tick carries a later stamp.
	const uint32_t now = GameClock::GetTimeMS();
	const auto lifetime_ms = static_cast<uint32_t>(game.m_loaded_server_config.values.timing.ground_item_lifetime_ms);
	std::vector<hb::shared::geometry::GamePoint> top_changed;

	for (int i = 0; i < MaxMaps; i++)
	{
		CMap* map = game.m_map_list[i];
		if (map == nullptr) continue;

		top_changed.clear();
		map->expire_items(now, lifetime_ms, top_changed);
		for (const auto& tile : top_changed)
		{
			// the new top item, or nullptr for an emptied tile, as a pick-up sends
			const CItem* top = map->m_tile[tile.x + tile.y * map->m_size_x].m_item[0];
			hb::server::entity_stream::send_ground_item_event(game, hb::shared::net::CommonEvent::SetItem, static_cast<char>(i),
				static_cast<short>(tile.x), static_cast<short>(tile.y), top);
		}
	}
}

int get_map_location_side(char* map_name)
{

	if (strcmp(map_name, "aresden") == 0) return 3;
	if (strcmp(map_name, "elvine") == 0) return 4;
	if (strcmp(map_name, "arebrk11") == 0) return 3;
	if (strcmp(map_name, "elvbrk11") == 0) return 4;

	if (strcmp(map_name, "cityhall_1") == 0) return 1;
	if (strcmp(map_name, "cityhall_2") == 0) return 2;
	if (strcmp(map_name, "cath_1") == 0) return 1;
	if (strcmp(map_name, "cath_2") == 0) return 2;
	if (strcmp(map_name, "gshop_1") == 0) return 1;
	if (strcmp(map_name, "gshop_2") == 0) return 2;
	if (strcmp(map_name, "bsmith_1") == 0) return 1;
	if (strcmp(map_name, "bsmith_2") == 0) return 2;
	if (strcmp(map_name, "wrhus_1") == 0) return 1;
	if (strcmp(map_name, "wrhus_2") == 0) return 2;
	if (strcmp(map_name, "gldhall_1") == 0) return 1;
	if (strcmp(map_name, "gldhall_2") == 0) return 2;
	if (strcmp(map_name, "wzdtwr_1") == 0) return 1;
	if (strcmp(map_name, "wzdtwr_2") == 0) return 2;
	if (strcmp(map_name, "arefarm") == 0) return 1;
	if (strcmp(map_name, "elvfarm") == 0) return 2;
	if (strcmp(map_name, "arewrhus") == 0) return 1;
	if (strcmp(map_name, "elvwrhus") == 0) return 2;
	if (strcmp(map_name, "cmdhall_1") == 0) return 1;
	if (strcmp(map_name, "Cmdhall_2") == 0) return 2;

	return 0;
}

bool is_enemy_zone(CGame& game, int i) {
	if (memcmp(game.m_client_list[i]->m_location, "elv", 3) == 0) {
		if ((strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "aresden") == 0) || (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "aresdend1") == 0) || (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "areuni") == 0) || (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "huntzone2") == 0) || (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "huntzone4") == 0)) {
			return true;
		}
	}
	else if (memcmp(game.m_client_list[i]->m_location, "are", 3) == 0) {
		if ((strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "elvine") == 0) || (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "elvined1") == 0) || (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "elvuni") == 0) || (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "huntzone1") == 0) || (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_location_name, "huntzone3") == 0)) {
			return true;
		}
	}
	return false;
}

} // namespace hb::server::map

namespace hb::server::map
{

bool register_map(CGame& game, std::string_view name)
{
	// Refused, never cut: a cut name could match another map. The caller stops the boot, as for any map that fails to load.
	if (name.find('\0') != std::string_view::npos)
	{
		hb::logger::error("Map refused: a map name of {} bytes has a NUL in it", name.size());
		return false;
	}
	if (!hb::server::fits_field(name, hb::shared::limits::MapNameLen))
	{
		hb::logger::error("Map refused: the name '{}' is longer than {} bytes", name, hb::shared::limits::MapNameLen - 1);
		return false;
	}
	for(int i = 0; i < MaxMaps; i++)
		if ((game.m_map_list[i] != 0) && (hb::server::wire_text(game.m_map_list[i]->m_name) == name)) {
			hb::logger::error("Map already installed: {}", name);
			return false;
		}

	for(int i = 0; i < MaxMaps; i++)
		if (game.m_map_list[i] == 0) {
			game.m_map_list[i] = new class CMap(&game);
			if (game.m_map_list[i]->init(name) == false) {
				hb::logger::error("Map data load failed: {}", name);
				delete game.m_map_list[i];
				game.m_map_list[i] = nullptr;
				return false;
			};

			if ((game.m_middleland_map_index == -1) && (name == "middleland"))
				game.m_middleland_map_index = i;

			if ((game.m_aresden_map_index == -1) && (name == "aresden"))
				game.m_aresden_map_index = i;

			if ((game.m_elvine_map_index == -1) && (name == "elvine"))
				game.m_elvine_map_index = i;

			if ((game.m_bt_field_map_index == -1) && (name == "btfield"))
				game.m_bt_field_map_index = i;

			if ((game.m_godh_map_index == -1) && (name == "godh"))
				game.m_godh_map_index = i;

			game.m_total_maps++;
			return true;
		}

	hb::logger::error("Map cannot be added (no space): {}", name);
	return false;
}

} // namespace hb::server::map
