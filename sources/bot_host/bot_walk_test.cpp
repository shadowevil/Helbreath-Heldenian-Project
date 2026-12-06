// bot_walk_test.cpp: the --walk-test script. Notes: bot_walk_test.h.

#include "bot_walk_test.h"
#include "bot_log_channels.h"
#include "log.h"
#include <format>
#include <set>

namespace hb::bot_host
{

walk_test::walk_test(bot_session& session, const navigation_world& world, std::optional<std::string> door_to, int walk_steps)
	: m_session(session)
	, m_world(world)
	, m_door_to(std::move(door_to))
	, m_walk_steps(walk_steps)
{
}

void walk_test::update()
{
	const navigator& nav = m_session.navigation();
	switch (m_phase)
	{
	case phase::waiting_for_game:
		if (m_session.current_state() == bot_session::state::in_game) start_door();
		break;
	case phase::door:
		if (nav.status() == task_status::done)
		{
			m_door_done = true;
			start_walk();
		}
		else if (nav.status() == task_status::failed)
		{
			end("the door task failed: " + nav.failure());
		}
		break;
	case phase::walk:
		if (nav.status() == task_status::done)
		{
			m_walk_done = true;
			end("walked through the door and on");
		}
		else if (nav.status() == task_status::failed)
		{
			end("the walk task failed: " + nav.failure());
		}
		break;
	case phase::logging_out:
		break;
	}
}

std::optional<std::string> walk_test::pick_door()
{
	const navigator& nav = m_session.navigation();
	const map_grid* grid = m_world.maps.get(nav.map_name());
	if (!grid) return std::nullopt;

	std::set<std::string> destinations;
	for (const auto& row : m_world.world.teleports_from(nav.map_name())) destinations.insert(row.dest_map);

	std::optional<std::string> best;
	std::size_t best_length = 0;
	for (const std::string& dest : destinations)
	{
		const map_info* info = m_world.world.find_map(dest);
		// A bot cannot fight back yet: no monster map, no level floor
		if (!info || info->level_limit > 0 || info->random_mobs || !m_world.maps.get(dest)) continue;
		auto tiles = m_world.world.door_tiles(nav.map_name(), dest);
		std::erase_if(tiles, [&](tile_pos tile) { return !grid->statically_reachable(nav.position(), tile); });
		if (tiles.empty()) continue;
		const auto path = m_world.finder.find(*grid, nav.position(), tiles, {});
		if (path && (!best || path->size() < best_length))
		{
			best = dest;
			best_length = path->size();
		}
	}
	return best;
}

void walk_test::start_door()
{
	navigator& nav = m_session.navigation();
	const std::optional<std::string> dest = m_door_to ? m_door_to : pick_door();
	if (!dest)
	{
		end("no usable door on " + nav.map_name());
		return;
	}
	hb::logger::log<hb::log_channel::sessions>("walk test: {} is on {} at ({},{}); going through the door to {}", m_session.account(),
		nav.map_name(), nav.position().x, nav.position().y, *dest);
	m_phase = phase::door;
	if (!nav.go_through_door(*dest, travel_pace::arrive)) end("the door task did not start: " + nav.failure());
}

void walk_test::start_walk()
{
	navigator& nav = m_session.navigation();
	const map_grid* grid = m_world.maps.get(nav.map_name());
	const tile_filter avoid = [&nav](int x, int y) { return nav.view().occupied(x, y); };
	const auto target = grid ? m_world.finder.tile_at_distance(*grid, nav.position(), m_walk_steps, avoid) : std::nullopt;
	if (!target)
	{
		end(std::format("no tile {} steps away on {}", m_walk_steps, nav.map_name()));
		return;
	}
	m_phase = phase::walk;
	if (!nav.walk_to(nav.map_name(), target->x, target->y, travel_pace::travel)) end("the walk task did not start: " + nav.failure());
}

void walk_test::end(const std::string& why)
{
	if (m_phase == phase::logging_out) return;
	m_phase = phase::logging_out;
	const motion_stats& moves = m_session.navigation().total_stats();
	const auto line = std::format("walk test {}: {}; steps sent {}, confirmed {}, refused {} ({}), teleports {}", passed() ? "passed" : "failed",
		why, moves.steps_sent, moves.steps_confirmed, moves.rejected_total(), moves.rejected_text(), moves.teleports);
	if (passed())
	{
		hb::logger::log<hb::log_channel::sessions>("{}", line);
	}
	else
	{
		hb::logger::warn<hb::log_channel::sessions>("{}", line);
	}
	m_session.request_logout();
}

} // namespace hb::bot_host
