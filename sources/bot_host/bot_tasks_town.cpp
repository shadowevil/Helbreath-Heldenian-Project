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

/// <summary>A few steps in off the door strip, towards the clerk, as a player walks up to the counter: a walk to a random standable tile
/// 2..reach steps away; false when none could start.</summary>
static bool start_walk_in(task_context& context, const std::string& map, int reach)
{
	navigator& nav = context.session.navigation();
	const map_grid* grid = context.world.maps.get(map);
	if (!grid) return false;
	const tile_pos from = nav.position();
	std::vector<tile_pos> tiles;
	for (int dy = -reach; dy <= reach; ++dy)
	{
		for (int dx = -reach; dx <= reach; ++dx)
		{
			const tile_pos tile{from.x + dx, from.y + dy};
			if (chebyshev(from, tile) >= 2 && standable(*grid, nav, from, tile)) tiles.push_back(tile);
		}
	}
	if (tiles.empty()) return false;
	const tile_pos tile = pick_one(context.random, tiles);
	return nav.walk_to(map, tile.x, tile.y, travel_pace::arrive);
}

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
	// Joined meanwhile, or made a Traveller exploit finder meanwhile (HH-0757)
	if (!wants_citizenship(session.level(), session.character().location) || context.brain.stays_traveller()) return task_result::finished;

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
	switch (m_route.update(nav, context.world.world, context.config.travel, context.session.level(), now, &context.brain.shared()))
	{
	case route_walker::result::running: return;
	case route_walker::result::failed:
		m_failure = std::format("cannot reach {}: {}", m_hall, m_route.failure());
		return;
	case route_walker::result::arrived: break;
	}

	if (start_walk_in(context, m_hall, walk_in_reach))
	{
		m_phase = phase::walk_in;
		return;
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

william_task::william_task(task_context& context, int teleport_id, std::string hall, std::string dest_map, int cost)
	: m_teleport_id(teleport_id)
	, m_hall(std::move(hall))
	, m_dest(std::move(dest_map))
	, m_cost(cost)
	, m_seen_deaths(context.session.deaths())
{
	m_hits.reset(context.session);
}

std::string_view william_task::phase_name() const
{
	switch (m_phase)
	{
	case phase::starting: return "starting";
	case phase::travel:   return "travel";
	case phase::walk_in:  return "walk in";
	case phase::menu:     return "menu";
	case phase::listed:   return "listed";
	case phase::bought:   return "bought";
	}
	return "unknown";
}

task_result william_task::fail(task_context& context, std::string why)
{
	m_failure = std::move(why);
	context.brain.note_william(false, m_dest, m_failure);
	return task_result::failed;
}

task_result william_task::update(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (session.dead()) return task_result::running;
	if (m_phase == phase::bought) return update_bought(context, now);   // paid or refused: the answer comes whatever else happens
	navigator& nav = session.navigation();
	if (nav.map_name() == m_dest) return task_result::finished;   // there already (a door, a recall)
	if (session.deaths() != m_seen_deaths || m_stop_requested)
	{
		if (nav.status() == task_status::running && !nav.busy()) nav.cancel();
		return nav.busy() ? task_result::running : task_result::finished;   // chosen again from wherever it is
	}
	switch (m_hits.update(context, name(), now))
	{
	case hit_answer::result::defending: return task_result::running;
	case hit_answer::result::done:
		m_phase = phase::starting;
		return task_result::running;
	case hit_answer::result::none: break;
	}

	switch (m_phase)
	{
	case phase::starting: begin(context); break;
	case phase::travel:   update_travel(context, now); break;
	case phase::walk_in:  update_walk_in(context, now); break;
	case phase::menu:     return update_menu(context, now);
	case phase::listed:   return update_listed(context, now);
	case phase::bought:   break;
	}
	return m_failure.empty() ? task_result::running : fail(context, m_failure);
}

void william_task::begin(task_context& context)
{
	bot_session& session = context.session;
	if (session.navigation().busy()) return;   // a step or door in flight: next tick
	hb::logger::log<hb::log_channel::brain>("{}: goes to {} for William's teleport to {} ({} gold)", session.account(), m_hall, m_dest, m_cost);
	m_route.start(m_hall, enemy_town_of(session.character().location));
	m_phase = phase::travel;
}

void william_task::update_walk_in(task_context& context, bot_time now)
{
	// Done or not, the bot is inside the hall
	if (context.session.navigation().status() != task_status::running) stand(context, now, 2000, 6000, phase::menu);
}

void william_task::update_travel(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	switch (m_route.update(nav, context.world.world, context.config.travel, context.session.level(), now, &context.brain.shared()))
	{
	case route_walker::result::running: return;
	case route_walker::result::failed:
		m_failure = std::format("cannot reach {}: {}", m_hall, m_route.failure());
		return;
	case route_walker::result::arrived: break;
	}
	if (start_walk_in(context, m_hall, walk_in_reach))
	{
		m_phase = phase::walk_in;
		return;
	}
	stand(context, now, 2000, 6000, phase::menu);
}

task_result william_task::update_menu(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	const bot_time answer_ms = static_cast<bot_time>(context.config.travel.william_answer_ms);
	if (!m_asked_ms)
	{
		if (!reached(now, m_until_ms) || session.navigation().busy()) return task_result::running;
		m_lists_before = session.character().teleport_lists;
		if (!session.request_teleport_list("William")) return fail(context, "the list request could not be sent");
		m_asked_ms = now;
		return task_result::running;
	}
	if (session.character().teleport_lists > m_lists_before)
	{
		const std::vector<int>& offers = session.character().teleport_offers;
		if (std::find(offers.begin(), offers.end(), m_teleport_id) == offers.end())
		{
			return fail(context, std::format("William's list ({} rows) does not offer teleport {}", offers.size(), m_teleport_id));
		}
		m_asked_ms.reset();
		stand(context, now, 1500, 5000, phase::listed);   // a player reads the list and the price
		return task_result::running;
	}
	if (reached(now, *m_asked_ms + answer_ms)) return fail(context, std::format("no teleport list in {} ms", answer_ms));
	return task_result::running;
}

task_result william_task::update_listed(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (!reached(now, m_until_ms) || session.navigation().busy()) return task_result::running;
	m_refused_before = session.character().charged_refused;
	if (!session.request_charged_teleport(m_teleport_id)) return fail(context, "the purchase could not be sent");
	m_asked_ms = now;
	m_phase = phase::bought;
	hb::logger::log<hb::log_channel::brain>("{}: buys William's teleport {} to {} for {} gold (carries {})", session.account(), m_teleport_id, m_dest,
		m_cost, session.character().gold());
	return task_result::running;
}

task_result william_task::update_bought(task_context& context, bot_time now)
{
	const bot_session& session = context.session;
	if (session.navigation().map_name() == m_dest)
	{
		hb::logger::log<hb::log_channel::brain>("{}: William took it to {} ({},{})", session.account(), m_dest, session.navigation().position().x,
			session.navigation().position().y);
		context.brain.note_william(true, m_dest, {});
		if (m_asked_ms) context.brain.shared().william_leg(m_hall, m_dest, static_cast<double>(now - *m_asked_ms) / 1000.0);   // from the purchase
		return task_result::finished;
	}
	if (session.character().charged_refused > m_refused_before)
	{
		return fail(context, std::format("William refused it (reason {})", session.character().charged_refusal));
	}
	const bot_time answer_ms = static_cast<bot_time>(context.config.travel.william_answer_ms);
	if (m_asked_ms && reached(now, *m_asked_ms + answer_ms)) return fail(context, std::format("no teleport in {} ms after paying", answer_ms));
	return task_result::running;
}

void william_task::stand(task_context& context, bot_time now, int low_ms, int high_ms, phase next)
{
	const double scale = std::clamp(context.brain.knowledge().traits().pause_scale, 0.1, 10.0);
	m_until_ms = now + static_cast<bot_time>(random_between(context.random, low_ms, high_ms) * scale);
	m_phase = next;
}

} // namespace hb::bot_host
