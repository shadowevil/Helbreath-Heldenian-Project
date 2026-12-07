// bot_world_db.h: the world content the bots navigate by, read once from the server's world.db (read-only).

#pragma once

#include "bot_map.h"
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct sqlite3;

namespace hb::bot_host
{

/// <summary>One map_teleport_locations row: stepping on src and asking for a teleport leads to dest_map.</summary>
/// <tags>teleport, door, world.db</tags>
/// <remarks>dest (-1,-1) means the destination map's initial point (server teleport_handler.cpp resolve_destination); the arrival
/// tile is always taken from ResponseInitData, never from here.</remarks>
struct teleport_row
{
	tile_pos src;
	std::string dest_map;
	tile_pos dest;
};

/// <summary>A map_no_attack_areas rectangle (HH-0672): no melee from or onto a tile inside it, no spell onto one (combat_manager.cpp);
/// y == -10 covers the whole map (map.cpp).</summary>
/// <tags>maps, world.db, pvp, safe zone</tags>
struct no_attack_area
{
	int x = 0;
	int y = 0;
	int width = 0;
	int height = 0;
};

/// <summary>The maps row fields a bot cares about.</summary>
/// <tags>maps, world.db, level limit</tags>
struct map_info
{
	std::string location;    // aresden, elvine or default
	int level_limit = 0;     // minimum level to enter, 0 none
	int upper_level_limit = 0;   // maximum level to enter, 0 none
	bool random_mobs = false;    // random_mob_generator_enabled: monsters spawn here
	int random_level = 0;        // random_mob_generator_level: which mix the random generator draws (entity_manager.cpp)
	bool recall_impossible = false;
	bool active = false;         // an active_maps row with active set: the server loads it
	int maximum_object = 0;      // the map's object limit: its random generator keeps maximum_object - 30 alive (entity_manager.cpp)
	// PvP (HH-0672, combat_manager.cpp): no attack at all with attack_enabled off; a fight zone or a map of type 1 (NoPenaltyNoReward,
	// map.h) costs a death nothing and makes a kill no crime
	bool attack_enabled = true;
	bool fight_zone = false;
	int map_type = 0;
	std::vector<no_attack_area> no_attack;
};

/// <summary>The teleport rows and map rows of world.db, by lowercase map name.</summary>
/// <tags>world.db, teleport, maps</tags>
class world_data
{
public:
	/// <summary>Reads the teleport and map rows from an open world.db (game_data::load opens it read-only); nullopt, logged, on failure.</summary>
	static std::optional<world_data> read(sqlite3* db);

	/// <summary>How many teleport rows were read, over every map.</summary>
	std::size_t teleport_count() const;
	std::size_t map_count() const { return m_maps.size(); }

	/// <summary>Every teleport row whose source tile is on the map.</summary>
	const std::vector<teleport_row>& teleports_from(std::string_view map) const;

	/// <summary>The source tiles on the map whose teleport leads to dest_map (a doorway's strip); empty when there is none.</summary>
	std::vector<tile_pos> door_tiles(std::string_view map, std::string_view dest_map) const;

	/// <summary>The map's row; nullptr when world.db has none.</summary>
	const map_info* find_map(std::string_view map) const;
	/// <summary>Every maps row, by lowercase map name.</summary>
	const std::map<std::string, map_info, std::less<>>& maps() const { return m_maps; }

private:
	std::map<std::string, std::vector<teleport_row>, std::less<>> m_teleports;
	std::map<std::string, map_info, std::less<>> m_maps;
};

} // namespace hb::bot_host
