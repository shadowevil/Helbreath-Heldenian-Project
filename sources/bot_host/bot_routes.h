// bot_routes.h: crossing maps: the chain of doors from the bot's map to another (map_teleport_locations), walked one door at a time, and
// a map's doors onto itself between its static regions (HH-0762).

#pragma once

#include "bot_config.h"
#include "bot_navigator.h"
#include "bot_world_db.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

class shared_reporter;

/// <summary>One step of a route as an edge-cost provider sees it (HH-0708).</summary>
/// <tags>routing, cost, shared learning</tags>
struct route_edge
{
	std::string_view from;   // the lowercase map the door is taken on ("william:&lt;hall&gt;" for a William teleport)
	std::string_view dest;   // the lowercase map it leads to
	bool passes = false;     // dest is passed through on the way, not the goal
	int door = 0;            // the static cost of the door itself (a William teleport's part too): what learned leg times may blend
	int surcharge = 0;       // the static extra for passing through a map with random monsters; the provider keeps it whole
};

/// <summary>What a step costs, whole and at least 0; empty means every step costs its door plus its
/// surcharge. Built by shared_edge_costs (bot_shared.h) from what a faction's bots learned of door legs and hostile units.</summary>
/// <tags>routing, cost, shared learning</tags>
using edge_cost_fn = std::function<int(const route_edge&)>;

/// <summary>The maps to pass through from from to to: the first door's destination first, to last; empty when from is to; nullopt when
/// no chain of doors leads there.</summary>
/// <tags>routing, teleport, maps, dijkstra</tags>
/// <remarks>Each door costs travel.door_cost; a map with random monsters costs travel.monster_map_cost more to pass through (not to arrive
/// in), so a bot that cannot fight goes round one when it can. Maps whose level range shuts the bot out are never entered. A door whose destination is (-1,-1) lands
/// anywhere on its map, which is fine: the next door is planned from wherever the bot arrives. With enemy_town given (aresden or
/// elvine), no map of that town's location is entered on the way (HH-0669: dglv2 and middleland join both towns; a citizen is
/// recalled from the other town's maps). With edges (HH-0708) each step costs what the provider says instead of its base; an empty
/// provider changes nothing.</remarks>
std::optional<std::vector<std::string>> find_map_route(const world_data& world, const travel_settings& travel, std::string_view from, std::string_view to,
	int level, std::string_view enemy_town = {}, const edge_cost_fn& edges = {});

/// <summary>The maps of a route joined with ">" (empty for no maps).</summary>
/// <tags>routing, text</tags>
std::string join_route(const std::vector<std::string>& route);

/// <summary>What find_map_route charges for a route it returned from from (the map the first door is taken on): travel.door_cost a door, more
/// (travel.monster_map_cost) for each map with random monsters passed through (not the last), or what edges says of each step.</summary>
/// <tags>routing, cost</tags>
int map_route_cost(const world_data& world, const travel_settings& travel, const std::vector<std::string>& route, std::string_view from = {},
	const edge_cost_fn& edges = {});

/// <summary>The thought "shared: route ..." when the learned costs make find_map_route choose another route than the static ones do (HH-0708),
/// else nullopt; learned is the route found with edges. Nothing with an empty provider.</summary>
/// <tags>routing, shared learning, thoughts</tags>
std::optional<std::string> route_change_note(const world_data& world, const travel_settings& travel, std::string_view from, std::string_view to,
	int level, std::string_view enemy_town, const edge_cost_fn& edges, const std::vector<std::string>& learned);

/// <summary>The other town of a character's location (aresden for an elvine citizen and so on); empty for a traveller.</summary>
/// <tags>routing, citizenship</tags>
std::string_view enemy_town_of(std::string_view location);

/// <summary>Whether map is one of the two towns (aresden, elvine), walked through inside its walls.</summary>
/// <tags>routing, citizenship</tags>
inline bool is_town(std::string_view map) { return map == "aresden" || map == "elvine"; }

/// <summary>The map's doors onto itself that lead from one static region to another (region_door, bot_map.h), built once per map and kept
/// on its grid. A source tile counts only when it can be walked on and every row on it lands on this map in the same region (a tile with
/// several rows teleports to one at random, as door_tiles); a landing at the initial point (-1,-1), or one whose tile cannot be walked on
/// and touches no region or more than one (where get_empty_position puts the bot is not known), is left out. The server moves the bot by
/// the same RequestTeleportAuth and RequestTeleport as a door to another map and answers with ResponseInitData naming this map
/// (teleport_handler.cpp).</summary>
/// <tags>routing, teleport, regions</tags>
const std::vector<region_door>& region_doors(const world_data& world, const map_grid& grid);

/// <summary>Every region reached from the regions round from (regions_touching of each), through region_doors any number of times. The
/// graph is directed: some doors have no way back (dglv2 157,85 to 41,34).</summary>
/// <tags>routing, regions, reachability</tags>
std::set<std::uint32_t> regions_reached(const world_data& world, const map_grid& grid, const std::vector<tile_pos>& from);

/// <summary>The next door of a way across one map's regions: the region it leads into and its doorway (the source tiles from the bot's
/// regions into it).</summary>
/// <tags>routing, regions</tags>
struct region_leg
{
	std::uint32_t region = 0;
	std::vector<tile_pos> doorway;
};

/// <summary>The first door of the fewest-doors way from from to any of goals (regions of grid); nullopt when from already touches a goal
/// region, or no chain of the map's region_doors leads to one.</summary>
/// <tags>routing, regions, bfs</tags>
std::optional<region_leg> next_region_leg(const world_data& world, const map_grid& grid, tile_pos from, const std::set<std::uint32_t>& goals);

/// <summary>Takes one bot to another map, door after door, planning again from wherever each door (or a death) left it; on a map split into
/// regions (dglv2) it takes the map's doors onto itself to the region of the next door, or of the goal tiles on the last map (HH-0762).</summary>
/// <tags>routing, teleport, navigator, regions</tags>
class route_walker
{
public:
	enum class result : std::uint8_t
	{
		running,
		arrived,
		failed,   // failure() says why
	};

	/// <summary>Starts (or restarts) the trip to target_map, forgetting earlier failures; no map of enemy_town is entered on the way. With
	/// goal tiles (a hunting spot's, HH-0762) it arrives only once one of them can be walked to; with none, or none walkable, on the map.</summary>
	void start(std::string target_map, std::string_view enemy_town = {}, std::vector<tile_pos> goal_tiles = {});

	/// <summary>Runs the trip: the next door when the last one is through. A task the caller gave the navigator meanwhile (a hunt's walk
	/// out of a hostile unit's zone, HH-0695) ends uncounted, as does a door refused for a hostile unit (navigator::failed_by_hazard): the
	/// route waits and tries again, and only the terrain's failures count toward travel.max_route_failures, which start again after each door
	/// taken (HH-0762: a dglv2 trip takes several); a unit holding the door hazard.max_door_waits times in a row (navigator::max_door_waits)
	/// fails the trip. With a reporter (HH-0699), each door onto another map is a leg it times: started at the door, arrived when the door
	/// task is done on the dest map, failed when it failed, dropped when another walk replaced it. The route is planned with the costs its faction learned (shared_edge_costs,
	/// HH-0708); once
	/// a trip, when they moved it off the static route, a "shared: route" thought says so.</summary>
	result update(navigator& nav, const world_data& world, const travel_settings& travel, int level, bot_time now, shared_reporter* report = nullptr);

	const std::string& target() const { return m_target; }
	/// <summary>Whether the trip was started with goal tiles (a spot's part of its map): a hunt books the spot when such a trip fails.</summary>
	bool has_goal_tiles() const { return !m_goal_tiles.empty(); }
	const std::string& failure() const { return m_failure; }

private:
	/// <summary>Counts a failed door; failed once max_failures were counted.</summary>
	result count_failure(std::string why, bot_time now);
	/// <summary>Whether the trip is over on the target map: no goal tile walkable, or one in the bot's static region.</summary>
	bool goal_in_reach(const navigator& nav) const;
	/// <summary>Starts a door (to dest_map, or onto this map by leg), keeping its task serial; a door a hostile unit holds waits.</summary>
	result take_door(navigator& nav, const std::string& dest_map, const region_leg* leg, bot_time now, shared_reporter* report);

	std::string m_target;
	std::vector<tile_pos> m_goal_tiles;
	std::string m_enemy_town;
	std::string m_failure;
	bool m_door_started = false;
	std::uint32_t m_door_serial = 0;   // the navigator's task_serial of the door task started
	int m_failures = 0;
	int m_max_failures = 0;      // travel.max_route_failures, read at each update
	bot_time m_retry_ms = 0;     // travel.route_retry_ms, likewise
	int m_hazard_waits = 0;            // doors held by a hostile unit in a row (failed_by_hazard)
	bool m_route_noted = false;        // the "shared: route" thought was said this trip (HH-0708)
	bot_time m_retry_at_ms = 0;
};

} // namespace hb::bot_host
