// bot_world_db.cpp: reads map_teleport_locations and maps from world.db, read-only.

#include "bot_world_db.h"
#include "bot_sqlite.h"
#include <set>

namespace hb::bot_host
{

std::optional<world_data> world_data::read(sqlite3* db)
{
	world_data data;
	const bool teleports_read = for_each_row(db, "map_teleport_locations",
		"SELECT map_name, src_x, src_y, dest_map_name, dest_x, dest_y FROM map_teleport_locations ORDER BY map_name, teleport_index",
		[&data](sqlite3_stmt* row)
		{
			teleport_row entry;
			entry.src = {sqlite3_column_int(row, 1), sqlite3_column_int(row, 2)};
			entry.dest_map = lowercase_map_name(column_text(row, 3));
			entry.dest = {sqlite3_column_int(row, 4), sqlite3_column_int(row, 5)};
			data.m_teleports[lowercase_map_name(column_text(row, 0))].push_back(std::move(entry));
		});
	if (!teleports_read) return std::nullopt;
	const bool maps_read = for_each_row(db, "maps",
		"SELECT m.map_name, m.location_name, m.level_limit, m.upper_level_limit, m.random_mob_generator_enabled, m.random_mob_generator_level,"
		" m.recall_impossible, EXISTS (SELECT 1 FROM active_maps a WHERE a.map_name = m.map_name AND a.active <> 0), m.maximum_object,"
		" m.attack_enabled, m.is_fight_zone, m.map_type FROM maps m",
		[&data](sqlite3_stmt* row)
		{
			map_info info;
			info.location = lowercase_map_name(column_text(row, 1));
			info.level_limit = sqlite3_column_int(row, 2);
			info.upper_level_limit = sqlite3_column_int(row, 3);
			info.random_mobs = sqlite3_column_int(row, 4) != 0;
			info.random_level = sqlite3_column_int(row, 5);
			info.recall_impossible = sqlite3_column_int(row, 6) != 0;
			info.active = sqlite3_column_int(row, 7) != 0;
			info.maximum_object = sqlite3_column_int(row, 8);
			info.attack_enabled = sqlite3_column_int(row, 9) != 0;
			info.fight_zone = sqlite3_column_int(row, 10) != 0;
			info.map_type = sqlite3_column_int(row, 11);
			data.m_maps[lowercase_map_name(column_text(row, 0))] = std::move(info);
		});
	if (!maps_read) return std::nullopt;
	const bool areas_read = for_each_row(db, "map_no_attack_areas",
		"SELECT map_name, tile_x, tile_y, tile_w, tile_h FROM map_no_attack_areas ORDER BY map_name, area_index",
		[&data](sqlite3_stmt* row)
		{
			const auto found = data.m_maps.find(lowercase_map_name(column_text(row, 0)));
			if (found == data.m_maps.end()) return;
			found->second.no_attack.push_back({sqlite3_column_int(row, 1), sqlite3_column_int(row, 2), sqlite3_column_int(row, 3),
				sqlite3_column_int(row, 4)});
		});
	if (!areas_read) return std::nullopt;
	return data;
}

std::size_t world_data::teleport_count() const
{
	std::size_t rows = 0;
	for (const auto& [map, entries] : m_teleports) rows += entries.size();
	return rows;
}

const std::vector<teleport_row>& world_data::teleports_from(std::string_view map) const
{
	static const std::vector<teleport_row> none;
	const auto found = m_teleports.find(lowercase_map_name(map));
	return found != m_teleports.end() ? found->second : none;
}

std::vector<tile_pos> world_data::door_tiles(std::string_view map, std::string_view dest_map) const
{
	// A source tile with several rows teleports to one of them at random (map.cpp search_teleport_dest): a tile counts
	// only when every row on it leads to dest_map
	const std::string dest = lowercase_map_name(dest_map);
	const auto& rows = teleports_from(map);
	std::set<std::pair<int, int>> leads_there;
	std::set<std::pair<int, int>> leads_elsewhere;
	for (const auto& row : rows)
	{
		(row.dest_map == dest ? leads_there : leads_elsewhere).insert({row.src.x, row.src.y});
	}
	std::vector<tile_pos> tiles;
	for (const auto& [x, y] : leads_there)
	{
		if (!leads_elsewhere.contains({x, y})) tiles.push_back({x, y});
	}
	return tiles;
}

const map_info* world_data::find_map(std::string_view map) const
{
	const auto found = m_maps.find(lowercase_map_name(map));
	return found != m_maps.end() ? &found->second : nullptr;
}

} // namespace hb::bot_host
