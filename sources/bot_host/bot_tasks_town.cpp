// bot_tasks_town.cpp: the city hall visit. Notes: bot_tasks_town.h.

#include "bot_tasks_town.h"
#include "bot_brain.h"
#include "bot_log_channels.h"
#include "bot_planner.h"
#include "log.h"
#include <algorithm>
#include <format>
#include <vector>

namespace hb::bot_host
{

civil_right_task::civil_right_task(task_context& context)
	: m_hall(cityhall_of(context.home_town))
	, m_seen_deaths(context.session.deaths())
{
	m_hits.reset(context.session);
}

std::string_view civil_right_task::phase_name() const
{
	switch (m_phase)
	{
	case phase::starting: return "starting";
	case phase::travel:   return "travel";
	case phase::walk_in:  return "walk in";
	case phase::reading:  return "reading";
	case phase::waiting:  return "waiting";
	case phase::after:    return "after";
	}
	return "unknown";
}

task_result civil_right_task::update(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (session.dead()) return task_result::running;
	if (m_phase == phase::waiting) return update_waiting(context, now);   // the answer comes whatever else happens
	if (m_phase == phase::after) return reached(now, m_until_ms) || m_stop_requested ? task_result::finished : task_result::running;
	switch (m_hits.update(context, name(), now))
	{
	case hit_answer::result::defending: return task_result::running;
	case hit_answer::result::done:
		m_phase = phase::starting;   // the trip again from wherever the defence left it
		return task_result::running;
	case hit_answer::result::none: break;
	}
	navigator& nav = session.navigation();
	if (m_stop_requested && !nav.busy())
	{
		if (nav.status() == task_status::running) nav.cancel();
		return task_result::finished;
	}
	if (session.deaths() != m_seen_deaths)
	{
		// Restarted somewhere else (a traveller on default): walk back
		m_seen_deaths = session.deaths();
		m_phase = phase::starting;
	}
	if (!wants_citizenship(session.level(), session.character().location)) return task_result::finished;   // joined meanwhile

	switch (m_phase)
	{
	case phase::starting: begin(context); break;
	case phase::travel:   update_travel(context, now); break;
	case phase::walk_in:  update_walk_in(context, now); break;
	case phase::reading:  update_reading(context, now); break;
	case phase::waiting:
	case phase::after:    break;
	}
	if (m_failure.empty()) return task_result::running;
	context.brain.note_citizenship_trip_failed(m_failure);
	return task_result::failed;
}

void civil_right_task::begin(task_context& context)
{
	if (m_hall.empty())
	{
		m_failure = std::format("no city hall for home town {}", context.home_town);
		return;
	}
	if (context.session.navigation().busy()) return;   // a step or door in flight: next tick
	hb::logger::log<hb::log_channel::brain>("{}: goes to {} to join {} (level {})", context.session.account(), m_hall, context.home_town,
		context.session.level());
	m_route.start(m_hall);
	m_phase = phase::travel;
}

void civil_right_task::update_travel(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	switch (m_route.update(nav, context.world.world, context.session.level(), now))
	{
	case route_walker::result::running: return;
	case route_walker::result::failed:
		m_failure = std::format("cannot reach {}: {}", m_hall, m_route.failure());
		return;
	case route_walker::result::arrived: break;
	}

	// A few steps in off the door strip, towards the clerk, as a player walks up to the counter
	const map_grid* grid = context.world.maps.get(m_hall);
	const tile_pos from = nav.position();
	if (grid)
	{
		std::vector<tile_pos> tiles;
		for (int dy = -walk_in_reach; dy <= walk_in_reach; ++dy)
		{
			for (int dx = -walk_in_reach; dx <= walk_in_reach; ++dx)
			{
				const tile_pos tile{from.x + dx, from.y + dy};
				if (chebyshev(from, tile) >= 2 && standable(*grid, nav, from, tile)) tiles.push_back(tile);
			}
		}
		if (!tiles.empty())
		{
			const tile_pos tile = pick_one(context.random, tiles);
			if (nav.walk_to(m_hall, tile.x, tile.y, travel_pace::arrive))
			{
				m_phase = phase::walk_in;
				return;
			}
		}
	}
	stand(context, now, 2, 6, phase::reading);
}

void civil_right_task::update_walk_in(task_context& context, bot_time now)
{
	// Done or not, the bot is inside the hall
	if (context.session.navigation().status() == task_status::running) return;
	stand(context, now, 2, 6, phase::reading);
}

void civil_right_task::update_reading(task_context& context, bot_time now)
{
	if (!reached(now, m_until_ms)) return;
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	if (nav.busy()) return;
	const std::string& map = nav.map_name();
	const std::string_view refusal = citizenship_refusal(session.level(), session.character().location, map,
		context.data.world().find_map(map), context.home_town);
	if (!refusal.empty())
	{
		// The model says no at the last moment (moved, or the map is not what it should be): never ask
		m_failure = std::format("not asking for citizenship on {}: {}", map, refusal);
		return;
	}
	if (!session.request_civil_right())
	{
		m_failure = "the request could not be sent";
		return;
	}
	m_refused_before = session.character().civil_refused;
	m_sent_ms = now;
	m_phase = phase::waiting;
	hb::logger::log<hb::log_channel::brain>("{}: asks for citizenship of {} in {} at level {}", session.account(), context.home_town, map,
		session.level());
}

task_result civil_right_task::update_waiting(task_context& context, bot_time now)
{
	const bot_character& character = context.session.character();
	// The refusal first: its body carries the location too, a town when the character was a citizen already
	if (character.civil_refused > m_refused_before)
	{
		context.brain.note_citizenship_refused(context, "the server refused it");
		return task_result::finished;
	}
	// A location that is no town is reported once by the brain (record_citizenship), which runs before the task each tick
	if (character.location != "NONE")
	{
		m_phase = phase::after;
		m_until_ms = now + static_cast<bot_time>(random_between(context.random, 1000, 4000));
		return task_result::running;
	}
	if (m_sent_ms && reached(now, *m_sent_ms + answer_timeout_ms))
	{
		context.brain.note_citizenship_refused(context, std::format("no answer in {} s", answer_timeout_ms / 1000));
		return task_result::finished;
	}
	return task_result::running;
}

void civil_right_task::stand(task_context& context, bot_time now, int low_s, int high_s, phase next)
{
	const double scale = std::clamp(context.brain.knowledge().traits().pause_scale, 0.1, 10.0);
	const int seconds = random_between(context.random, low_s, high_s);
	// Whole seconds stretched by the trait, plus a random fraction, so no two bots keep step
	m_until_ms = now + static_cast<bot_time>(seconds * 1000 * scale) + static_cast<bot_time>(random_between(context.random, 0, 999));
	m_phase = next;
}

} // namespace hb::bot_host
