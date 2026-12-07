// bot_routes.h: crossing maps: the chain of doors from the bot's map to another (map_teleport_locations), walked one door at a time.

#pragma once

#include "bot_navigator.h"
#include "bot_world_db.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>The maps to pass through from from to to: the first door's destination first, to last; empty when from is to; nullopt when
/// no chain of doors leads there.</summary>
/// <tags>routing, teleport, maps, dijkstra</tags>
/// <remarks>Each door costs one; a map with random monsters costs more to pass through (not to arrive in), so a bot that cannot fight
/// goes round one when it can. Maps whose level range shuts the bot out are never entered. A door whose destination is (-1,-1) lands
/// anywhere on its map, which is fine: the next door is planned from wherever the bot arrives. With enemy_town given (aresden or
/// elvine), no map of that town's location is entered on the way (HH-0669: dglv2 and middleland join both towns; a citizen is
/// recalled from the other town's maps).</remarks>
std::optional<std::vector<std::string>> find_map_route(const world_data& world, std::string_view from, std::string_view to, int level,
	std::string_view enemy_town = {});

/// <summary>What find_map_route charges for a route it returned: one a door, more for each map with random monsters passed through (not
/// the last).</summary>
/// <tags>routing, cost</tags>
int map_route_cost(const world_data& world, const std::vector<std::string>& route);

/// <summary>The other town of a character's location (aresden for an elvine citizen and so on); empty for a traveller.</summary>
/// <tags>routing, citizenship</tags>
std::string_view enemy_town_of(std::string_view location);

/// <summary>Takes one bot to another map, door after door, planning again from wherever each door (or a death) left it.</summary>
/// <tags>routing, teleport, navigator</tags>
class route_walker
{
public:
	enum class result : std::uint8_t
	{
		running,
		arrived,
		failed,   // failure() says why
	};

	/// <summary>Starts (or restarts) the trip to target_map, forgetting earlier failures; no map of enemy_town is entered on the way.</summary>
	void start(std::string target_map, std::string_view enemy_town = {});

	/// <summary>Runs the trip: the next door when the last one is through. A task the caller gave the navigator meanwhile (a hunt's walk
	/// out of a hostile unit's zone, HH-0695) ends uncounted, as does a door refused for a hostile unit (navigator::failed_by_hazard): the
	/// route waits and tries again, and only the terrain's failures count toward max_route_failures; a unit holding the door
	/// hazard.max_door_waits times in a row (navigator::max_door_waits) fails the trip.</summary>
	result update(navigator& nav, const world_data& world, int level, bot_time now);

	const std::string& target() const { return m_target; }
	const std::string& failure() const { return m_failure; }

private:
	/// <summary>Counts a failed door; failed once max_failures were counted.</summary>
	result count_failure(std::string why, bot_time now);

	std::string m_target;
	std::string m_enemy_town;
	std::string m_failure;
	bool m_door_started = false;
	std::uint32_t m_door_serial = 0;   // the navigator's task_serial of the door task started
	int m_failures = 0;
	int m_hazard_waits = 0;            // doors held by a hostile unit in a row (failed_by_hazard)
	bot_time m_retry_at_ms = 0;
};

} // namespace hb::bot_host
