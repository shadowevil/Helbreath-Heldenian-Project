// bot_tasks.cpp: the wander and logout tasks. Notes: bot_tasks.h.

#include "bot_tasks.h"
#include "bot_brain.h"
#include "bot_clock.h"
#include "bot_log_channels.h"
#include "bot_survival.h"
#include "bot_tasks_hunt.h"
#include "bot_thoughts.h"
#include "log.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <format>
#include <iterator>
#include <limits>
#include <utility>

namespace hb::bot_host
{

constexpr int max_leg_failures = 6;               // wander legs in a row that could not start or failed
constexpr int tile_tries = 40;
constexpr int min_leg_tiles_for_stop = 8;         // a leg shorter than this never stops part way
constexpr int short_stop_min_seconds = 1;
constexpr int short_stop_max_seconds = 4;
constexpr int player_interest_range = 30;         // how far a player may be for a leg to go to them
constexpr int walk_off_reach = 6;                 // how far in from the door strip a settling bot looks for a tile
constexpr int min_logout_building_failures = 1;
constexpr double other_building_chance = 0.3;     // a leaving bot takes a building other than the nearest
constexpr double other_building_stretch = 1.5;    // ... when its path is at most this much longer (plus a few steps)
constexpr std::size_t other_building_slack = 10;

int chebyshev(tile_pos a, tile_pos b)
{
	return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

int random_between(std::mt19937& random, int low, int high)
{
	return std::uniform_int_distribution<int>(low, std::max(low, high))(random);
}

bool chance(std::mt19937& random, double probability)
{
	return std::uniform_real_distribution<double>(0.0, 1.0)(random) < probability;
}

/// <summary>Barracks are never a logout building (user, 2026-12-06), whatever bots.json lists.</summary>
static bool is_barracks(std::string_view map)
{
	return map.starts_with("arebrk") || map.starts_with("elvbrk");
}

bool standable(const map_grid& grid, const navigator& nav, tile_pos from, tile_pos tile)
{
	return grid.walkable(tile.x, tile.y) && !grid.teleport_tile(tile.x, tile.y) && !nav.view().occupied(tile.x, tile.y)
		&& !nav.goal_failed_recently(tile) && grid.statically_reachable(from, tile);
}

/// <summary>A random standable tile min_range..max_range from center and at least min_move from the bot; nullopt when none was found.</summary>
static std::optional<tile_pos> tile_around(task_context& context, const map_grid& grid, tile_pos from, tile_pos center, int min_range,
	int max_range, int min_move)
{
	const navigator& nav = context.session.navigation();
	for (int attempt = 0; attempt < tile_tries; ++attempt)
	{
		const tile_pos tile{center.x + random_between(context.random, -max_range, max_range),
			center.y + random_between(context.random, -max_range, max_range)};
		if (chebyshev(center, tile) >= min_range && chebyshev(from, tile) >= min_move && standable(grid, nav, from, tile)) return tile;
	}
	return std::nullopt;
}

std::vector<std::string> town_buildings(const bot_config& config, std::string_view town)
{
	std::vector<std::string> buildings;
	for (const auto& [name, list] : config.logout.town_buildings)
	{
		if (lowercase_map_name(name) != town) continue;
		for (const std::string& building : list)
		{
			std::string map = lowercase_map_name(building);
			if (!is_barracks(map)) buildings.push_back(std::move(map));
		}
	}
	return buildings;
}

std::unique_ptr<bot_task> choose_task(task_context& context, bool leaving)
{
	return context.brain.next_task(context, leaving);
}

bool monster_attacks_me(const bot_session& session, bot_time now, bot_time memory_ms)
{
	const navigator& nav = session.navigation();
	const auto npcs = nav.view().npcs();
	return std::any_of(npcs.begin(), npcs.end(),
		[&](const seen_entity* npc) { return hunt_task::attacks_me(*npc, nav.position(), now, memory_ms); });
}

bool npc_hits_me(const world_view& view, tile_pos self, bot_time now, bot_time memory_ms)
{
	const auto npcs = view.npcs();
	return std::any_of(npcs.begin(), npcs.end(),
		[&](const seen_entity* npc) { return hunt_task::attacks_me(*npc, self, now, memory_ms) || hit_me_lately(*npc, now, memory_ms); });
}

void hit_answer::reset(const bot_session& session)
{
	m_defence.reset();
	m_checked_hp = session.hp();
	m_seen_deaths = session.deaths();
}

hit_answer::result hit_answer::update(task_context& context, std::string_view task, bot_time now, const leg_bounds& walk_bounds, bool cornered)
{
	bot_session& session = context.session;
	if (session.deaths() != m_seen_deaths)
	{
		reset(session);   // restarted elsewhere: the attacker is gone, and HP is full again
		return result::none;
	}
	if (m_defence)
	{
		if (m_defence->update(context, now) == task_result::running) return result::defending;
		m_defence.reset();
		m_checked_hp = session.hp();
		return result::done;
	}
	const int hp = session.hp();
	const bool hit = hp < m_checked_hp;
	m_checked_hp = hp;
	// A cornered answer is not counted (HH-0712 part 2): with no leg to take, a spent count would stand it under the hits again
	if (!hit || (m_answers >= max_answers && !cornered) || !under_attack(session, context.data, now, context.config.escape.attacker_memory_ms))
	{
		return result::none;
	}

	navigator& nav = session.navigation();
	if (nav.status() == task_status::running) nav.cancel();
	if (!cornered) ++m_answers;
	hb::logger::log<hb::log_channel::sessions>("{}: hit during its {} task ({} HP); answers it before going on ({} of {})", session.account(), task,
		hp, m_answers, max_answers);
	m_defence = hunt_task::defend(context, walk_bounds, cornered);
	m_cornered = cornered;
	return result::defending;
}

wander_task::wander_task(task_context& context, std::optional<bot_time> duration_ms)
{
	if (duration_ms)
	{
		m_duration_ms = *duration_ms;
		return;
	}
	const wander_settings& wander = context.config.wander;
	const int low = std::clamp(wander.min_minutes, 0, 24 * 60) * 60;
	const int high = std::clamp(wander.max_minutes, 0, 24 * 60) * 60;
	m_duration_ms = static_cast<bot_time>(random_between(context.random, low, high)) * 1000;
}

std::string_view wander_task::phase_name() const
{
	switch (m_phase)
	{
	case phase::starting: return "starting";
	case phase::travel:   return "travel";
	case phase::pause:    return "pause";
	case phase::leg:      return "leg";
	}
	return "unknown";
}

task_result wander_task::update(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (session.dead()) return task_result::running;
	if (m_phase == phase::starting)
	{
		m_end_ms = now + m_duration_ms;
		m_seen_deaths = session.deaths();
		m_hits.reset(session);
		m_route.start(context.home_town);
		m_phase = phase::travel;
		hb::logger::log<hb::log_channel::sessions>("{}: wander in {} for {} s", session.account(), context.home_town, m_duration_ms / 1000);
	}
	if (session.deaths() != m_seen_deaths)
	{
		// Restarted somewhere else: go home again
		m_seen_deaths = session.deaths();
		travel_home(context.home_town);
	}
	switch (m_hits.update(context, name(), now))
	{
	case hit_answer::result::defending: return task_result::running;
	case hit_answer::result::done:
		travel_home(context.home_town);   // walk on from wherever the defence left it
		return task_result::running;
	case hit_answer::result::none: break;
	}
	if (m_leg_failures > max_leg_failures)
	{
		m_failure = std::format("{} wander legs in a row failed", m_leg_failures);
		return task_result::failed;
	}

	switch (m_phase)
	{
	case phase::travel: return update_travel(context, now);
	case phase::pause:  return update_pause(context, now);
	case phase::leg:    return update_leg(context, now);
	case phase::starting: break;
	}
	return task_result::running;
}

void wander_task::travel_home(const std::string& town)
{
	m_resume.reset();
	m_stop_at_ms.reset();
	m_route.start(town);
	m_phase = phase::travel;
}

task_result wander_task::update_travel(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (m_stop_requested && nav.status() != task_status::running && !nav.busy()) return task_result::finished;
	switch (m_route.update(nav, context.world.world, context.config.travel, context.session.level(), now, &context.brain.shared()))
	{
	case route_walker::result::running: return task_result::running;
	case route_walker::result::failed:
		m_failure = std::format("cannot reach {}: {}", context.home_town, m_route.failure());
		return task_result::failed;
	case route_walker::result::arrived: break;
	}
	pause(context, now);
	return task_result::running;
}

task_result wander_task::update_pause(task_context& context, bot_time now)
{
	if (m_stop_requested || reached(now, m_end_ms)) return task_result::finished;
	if (reached(now, m_pause_until_ms)) start_leg(context, now);
	return task_result::running;
}

task_result wander_task::update_leg(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running)
	{
		if (m_stop_at_ms && reached(now, *m_stop_at_ms))
		{
			// A player stops part way now and then (a look round, a word in chat), then carries on to where they were going
			m_stop_at_ms.reset();
			nav.cancel();
			pause(context, now, true);
		}
		return task_result::running;
	}
	m_stop_at_ms.reset();
	m_resume.reset();
	m_leg_failures = nav.status() == task_status::failed ? m_leg_failures + 1 : 0;
	if (nav.map_name() != context.home_town)
	{
		m_route.start(context.home_town);
		m_phase = phase::travel;
		return task_result::running;
	}
	if (m_stop_requested || reached(now, m_end_ms))
	{
		hb::logger::log<hb::log_channel::sessions>("{}: wander over after {} legs", context.session.account(), m_legs);
		return task_result::finished;
	}
	pause(context, now);
	return task_result::running;
}

void wander_task::pause(task_context& context, bot_time now, bool short_stop)
{
	const wander_settings& wander = context.config.wander;
	int seconds = 0;
	if (short_stop)
	{
		seconds = random_between(context.random, short_stop_min_seconds, short_stop_max_seconds);
	}
	else if (chance(context.random, wander.long_pause_chance))
	{
		seconds = random_between(context.random, std::max(wander.pause_max_seconds, 0), wander.long_pause_max_seconds);
	}
	else
	{
		seconds = random_between(context.random, std::max(wander.pause_min_seconds, 0), wander.pause_max_seconds);
	}
	// Whole seconds plus a random fraction, so no two bots keep step
	m_pause_until_ms = now + static_cast<bot_time>(seconds) * 1000 + static_cast<bot_time>(random_between(context.random, 0, 999));
	m_phase = phase::pause;
}

void wander_task::start_leg(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	const std::optional<tile_pos> tile = m_resume ? m_resume : pick_leg_tile(context);
	if (!tile || !nav.walk_to(context.home_town, tile->x, tile->y, travel_pace::stroll))
	{
		m_resume.reset();
		++m_leg_failures;
		pause(context, now);
		return;
	}
	m_resume = tile;
	const int length = chebyshev(nav.position(), *tile);
	if (length >= min_leg_tiles_for_stop && chance(context.random, context.config.wander.stop_chance))
	{
		// Somewhere along the way: after 2 s at the soonest, before about two thirds of the walk
		const int walk_ms = length * 600;
		m_stop_at_ms = now + static_cast<bot_time>(random_between(context.random, 2000, walk_ms * 2 / 3));
	}
	++m_legs;
	m_phase = phase::leg;
}

std::optional<tile_pos> wander_task::pick_leg_tile(task_context& context) const
{
	const navigator& nav = context.session.navigation();
	const map_grid* grid = context.world.maps.get(context.home_town);
	if (!grid || nav.map_name() != context.home_town) return std::nullopt;
	const tile_pos from = nav.position();

	const wander_settings& wander = context.config.wander;
	const std::array<int, 3> weights{std::max(wander.building_weight, 0), std::max(wander.player_weight, 0), std::max(wander.random_weight, 0)};
	std::optional<tile_pos> tile;
	if (weights[0] + weights[1] + weights[2] > 0)
	{
		switch (std::discrete_distribution<int>(weights.begin(), weights.end())(context.random))
		{
		case 0: tile = tile_near_building(context, *grid, from); break;
		case 1: tile = tile_near_player(context, *grid, from); break;
		default: break;
		}
	}
	return tile ? tile : random_tile(context, *grid, from);
}

std::optional<tile_pos> wander_task::tile_near_building(task_context& context, const map_grid& grid, tile_pos from) const
{
	// Shops, the bank, the city hall: where players in town go; only those within two long legs, so a leaving bot is never far off
	const int reach = 2 * std::max(context.config.wander.leg_max_tiles, 1);
	std::vector<tile_pos> doors;
	for (const std::string& building : town_buildings(context.config, context.home_town))
	{
		for (const tile_pos tile : context.world.world.door_tiles(context.home_town, building))
		{
			if (chebyshev(from, tile) <= reach) doors.push_back(tile);
		}
	}
	if (doors.empty()) return std::nullopt;
	return tile_around(context, grid, from, pick_one(context.random, doors), 2, 5, 3);
}

std::optional<tile_pos> wander_task::tile_near_player(task_context& context, const map_grid& grid, tile_pos from) const
{
	auto players = context.session.navigation().view().player_tiles();
	std::erase_if(players, [from](tile_pos tile) { return chebyshev(from, tile) > player_interest_range || chebyshev(from, tile) < 3; });
	if (players.empty()) return std::nullopt;
	return tile_around(context, grid, from, pick_one(context.random, players), 1, 3, 2);
}

std::optional<tile_pos> wander_task::random_tile(task_context& context, const map_grid& grid, tile_pos from) const
{
	const wander_settings& wander = context.config.wander;
	const int low = std::max(wander.leg_min_tiles, 1);
	const int high = std::max(wander.leg_max_tiles, low);
	return tile_around(context, grid, from, from, low, random_between(context.random, low, high), low);
}

logout_task::logout_task(task_context& context)
	: m_listed(town_buildings(context.config, context.home_town))
	, m_seen_deaths(context.session.deaths())
	, m_checked_hp(context.session.hp())
	, m_attacker_memory_ms(context.config.escape.attacker_memory_ms)
	, m_closing_buffer(context.config.hazard.closing_buffer_tiles)
{
}

bool logout_task::leaves_hazard(const bot_session& session) const
{
	const navigator& nav = session.navigation();
	return m_hit_answers < max_hit_answers && pressing_hazard(nav.hazards(), nav.position(), m_closing_buffer);
}

std::string_view logout_task::phase_name() const
{
	switch (m_phase)
	{
	case phase::starting:    return "starting";
	case phase::travel:      return "travel";
	case phase::door:        return "door";
	case phase::walk_off:    return "walk off";
	case phase::poison_wait: return "poison wait";
	case phase::logging_out: return "logging out";
	}
	return "unknown";
}

task_result logout_task::update(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (session.current_state() != bot_session::state::in_game || session.dead()) return task_result::running;
	if (session.deaths() != m_seen_deaths) m_defence.reset();   // restarted elsewhere: begin() below starts over from there
	if (m_defence)
	{
		if (m_defence->update(context, now) == task_result::running) return task_result::running;
		m_defence.reset();
		m_checked_hp = session.hp();
		begin(context, now);   // from wherever the defence left it
		return task_result::running;
	}
	if (m_phase == phase::starting || session.deaths() != m_seen_deaths)
	{
		m_checked_hp = session.hp();
		begin(context, now);
		return task_result::running;
	}
	// Hit on the way, or during the wait (the population handed it back), by an NPC next to it or shooting from range
	// (HH-0694): answer it rather than stand there taking hits (poison spends no answer)
	if (hit_since_check(context) && answers_hit(session, now))
	{
		answer_hit(context);
		return task_result::running;
	}
	const int timeout_s = std::clamp(context.config.logout.task_timeout_seconds, 30, 86400);
	if (m_phase != phase::logging_out && m_started_ms && reached(now, *m_started_ms + static_cast<bot_time>(timeout_s) * 1000))
	{
		fall_back(context, std::format("not settled in a building within {} s", timeout_s));
		return task_result::running;
	}

	switch (m_phase)
	{
	case phase::travel:      update_travel(context, now); break;
	case phase::door:        update_door(context, now); break;
	case phase::walk_off:    update_walk_off(context); break;
	case phase::poison_wait:
		if (!session.character().poisoned) settle(context);
		break;
	case phase::logging_out:
		// In game again without a death: handed back for a hit (HP may have come back since), else the logout did not take
		if (answers_hit(session, now)) answer_hit(context);
		else begin(context, now);
		break;
	case phase::starting:    break;
	}
	return task_result::running;
}

void logout_task::begin(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	m_phase = phase::starting;
	if (nav.busy()) return;   // a step or teleport still in flight: try again next tick
	if (context.session.deaths() != m_seen_deaths || !m_started_ms) m_started_ms = now;   // a death restarts the clock
	m_seen_deaths = context.session.deaths();

	const std::string& map = nav.map_name();
	if (std::find(m_listed.begin(), m_listed.end(), map) != m_listed.end())
	{
		m_target = map;
		start_walk_off(context);
		return;
	}
	if (!buildings_on(context, map).empty())
	{
		choose_building(context, now);
		return;
	}
	const auto parent = nearest_parent_map(context);
	if (!parent)
	{
		fall_back(context, std::format("no route from {} to a listed building of {}", map, context.home_town));
		return;
	}
	m_route.start(*parent);
	m_phase = phase::travel;
}

std::vector<std::string> logout_task::buildings_on(task_context& context, const std::string& map) const
{
	std::vector<std::string> buildings;
	for (const std::string& building : m_listed)
	{
		if (!m_struck.contains(building) && !context.world.world.door_tiles(map, building).empty()) buildings.push_back(building);
	}
	return buildings;
}

std::optional<std::string> logout_task::nearest_parent_map(task_context& context) const
{
	// The buildings' doors are in the town and on the maps next to it (its farm)
	std::vector<std::string> candidates{context.home_town};
	for (const auto& row : context.world.world.teleports_from(context.home_town))
	{
		if (std::find(candidates.begin(), candidates.end(), row.dest_map) == candidates.end()) candidates.push_back(row.dest_map);
	}

	const navigator& nav = context.session.navigation();
	std::optional<std::string> best;
	std::size_t best_doors = 0;
	for (const std::string& candidate : candidates)
	{
		if (buildings_on(context, candidate).empty()) continue;
		const auto route = find_map_route(context.world.world, context.config.travel, nav.map_name(), candidate, std::max(context.session.level(), 1));
		if (route && (!best || route->size() < best_doors))
		{
			best = candidate;
			best_doors = route->size();
		}
	}
	return best;
}

void logout_task::update_travel(task_context& context, bot_time now)
{
	switch (m_route.update(context.session.navigation(), context.world.world, context.config.travel, context.session.level(), now,
		&context.brain.shared()))
	{
	case route_walker::result::running: return;
	case route_walker::result::failed:
		fall_back(context, std::format("cannot reach {}: {}", m_route.target(), m_route.failure()));
		return;
	case route_walker::result::arrived:
		choose_building(context, now);
		return;
	}
}

void logout_task::choose_building(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	const std::string map = nav.map_name();
	const map_grid* grid = context.world.maps.get(map);
	if (!grid)
	{
		fall_back(context, std::format("no tile map for {}", map));
		return;
	}

	const tile_pos from = nav.position();
	std::vector<std::pair<std::size_t, std::string>> reachable;   // path length, building
	for (const std::string& building : buildings_on(context, map))
	{
		auto doors = context.world.world.door_tiles(map, building);
		std::erase_if(doors, [&](tile_pos tile) { return !grid->walkable(tile.x, tile.y) || !grid->statically_reachable(from, tile); });
		if (doors.empty()) continue;
		if (const auto path = context.world.finder.find(*grid, from, doors, {})) reachable.emplace_back(path->size(), building);
	}
	if (reachable.empty())
	{
		fall_back(context, std::format("no listed building can be walked to from {} ({},{}){}", map, from.x, from.y,
			m_struck.empty() ? "" : std::format(" ({} struck off)", m_struck.size())));
		return;
	}

	// The nearest, but now and then another not much farther: players do not all take the same door
	std::sort(reachable.begin(), reachable.end());
	auto choice = reachable.front();
	std::vector<std::pair<std::size_t, std::string>> others;
	const auto limit = static_cast<std::size_t>(static_cast<double>(choice.first) * other_building_stretch) + other_building_slack;
	std::copy_if(reachable.begin() + 1, reachable.end(), std::back_inserter(others), [limit](const auto& entry) { return entry.first <= limit; });
	if (!others.empty() && chance(context.random, other_building_chance)) choice = pick_one(context.random, others);

	m_target = choice.second;
	hb::logger::log<hb::log_channel::sessions>("{}: leaving through {} ({} steps away)", context.session.account(), m_target, choice.first);
	if (!nav.go_through_door(m_target, travel_pace::arrive))
	{
		building_failed(context, now, nav.failure());
		return;
	}
	m_phase = phase::door;
}

void logout_task::update_door(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running) return;
	if (nav.status() == task_status::done && nav.map_name() == m_target)
	{
		start_walk_off(context);
		return;
	}
	building_failed(context, now, nav.status() == task_status::failed ? nav.failure() : std::format("arrived on {}", nav.map_name()));
}

void logout_task::building_failed(task_context& context, bot_time now, const std::string& why)
{
	m_struck.insert(m_target);
	++m_failures;
	hb::logger::warn<hb::log_channel::sessions>("{}: could not get into {} ({}); failure {}", context.session.account(), m_target, why,
		m_failures);
	if (m_failures >= std::max(context.config.logout.max_building_failures, min_logout_building_failures))
	{
		fall_back(context, std::format("{} buildings failed, the last {} ({})", m_failures, m_target, why));
		return;
	}
	begin(context, now);
}

void logout_task::start_walk_off(task_context& context)
{
	navigator& nav = context.session.navigation();
	const std::string& map = nav.map_name();
	const map_grid* grid = context.world.maps.get(map);
	const tile_pos from = nav.position();
	if (!grid)
	{
		settle(context);
		return;
	}

	std::vector<tile_pos> exits;
	for (const auto& row : context.world.world.teleports_from(map)) exits.push_back(row.src);
	const auto clearance = [&exits](tile_pos tile)
	{
		int nearest = std::numeric_limits<int>::max();
		for (const tile_pos exit : exits) nearest = std::min(nearest, chebyshev(tile, exit));
		return nearest;
	};

	// Buildings are small: ask for 3 tiles clear of every exit, then 2; a bot that finds neither stays where it is (still inside)
	for (const int wanted : {3, 2})
	{
		if (clearance(from) >= wanted) break;   // already clear of the door strip
		std::vector<tile_pos> candidates;
		for (int dy = -walk_off_reach; dy <= walk_off_reach; ++dy)
		{
			for (int dx = -walk_off_reach; dx <= walk_off_reach; ++dx)
			{
				const tile_pos tile{from.x + dx, from.y + dy};
				if (clearance(tile) >= wanted && standable(*grid, nav, from, tile)) candidates.push_back(tile);
			}
		}
		if (candidates.empty()) continue;
		const tile_pos tile = pick_one(context.random, candidates);
		if (nav.walk_to(map, tile.x, tile.y, travel_pace::stroll))
		{
			m_phase = phase::walk_off;
			return;
		}
	}
	settle(context);
}

void logout_task::update_walk_off(task_context& context)
{
	// Done or not, the bot is inside the building
	if (context.session.navigation().status() != task_status::running) settle(context);
}

bool logout_task::step_out_first(task_context& context)
{
	const navigator& nav = context.session.navigation();
	if (m_hit_answers >= max_hit_answers || !pressing_hazard(nav.hazards(), nav.position(), context.config.hazard.closing_buffer_tiles)) return false;
	++m_hit_answers;   // the hits' budget: a bot that cannot get out logs out where it stands in the end
	hb::logger::log<hb::log_channel::sessions>("{}: a hostile unit's zone at ({},{}); steps out of it before logging out ({} of {})",
		context.session.account(), nav.position().x, nav.position().y, m_hit_answers, max_hit_answers);
	m_defence = hunt_task::defend(context);   // walks it out (HH-0695); the logout starts over from where it ends
	return true;
}

void logout_task::settle(task_context& context)
{
	const navigator& nav = context.session.navigation();
	if (step_out_first(context)) return;
	if (context.session.character().poisoned)
	{
		if (m_phase != phase::poison_wait)
		{
			hb::logger::log<hb::log_channel::sessions>("{}: inside {} at ({},{}), poisoned: waits for it to pass before logging out",
				context.session.account(), nav.map_name(), nav.position().x, nav.position().y);
		}
		m_phase = phase::poison_wait;
		return;
	}
	hb::logger::log<hb::log_channel::sessions>("{}: inside {} at ({},{}), standing to log out", context.session.account(), nav.map_name(),
		nav.position().x, nav.position().y);
	context.session.request_logout();
	m_phase = phase::logging_out;
}

void logout_task::fall_back(task_context& context, const std::string& why)
{
	if (step_out_first(context)) return;
	const navigator& nav = context.session.navigation();
	report_candidate(context.session.account(), "logout_outside", std::format("could not log out in a building of {} ({}); logging out on {} ({},{})",
		context.home_town, why, nav.map_name(), nav.position().x, nav.position().y), "is a listed building unreachable from here",
		hb::log_channel::sessions);
	context.session.request_logout();
	m_phase = phase::logging_out;
}

bool logout_task::hit_since_check(const task_context& context)
{
	const int hp = context.session.hp();
	const bool hit = hp < m_checked_hp;
	m_checked_hp = hp;
	return hit;
}

void logout_task::answer_hit(task_context& context)
{
	navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running) nav.cancel();
	++m_hit_answers;
	hb::logger::log<hb::log_channel::sessions>("{}: hit while leaving ({} HP, {}); answers it before going on ({} of {})",
		context.session.account(), context.session.hp(), phase_name(), m_hit_answers, max_hit_answers);
	m_defence = hunt_task::defend(context);
}

} // namespace hb::bot_host
