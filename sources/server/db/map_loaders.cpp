#include "map_loaders.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <string_view>

#include "../map.h"
#include "../teleport_loc.h"
#include "../strategic_point.h"
#include "log.h"
#include "text_copy.h"

namespace hb::server::db::map_loader_detail
{
	/// <summary>Reads a leading integer from a token as atoi does: leading whitespace and one sign are skipped, parsing stops at the first non-digit and a token without a number reads as 0.</summary>
	/// <remarks>A value out of int range reads as 0 (atoi leaves it undefined).</remarks>
	inline int parse_waypoint_token(std::string_view token)
	{
		while (!token.empty() && std::isspace(static_cast<unsigned char>(token.front())))
			token.remove_prefix(1);
		if (!token.empty() && token.front() == '+')
		{
			token.remove_prefix(1);
			if (!token.empty() && token.front() == '-')
				return 0;
		}
		int value = 0;
		std::from_chars(token.data(), token.data() + token.size(), value);
		return value;
	}

	/// <summary>Parses comma-separated waypoint indices into a char array; slots the list does not fill are -1.</summary>
	/// <tags>map loader, waypoints, parsing</tags>
	/// <remarks>Empty tokens are skipped as strtok skipped them; each token reads as atoi would (see parse_waypoint_token).</remarks>
	template <std::size_t N>
	void parse_waypoint_list(std::string_view list, char (&waypoints)[N])
	{
		std::fill(std::begin(waypoints), std::end(waypoints), static_cast<char>(-1));

		std::size_t index = 0;
		while (!list.empty() && index < N)
		{
			const std::size_t comma = list.find(',');
			const std::string_view token = list.substr(0, comma);
			list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
			if (token.empty())
				continue;
			waypoints[index++] = static_cast<char>(parse_waypoint_token(token));
		}
	}
}

using hb::server::db::copy_text;
using hb::server::db::map_loader_detail::parse_waypoint_list;

bool load_map_base_settings(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT location_name, maximum_object, level_limit, upper_level_limit, map_type,"
		" random_mob_generator_enabled, random_mob_generator_level,"
		" mineral_generator_enabled, mineral_generator_level,"
		" max_fish, max_mineral, fixed_day_mode, recall_impossible,"
		" apocalypse_map, apocalypse_mob_gen_type, citizen_limit, is_fight_zone,"
		" heldenian_map, heldenian_mode_map, mob_event_amount, energy_sphere_auto_creation, pk_mode,"
		" attack_enabled, display_name"
		" FROM maps WHERE map_name = ? COLLATE NOCASE;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	bool ok = false;
	if (stmt->step())
	{
		int col = 0;
		copy_text(map->m_location_name, stmt->column_string(col++));
		map->m_maximum_object = stmt->column_int(col++);
		map->m_level_requirement = stmt->column_int(col++);
		map->m_upper_level_limit = stmt->column_int(col++);
		map->m_type = static_cast<char>(stmt->column_int(col++));
		map->m_random_mob_generator = stmt->column_int(col++) != 0;
		map->m_random_mob_generator_level = static_cast<char>(stmt->column_int(col++));
		map->m_mineral_generator = stmt->column_int(col++) != 0;
		map->m_mineral_generator_level = static_cast<char>(stmt->column_int(col++));
		map->m_max_fish = stmt->column_int(col++);
		map->m_max_mineral = stmt->column_int(col++);
		map->m_is_fixed_day_mode = stmt->column_int(col++) != 0;
		map->m_is_recall_impossible = stmt->column_int(col++) != 0;
		map->m_is_apocalypse_map = stmt->column_int(col++) != 0;
		map->m_apocalypse_mob_gen_type = stmt->column_int(col++);
		map->m_is_citizen_limit = stmt->column_int(col++) != 0;
		map->m_is_fight_zone = stmt->column_int(col++) != 0;
		map->m_is_heldenian_map = stmt->column_int(col++) != 0;
		map->m_heldenian_mode_map = static_cast<char>(stmt->column_int(col++));
		map->m_mob_event_amount = static_cast<short>(stmt->column_int(col++));
		map->m_is_energy_sphere_auto_creation = stmt->column_int(col++) != 0;
		col++; // pk_mode - read but no direct member
		map->m_is_attack_enabled = stmt->column_int(col++) != 0;
		copy_text(map->m_display_name, stmt->column_string(col++));
		ok = true;
	}

	stmt.reset();
	return ok;
}

bool load_map_teleport_locations(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT teleport_index, src_x, src_y, dest_map_name, dest_x, dest_y, direction"
		" FROM map_teleport_locations WHERE map_name = ? COLLATE NOCASE ORDER BY teleport_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxTeleportLoc) continue;

		if (map->m_teleport_loc[idx] == nullptr)
		{
			map->m_teleport_loc[idx] = new CTeleportLoc;
		}

		CTeleportLoc* tele = map->m_teleport_loc[idx];
		tele->m_src_x = static_cast<short>(stmt->column_int(1));
		tele->m_src_y = static_cast<short>(stmt->column_int(2));
		copy_text(tele->m_dest_map_name, stmt->column_string(3));
		tele->m_dest_x = static_cast<short>(stmt->column_int(4));
		tele->m_dest_y = static_cast<short>(stmt->column_int(5));
		const int dir_value = stmt->column_int(6);
		if (dir_value < 1 || dir_value > 8)
		{
			hb::logger::warn("database: map {} teleport {} has direction {} (want 1-8); using south", map_name, idx, dir_value);
			tele->m_dir = direction::south;
		}
		else
		{
			tele->m_dir = static_cast<direction>(dir_value);
		}
	}

	stmt.reset();
	return true;
}

bool load_map_initial_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT point_index, x, y FROM map_initial_points WHERE map_name = ? COLLATE NOCASE ORDER BY point_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxInitialPoint) continue;

		map->m_initial_point[idx].x = stmt->column_int(1);
		map->m_initial_point[idx].y = stmt->column_int(2);
	}

	stmt.reset();
	return true;
}

bool load_map_waypoints(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT waypoint_index, x, y FROM map_waypoints WHERE map_name = ? COLLATE NOCASE ORDER BY waypoint_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxWaypointCfg) continue;

		map->m_waypoint_list[idx].x = stmt->column_int(1);
		map->m_waypoint_list[idx].y = stmt->column_int(2);
	}

	stmt.reset();
	return true;
}

bool load_map_no_attack_areas(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT area_index, tile_x, tile_y, tile_w, tile_h"
		" FROM map_no_attack_areas WHERE map_name = ? COLLATE NOCASE ORDER BY area_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxNmr) continue;

		map->m_no_attack_rect[idx] = hb::shared::geometry::GameRectangle(
			stmt->column_int(1),
			stmt->column_int(2),
			stmt->column_int(3),
			stmt->column_int(4));
	}

	stmt.reset();
	return true;
}

bool load_map_npc_avoid_rects(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT rect_index, tile_x, tile_y, tile_w, tile_h"
		" FROM map_npc_avoid_rects WHERE map_name = ? COLLATE NOCASE ORDER BY rect_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxMgar) continue;

		map->m_mob_generator_avoid_rect[idx] = hb::shared::geometry::GameRectangle(
			stmt->column_int(1),
			stmt->column_int(2),
			stmt->column_int(3),
			stmt->column_int(4));
	}

	stmt.reset();
	return true;
}

bool load_map_spot_mob_generators(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT generator_index, generator_type, tile_x, tile_y, tile_w, tile_h,"
		" waypoints, npc_config_id, max_mobs, prob_sa, kind_sa"
		" FROM map_spot_mob_generators WHERE map_name = ? COLLATE NOCASE ORDER BY generator_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxSpotMobGenerator) continue;

		map->m_spot_mob_generator[idx].is_defined = true;
		map->m_spot_mob_generator[idx].type = static_cast<char>(stmt->column_int(1));
		map->m_spot_mob_generator[idx].rcRect = hb::shared::geometry::GameRectangle(
			stmt->column_int(2),
			stmt->column_int(3),
			stmt->column_int(4),
			stmt->column_int(5));

		parse_waypoint_list(stmt->column_string(6), map->m_spot_mob_generator[idx].waypoints);

		map->m_spot_mob_generator[idx].npc_config_id = stmt->column_int(7);
		map->m_spot_mob_generator[idx].max_mobs = stmt->column_int(8);
		map->m_spot_mob_generator[idx].prob_sa = stmt->column_int(9);
		map->m_spot_mob_generator[idx].kind_sa = stmt->column_int(10);
		map->m_spot_mob_generator[idx].cur_mobs = 0;
		map->m_spot_mob_generator[idx].total_active_mob = 0;
	}

	stmt.reset();
	return true;
}

bool load_map_fish_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT point_index, x, y FROM map_fish_points WHERE map_name = ? COLLATE NOCASE ORDER BY point_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxFishPoint) continue;

		map->m_fish_point_list[idx].x = stmt->column_int(1);
		map->m_fish_point_list[idx].y = stmt->column_int(2);
		map->m_total_fish_point++;
	}

	stmt.reset();
	return true;
}

bool load_map_mineral_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT point_index, x, y FROM map_mineral_points WHERE map_name = ? COLLATE NOCASE ORDER BY point_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxMineralPoint) continue;

		map->m_mineral_point_list[idx].x = stmt->column_int(1);
		map->m_mineral_point_list[idx].y = stmt->column_int(2);
		map->m_total_mineral_point++;
	}

	stmt.reset();
	return true;
}

bool load_map_strategic_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT point_index, side, point_value, x, y"
		" FROM map_strategic_points WHERE map_name = ? COLLATE NOCASE ORDER BY point_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxStrategicPoints) continue;

		if (map->m_strategic_point_list[idx] == nullptr)
		{
			map->m_strategic_point_list[idx] = new CStrategicPoint;
		}

		map->m_strategic_point_list[idx]->m_side = stmt->column_int(1);
		map->m_strategic_point_list[idx]->m_value = stmt->column_int(2);
		map->m_strategic_point_list[idx]->m_x = stmt->column_int(3);
		map->m_strategic_point_list[idx]->m_y = stmt->column_int(4);
	}

	stmt.reset();
	return true;
}

bool load_map_energy_sphere_creation_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT point_index, sphere_type, x, y"
		" FROM map_energy_sphere_creation WHERE map_name = ? COLLATE NOCASE ORDER BY point_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxEnergySpheres) continue;

		map->m_energy_sphere_creation_list[idx].type = static_cast<char>(stmt->column_int(1));
		map->m_energy_sphere_creation_list[idx].x = stmt->column_int(2);
		map->m_energy_sphere_creation_list[idx].y = stmt->column_int(3);
		map->m_total_energy_sphere_creation_point++;
	}

	stmt.reset();
	return true;
}

bool load_map_energy_sphere_goal_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT point_index, result, aresden_x, aresden_y, elvine_x, elvine_y"
		" FROM map_energy_sphere_goal WHERE map_name = ? COLLATE NOCASE ORDER BY point_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxEnergySpheres) continue;

		map->m_energy_sphere_goal_list[idx].result = static_cast<char>(stmt->column_int(1));
		map->m_energy_sphere_goal_list[idx].aresden_x = stmt->column_int(2);
		map->m_energy_sphere_goal_list[idx].aresden_y = stmt->column_int(3);
		map->m_energy_sphere_goal_list[idx].elvine_x = stmt->column_int(4);
		map->m_energy_sphere_goal_list[idx].elvine_y = stmt->column_int(5);
		map->m_total_energy_sphere_goal_point++;
	}

	stmt.reset();
	return true;
}

bool load_map_strike_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT point_index, x, y, hp, effect_x1, effect_y1, effect_x2, effect_y2,"
		" effect_x3, effect_y3, effect_x4, effect_y4, effect_x5, effect_y5, related_map_name"
		" FROM map_strike_points WHERE map_name = ? COLLATE NOCASE ORDER BY point_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxStrikePoints) continue;

		map->m_strike_point[idx].x = stmt->column_int(1);
		map->m_strike_point[idx].y = stmt->column_int(2);
		map->m_strike_point[idx].hp = stmt->column_int(3);
		map->m_strike_point[idx].init_hp = map->m_strike_point[idx].hp;
		map->m_strike_point[idx].effect_x[0] = stmt->column_int(4);
		map->m_strike_point[idx].effect_y[0] = stmt->column_int(5);
		map->m_strike_point[idx].effect_x[1] = stmt->column_int(6);
		map->m_strike_point[idx].effect_y[1] = stmt->column_int(7);
		map->m_strike_point[idx].effect_x[2] = stmt->column_int(8);
		map->m_strike_point[idx].effect_y[2] = stmt->column_int(9);
		map->m_strike_point[idx].effect_x[3] = stmt->column_int(10);
		map->m_strike_point[idx].effect_y[3] = stmt->column_int(11);
		map->m_strike_point[idx].effect_x[4] = stmt->column_int(12);
		map->m_strike_point[idx].effect_y[4] = stmt->column_int(13);
		copy_text(map->m_strike_point[idx].related_map_name, stmt->column_string(14));

		// One past the highest index: the strike loops run over [0, total). point_index is 0-based (2.20's file was 1-based).
		map->m_total_strike_points = std::max(map->m_total_strike_points, idx + 1);
	}

	stmt.reset();
	return true;
}

bool load_map_item_events(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT event_index, item_name, amount, total_num, event_month, event_day, event_type, mob_list"
		" FROM map_item_events WHERE map_name = ? COLLATE NOCASE ORDER BY event_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxItemEvents) continue;

		copy_text(map->m_item_event_list[idx].item_name, stmt->column_string(1));
		map->m_item_event_list[idx].amount = stmt->column_int(2);
		map->m_item_event_list[idx].total_num = stmt->column_int(3);
		map->m_item_event_list[idx].month = stmt->column_int(4);
		map->m_item_event_list[idx].day = stmt->column_int(5);
		// event_type (column 6) and mob_list (column 7) are not stored in the CMap
		map->m_total_item_events++;
	}

	stmt.reset();
	return true;
}

bool load_map_heldenian_towers(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT tower_index, type_id, side, x, y"
		" FROM map_heldenian_towers WHERE map_name = ? COLLATE NOCASE ORDER BY tower_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxHeldenianTower) continue;

		map->m_heldenian_tower[idx].type_id = static_cast<short>(stmt->column_int(1));
		map->m_heldenian_tower[idx].side = static_cast<char>(stmt->column_int(2));
		map->m_heldenian_tower[idx].x = static_cast<short>(stmt->column_int(3));
		map->m_heldenian_tower[idx].y = static_cast<short>(stmt->column_int(4));
	}

	stmt.reset();
	return true;
}

bool load_map_heldenian_gate_doors(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT door_index, direction, x, y"
		" FROM map_heldenian_gate_doors WHERE map_name = ? COLLATE NOCASE ORDER BY door_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	while (stmt->step())
	{
		int idx = stmt->column_int(0);
		if (idx < 0 || idx >= hb::server::map::MaxHeldenianDoor) continue;

		const int dir_value = stmt->column_int(1);
		if (dir_value < 1 || dir_value > 8)
		{
			hb::logger::warn("database: map {} heldenian gate door {} has direction {} (want 1-8); using south", map_name, idx, dir_value);
			map->m_heldenian_gate_door[idx].dir = direction::south;
		}
		else
		{
			map->m_heldenian_gate_door[idx].dir = static_cast<direction>(dir_value);
		}
		map->m_heldenian_gate_door[idx].x = static_cast<short>(stmt->column_int(2));
		map->m_heldenian_gate_door[idx].y = static_cast<short>(stmt->column_int(3));
	}

	stmt.reset();
	return true;
}

bool load_map_npcs(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	return true;
}

bool load_map_apocalypse_boss(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT npc_id, tile_x, tile_y, tile_w, tile_h"
		" FROM map_apocalypse_boss WHERE map_name = ? COLLATE NOCASE;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	if (stmt->step())
	{
		map->m_apocalypse_boss_mob_npc_id = stmt->column_int(0);
		map->m_apocalypse_boss_mob = hb::shared::geometry::GameRectangle(
			stmt->column_int(1),
			stmt->column_int(2),
			stmt->column_int(3),
			stmt->column_int(4));
	}

	stmt.reset();
	return true;
}

bool load_map_dynamic_gate(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT gate_type, tile_x, tile_y, tile_w, tile_h, dest_map, dest_x, dest_y"
		" FROM map_dynamic_gate WHERE map_name = ? COLLATE NOCASE;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	stmt->bind_text(1, map_name);

	if (stmt->step())
	{
		map->m_dynamic_gate_type = static_cast<char>(stmt->column_int(0));
		map->m_dynamic_gate_coord = hb::shared::geometry::GameRectangle(
			stmt->column_int(1),
			stmt->column_int(2),
			stmt->column_int(3),
			stmt->column_int(4));
		copy_text(map->m_dynamic_gate_coord_dest_map, stmt->column_string(5));
		map->m_dynamic_gate_coord_tgt_x = static_cast<short>(stmt->column_int(6));
		map->m_dynamic_gate_coord_tgt_y = static_cast<short>(stmt->column_int(7));
	}

	stmt.reset();
	return true;
}

bool load_map_config(hb::server::db::content_source& db, std::string_view map_name, CMap* map)
{
	if (!db || map_name.empty() || map == nullptr)
	{
		return false;
	}

	if (!load_map_base_settings(db, map_name, map))
	{
		hb::logger::log("MapInfo SQLite: failed to load base settings for map {}", map_name);
		return false;
	}

	load_map_teleport_locations(db, map_name, map);
	load_map_initial_points(db, map_name, map);
	load_map_waypoints(db, map_name, map);
	load_map_no_attack_areas(db, map_name, map);
	load_map_npc_avoid_rects(db, map_name, map);
	load_map_spot_mob_generators(db, map_name, map);
	load_map_fish_points(db, map_name, map);
	load_map_mineral_points(db, map_name, map);
	load_map_strategic_points(db, map_name, map);
	load_map_energy_sphere_creation_points(db, map_name, map);
	load_map_energy_sphere_goal_points(db, map_name, map);
	load_map_strike_points(db, map_name, map);
	load_map_item_events(db, map_name, map);
	load_map_heldenian_towers(db, map_name, map);
	load_map_heldenian_gate_doors(db, map_name, map);
	load_map_npcs(db, map_name, map);
	load_map_apocalypse_boss(db, map_name, map);
	load_map_dynamic_gate(db, map_name, map);

	return true;
}
