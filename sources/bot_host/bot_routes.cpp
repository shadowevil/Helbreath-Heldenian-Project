// bot_routes.cpp: map routes over the teleport table and the walker that follows them. Notes: bot_routes.h.

#include "bot_routes.h"
#include "bot_clock.h"
#include <algorithm>
#include <format>
#include <functional>
#include <map>
#include <queue>
#include <set>
#include <utility>

namespace hb::bot_host
{

constexpr int door_cost = 1;
constexpr int monster_map_cost = 10;            // passing through a map with random monsters
constexpr int max_route_failures = 3;
constexpr bot_time route_retry_ms = 2000;  // after a failed door, before planning again

/// <summary>Whether the map's level range lets a character of this level in (maps rows; a map world.db lacks is let in).</summary>
static bool level_admits(const map_info* info, int level)
{
	if (!info) return true;
	if (info->level_limit > 0 && level < info->level_limit) return false;
	return info->upper_level_limit <= 0 || level <= info->upper_level_limit;
}

/// <summary>What entering dest costs on the way to goal: a door, and more when dest has random monsters and is not the goal.</summary>
static int step_cost(const map_info* info, const std::string& dest, const std::string& goal)
{
	return door_cost + (dest != goal && info && info->random_mobs ? monster_map_cost : 0);
}

int map_route_cost(const world_data& world, const std::vector<std::string>& route)
{
	int cost = 0;
	for (const std::string& map : route) cost += step_cost(world.find_map(map), map, route.back());
	return cost;
}

std::string_view enemy_town_of(std::string_view location)
{
	if (location.starts_with("are")) return "elvine";
	if (location.starts_with("elv")) return "aresden";
	return {};
}

std::optional<std::vector<std::string>> find_map_route(const world_data& world, std::string_view from, std::string_view to, int level,
	std::string_view enemy_town)
{
	const std::string start = lowercase_map_name(from);
	const std::string goal = lowercase_map_name(to);
	if (start == goal) return std::vector<std::string>{};

	using entry = std::pair<int, std::string>;   // cost so far, map
	std::priority_queue<entry, std::vector<entry>, std::greater<>> open;
	std::map<std::string, int, std::less<>> cost{{start, 0}};
	std::map<std::string, std::string, std::less<>> parent;
	open.push({0, start});

	while (!open.empty())
	{
		auto [so_far, map] = open.top();
		open.pop();
		if (map == goal) break;
		if (so_far > cost[map]) continue;   // a cheaper way here was already expanded

		std::set<std::string> destinations;
		for (const auto& row : world.teleports_from(map)) destinations.insert(row.dest_map);
		for (const std::string& dest : destinations)
		{
			const map_info* info = world.find_map(dest);
			if (!level_admits(info, level)) continue;
			if (!enemy_town.empty() && info && info->location == enemy_town) continue;
			const int step = step_cost(info, dest, goal);
			const auto known = cost.find(dest);
			if (known != cost.end() && known->second <= so_far + step) continue;
			cost[dest] = so_far + step;
			parent[dest] = map;
			open.push({so_far + step, dest});
		}
	}

	if (!parent.contains(goal)) return std::nullopt;
	std::vector<std::string> route;
	for (std::string map = goal; map != start; map = parent.at(map)) route.push_back(map);
	return std::vector<std::string>(route.rbegin(), route.rend());
}

void route_walker::start(std::string target_map, std::string_view enemy_town)
{
	m_target = lowercase_map_name(target_map);
	m_enemy_town = std::string(enemy_town);
	m_failure.clear();
	m_door_started = false;
	m_failures = 0;
	m_hazard_waits = 0;
	m_retry_at_ms = 0;
}

route_walker::result route_walker::count_failure(std::string why, bot_time now)
{
	m_failure = std::move(why);
	m_retry_at_ms = now + route_retry_ms;
	return ++m_failures >= max_route_failures ? result::failed : result::running;
}

route_walker::result route_walker::update(navigator& nav, const world_data& world, int level, bot_time now)
{
	if (m_failures >= max_route_failures) return result::failed;
	if (m_door_started)
	{
		if (nav.status() == task_status::running) return result::running;   // the door, or the caller's walk that replaced it
		m_door_started = false;
		const bool own_task = nav.task_serial() == m_door_serial;   // a walk out of a hostile unit's zone that replaced it counts nothing
		if (own_task && nav.status() == task_status::failed && count_failure(nav.failure(), now) == result::failed) return result::failed;
	}
	if (nav.map_name() == m_target) return result::arrived;
	if (nav.busy() || !reached(now, m_retry_at_ms)) return result::running;

	const auto route = find_map_route(world, nav.map_name(), m_target, std::max(level, 1), m_enemy_town);
	if (!route || route->empty())
	{
		m_failures = max_route_failures;
		m_failure = std::format("no chain of doors from {} to {}", nav.map_name(), m_target);
		return result::failed;
	}
	if (!nav.go_through_door(route->front(), travel_pace::arrive))
	{
		if (!nav.failed_by_hazard()) return count_failure(nav.failure(), now);
		// A hostile unit holds the door: wait and try again, no door failure; a unit that stays ends the trip after hazard.max_door_waits
		m_failure = nav.failure();
		m_retry_at_ms = now + route_retry_ms;
		if (++m_hazard_waits < nav.max_door_waits()) return result::running;
		m_failures = max_route_failures;
		return result::failed;
	}
	m_hazard_waits = 0;
	m_door_started = true;
	m_door_serial = nav.task_serial();
	return result::running;
}

} // namespace hb::bot_host
