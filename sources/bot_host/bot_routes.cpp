// bot_routes.cpp: map routes over the teleport table and the walker that follows them. Notes: bot_routes.h.

#include "bot_routes.h"
#include "bot_clock.h"
#include "bot_map.h"
#include "bot_shared.h"
#include "bot_thoughts.h"
#include <algorithm>
#include <deque>
#include <format>
#include <functional>
#include <map>
#include <queue>
#include <set>
#include <utility>

namespace hb::bot_host
{


/// <summary>Whether the map's level range lets a character of this level in (maps rows; a map world.db lacks is let in).</summary>
static bool level_admits(const map_info* info, int level)
{
	if (!info) return true;
	if (info->level_limit > 0 && level < info->level_limit) return false;
	return info->upper_level_limit <= 0 || level <= info->upper_level_limit;
}

/// <summary>What passing through dest on the way to goal costs besides its door: more when dest has random monsters and is not the goal.</summary>
static int surcharge_of(const travel_settings& travel, const map_info* info, const std::string& dest, const std::string& goal)
{
	return dest != goal && info && info->random_mobs ? travel.monster_map_cost : 0;
}

/// <summary>What a step costs: its door and surcharge, or the provider's say (never under 0).</summary>
static int priced(const travel_settings& travel, const edge_cost_fn& edges, std::string_view from, const std::string& dest, bool passes, int surcharge)
{
	return edges ? std::max(edges(route_edge{from, dest, passes, travel.door_cost, surcharge}), 0) : travel.door_cost + surcharge;
}

/// <summary>map_route_cost, with hazards false the provider is asked as if no map were passed through (so it adds no hostile-unit cost).</summary>
static int route_cost(const world_data& world, const travel_settings& travel, const std::vector<std::string>& route, std::string_view from,
	const edge_cost_fn& edges, bool hazards)
{
	int cost = 0;
	std::string previous = lowercase_map_name(from);
	for (const std::string& map : route)
	{
		const bool passes = hazards && map != route.back();
		cost += priced(travel, edges, previous, map, passes, surcharge_of(travel, world.find_map(map), map, route.back()));
		previous = map;
	}
	return cost;
}

int map_route_cost(const world_data& world, const travel_settings& travel, const std::vector<std::string>& route, std::string_view from,
	const edge_cost_fn& edges)
{
	return route_cost(world, travel, route, from, edges, true);
}

std::string join_route(const std::vector<std::string>& route)
{
	std::string text;
	for (const std::string& map : route) text += (text.empty() ? "" : ">") + map;
	return text;
}

std::optional<std::string> route_change_note(const world_data& world, const travel_settings& travel, std::string_view from, std::string_view to,
	int level, std::string_view enemy_town, const edge_cost_fn& edges, const std::vector<std::string>& learned)
{
	if (!edges || learned.empty()) return std::nullopt;
	const auto fixed = find_map_route(world, travel, from, to, level, enemy_town);
	if (!fixed || *fixed == learned) return std::nullopt;
	// What moved it: a leg's learned cost, a hostile unit's sighting, or both (on either route)
	bool legs = false;
	bool hazards = false;
	for (const std::vector<std::string>* route : {&learned, &*fixed})
	{
		const int full = route_cost(world, travel, *route, from, edges, true);
		const int by_legs = route_cost(world, travel, *route, from, edges, false);
		hazards = hazards || full != by_legs;
		legs = legs || by_legs != route_cost(world, travel, *route, from, {}, false);
	}
	return std::format("shared: route to {} via {} instead of {}, {} (costs {} learned against {} for the static route)", to, join_route(learned),
		join_route(*fixed), legs && hazards ? "learned legs and hostile units seen" : hazards ? "hostile units seen on the static route" : "learned leg times",
		map_route_cost(world, travel, learned, from, edges), map_route_cost(world, travel, *fixed, from, edges));
}

std::string_view enemy_town_of(std::string_view location)
{
	if (location.starts_with("are")) return "elvine";
	if (location.starts_with("elv")) return "aresden";
	return {};
}

std::optional<std::vector<std::string>> find_map_route(const world_data& world, const travel_settings& travel, std::string_view from, std::string_view to,
	int level, std::string_view enemy_town, const edge_cost_fn& edges)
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
			const int step = priced(travel, edges, map, dest, dest != goal, surcharge_of(travel, info, dest, goal));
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

const std::vector<region_door>& region_doors(const world_data& world, const map_grid& grid)
{
	if (const std::vector<region_door>* known = grid.cached_region_doors()) return *known;
	// Each source tile's landing region; 0 once a row on it leads elsewhere (another map, the initial point, another region, or a landing
	// touching more than one region)
	constexpr std::uint32_t mixed = 0;
	std::map<std::pair<int, int>, std::uint32_t> landing;
	for (const teleport_row& row : world.teleports_from(grid.name()))
	{
		std::uint32_t to = mixed;
		if (row.dest_map == grid.name() && row.dest.x >= 0 && row.dest.y >= 0)
		{
			const std::vector<std::uint32_t> touching = grid.regions_touching(row.dest);
			if (touching.size() == 1) to = touching.front();
		}
		const auto [at, fresh] = landing.try_emplace({row.src.x, row.src.y}, to);
		if (!fresh && at->second != to) at->second = mixed;
	}
	std::vector<region_door> doors;
	for (const auto& [src, to] : landing)
	{
		const std::uint32_t from = grid.region_at({src.first, src.second});
		if (to != mixed && from != 0 && from != to) doors.push_back({{src.first, src.second}, from, to});
	}
	return grid.cache_region_doors(std::move(doors));
}

std::set<std::uint32_t> regions_reached(const world_data& world, const map_grid& grid, const std::vector<tile_pos>& from)
{
	std::set<std::uint32_t> reached;
	std::vector<std::uint32_t> open;
	for (const tile_pos tile : from)
	{
		for (const std::uint32_t region : grid.regions_touching(tile))
		{
			if (reached.insert(region).second) open.push_back(region);
		}
	}
	const std::vector<region_door>& doors = region_doors(world, grid);
	while (!open.empty())
	{
		const std::uint32_t region = open.back();
		open.pop_back();
		for (const region_door& door : doors)
		{
			if (door.from == region && reached.insert(door.to).second) open.push_back(door.to);
		}
	}
	return reached;
}

std::optional<region_leg> next_region_leg(const world_data& world, const map_grid& grid, tile_pos from, const std::set<std::uint32_t>& goals)
{
	const std::vector<std::uint32_t> starts = grid.regions_touching(from);
	if (std::any_of(starts.begin(), starts.end(), [&goals](std::uint32_t region) { return goals.contains(region); })) return std::nullopt;

	// Breadth first: every door costs one, and a map has a few regions
	const std::vector<region_door>& doors = region_doors(world, grid);
	std::map<std::uint32_t, std::uint32_t> parent;   // region -> the region its first door was taken from (a start: itself)
	std::deque<std::uint32_t> open;
	for (const std::uint32_t region : starts)
	{
		parent.emplace(region, region);
		open.push_back(region);
	}
	std::optional<std::uint32_t> found;
	while (!open.empty() && !found)
	{
		const std::uint32_t region = open.front();
		open.pop_front();
		for (const region_door& door : doors)
		{
			if (door.from != region || !parent.emplace(door.to, region).second) continue;
			if (goals.contains(door.to))
			{
				found = door.to;
				break;
			}
			open.push_back(door.to);
		}
	}
	if (!found) return std::nullopt;

	// Back to the region entered from a start: the first door leads there
	std::uint32_t first = *found;
	while (parent.at(parent.at(first)) != parent.at(first)) first = parent.at(first);
	region_leg leg{first, {}};
	for (const region_door& door : doors)
	{
		if (door.to == first && std::find(starts.begin(), starts.end(), door.from) != starts.end()) leg.doorway.push_back(door.src);
	}
	return leg;
}

void route_walker::start(std::string target_map, std::string_view enemy_town, std::vector<tile_pos> goal_tiles)
{
	m_target = lowercase_map_name(target_map);
	m_enemy_town = std::string(enemy_town);
	m_goal_tiles = std::move(goal_tiles);
	m_failure.clear();
	m_door_started = false;
	m_failures = 0;
	m_hazard_waits = 0;
	m_retry_at_ms = 0;
	m_route_noted = false;
}

route_walker::result route_walker::count_failure(std::string why, bot_time now)
{
	m_failure = std::move(why);
	m_retry_at_ms = now + m_retry_ms;
	return ++m_failures >= m_max_failures ? result::failed : result::running;
}

route_walker::result route_walker::update(navigator& nav, const world_data& world, const travel_settings& travel, int level, bot_time now, shared_reporter* report)
{
	m_max_failures = travel.max_route_failures;
	m_retry_ms = travel.route_retry_ms;
	if (m_failures >= m_max_failures) return result::failed;
	if (m_door_started)
	{
		if (nav.status() == task_status::running) return result::running;   // the door, or the caller's walk that replaced it
		m_door_started = false;
		const bool own_task = nav.task_serial() == m_door_serial;   // a walk out of a hostile unit's zone that replaced it counts nothing
		if (report)
		{
			if (!own_task) report->leg_dropped();
			else if (nav.status() == task_status::failed) report->leg_failed();
			else report->leg_arrived(lowercase_map_name(nav.map_name()), now);
		}
		if (own_task && nav.status() == task_status::failed && count_failure(nav.failure(), now) == result::failed) return result::failed;
		if (own_task && nav.status() == task_status::done) m_failures = 0;   // a door taken: the next door's failures count afresh
	}
	const bool on_target = nav.map_name() == m_target;
	if (on_target && goal_in_reach(nav)) return result::arrived;
	if (nav.busy() || !reached(now, m_retry_at_ms)) return result::running;

	const map_grid* grid = nav.grid();
	std::string next_map;
	std::set<std::uint32_t> goal_regions;   // the regions of this map the next door (or the goal) lies in
	if (on_target)
	{
		// goal_in_reach was false: grid is set and some goal tile is walkable
		for (const tile_pos tile : m_goal_tiles)
		{
			if (const std::uint32_t region = grid->region_at(tile)) goal_regions.insert(region);
		}
	}
	else
	{
		// What its faction's bots learned of the doors and the hostile units on the way (HH-0699 P4)
		const edge_cost_fn edges = report && report->pool() ? shared_edge_costs(*report->pool()) : edge_cost_fn{};
		const auto route = find_map_route(world, travel, nav.map_name(), m_target, std::max(level, 1), m_enemy_town, edges);
		if (route && !m_route_noted)
		{
			// Said once a trip, when the learned costs moved it off the static route
			if (const auto note = route_change_note(world, travel, nav.map_name(), m_target, std::max(level, 1), m_enemy_town, edges, *route))
			{
				m_route_noted = true;
				think(thought_kind::plan, report->account(), *note);
			}
		}
		if (!route || route->empty())
		{
			m_failures = m_max_failures;
			m_failure = std::format("no chain of doors from {} to {}", nav.map_name(), m_target);
			return result::failed;
		}
		next_map = route->front();
		// The door is walkable from here, or the map has no grid: straight to it (its own checks say why it fails)
		bool door_in_reach = !grid;
		for (const tile_pos tile : grid ? world.door_tiles(nav.map_name(), next_map) : std::vector<tile_pos>{})
		{
			if (!grid->walkable(tile.x, tile.y)) continue;
			goal_regions.insert(grid->region_at(tile));
			door_in_reach = door_in_reach || grid->statically_reachable(nav.position(), tile);
		}
		if (door_in_reach || goal_regions.empty()) return take_door(nav, next_map, nullptr, now, report);
	}

	const auto leg = next_region_leg(world, *grid, nav.position(), goal_regions);
	if (!leg)
	{
		if (!on_target) return take_door(nav, next_map, nullptr, now, report);   // fails: no door of it can be reached, which counts
		m_failures = m_max_failures;
		m_failure = std::format("no door of {} leads from ({},{}) to the part of the map the goal is in", nav.map_name(), nav.position().x,
			nav.position().y);
		return result::failed;
	}
	return take_door(nav, nav.map_name(), &*leg, now, report);
}

bool route_walker::goal_in_reach(const navigator& nav) const
{
	const map_grid* grid = nav.grid();
	if (!grid) return true;
	bool any_walkable = false;
	for (const tile_pos tile : m_goal_tiles)
	{
		if (!grid->walkable(tile.x, tile.y)) continue;
		if (grid->statically_reachable(nav.position(), tile)) return true;
		any_walkable = true;
	}
	return !any_walkable;
}

route_walker::result route_walker::take_door(navigator& nav, const std::string& dest_map, const region_leg* leg, bot_time now, shared_reporter* report)
{
	const bool started = leg ? nav.go_through_map_door(leg->doorway, leg->region, travel_pace::arrive) : nav.go_through_door(dest_map, travel_pace::arrive);
	if (!started)
	{
		if (!nav.failed_by_hazard()) return count_failure(nav.failure(), now);
		// A hostile unit holds the door: wait and try again, no door failure; a unit that stays ends the trip after hazard.max_door_waits
		m_failure = nav.failure();
		m_retry_at_ms = now + m_retry_ms;
		if (++m_hazard_waits < nav.max_door_waits()) return result::running;
		m_failures = m_max_failures;
		return result::failed;
	}
	m_hazard_waits = 0;
	m_door_started = true;
	m_door_serial = nav.task_serial();
	if (report) report->leg_started(lowercase_map_name(nav.map_name()), lowercase_map_name(dest_map), now);   // a region leg is no map to map
	return result::running;
}

} // namespace hb::bot_host
