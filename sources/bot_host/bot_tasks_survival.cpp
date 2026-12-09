// bot_tasks_survival.cpp: the escape and rest task. Notes: bot_tasks_survival.h.

#include "bot_tasks_survival.h"
#include "bot_brain.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_survival.h"
#include "bot_tasks_hunt.h"
#include "bot_thoughts.h"
#include "log.h"
#include <algorithm>
#include <format>
#include <functional>
#include <utility>

namespace hb::bot_host
{

constexpr int flee_slack = 3;               // a flight leg looks this far past the distance it wants
constexpr std::size_t walk_tries = 5;
constexpr int shuffle_min_s = 40;           // a resting player shifts a step now and then
constexpr int shuffle_max_s = 120;
constexpr double shuffle_chance = 0.35;

survival_task::survival_task(task_context& context, mode kind, std::string reason)
	: m_mode(kind)
	, m_reason(std::move(reason))
	, m_seen_deaths(context.session.deaths())
{
}

std::string_view survival_task::phase_name() const
{
	switch (m_phase)
	{
	case phase::starting:  return "starting";
	case phase::flee:      return "flee";
	case phase::break_out: return "break out";
	case phase::recall:    return "recall";
	case phase::haven:     return "haven";
	case phase::door:      return "door";
	case phase::settle:    return "settle";
	case phase::rest:      return "rest";
	case phase::done:      return "done";
	}
	return "unknown";
}

task_result survival_task::update(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (session.current_state() != bot_session::state::in_game) return task_result::running;
	if (session.deaths() != m_seen_deaths)
	{
		if (m_mode == mode::escape)
		{
			ask(session.account(), "escape_died", [&]
			{
				return std::format("Died during its escape on {} after {:.0f} s and {} flight legs ({} walked){}{} (it fled at: {}; {}): should it have "
					"fled sooner, drunk, cured the poison, recalled or fought back?", session.navigation().map_name(), (now - m_started_ms) / 1000.0,
					m_flee_legs, m_legs_walked, m_recall_tries > 0 ? std::format(", {} recall tries", m_recall_tries) : std::string(),
					m_break_outs > 0 ? std::format(", boxed in {} times ({} break-out swings)", m_break_outs, m_break_swings) : std::string(), m_reason,
					escape_death_cause(m_last_view, m_last_attacked));
			});
		}
		finish(context, now, "it died (the restart heals)");
		return task_result::finished;
	}
	if (session.dead()) return task_result::running;
	if (m_mode == mode::escape && reached(now, m_next_view_ms))
	{
		m_next_view_ms = now + 1000;
		m_last_view = context.brain.view_of(session, false);
		m_last_attacked = under_attack(session, context.data, now, context.config.escape.attacker_memory_ms);
	}
	if (m_phase == phase::starting) begin(context, now);
	track_hits(context, now);
	if (m_caster.active())
	{
		update_cast(context, now);
		if (m_caster.holding()) return task_result::running;   // still to its release
	}
	if (m_stop_requested && (m_mode == mode::rest || (m_mode == mode::escape && !running_away())))
	{
		finish(context, now, "stopped");
		return task_result::finished;
	}
	switch (m_phase)
	{
	case phase::flee:      update_flee(context, now); break;
	case phase::break_out: update_break_out(context, now); break;
	case phase::recall:    update_recall(context, now); break;
	case phase::haven:     update_haven(context, now); break;
	case phase::door:      update_door(context, now); break;
	case phase::settle:    update_settle(context, now); break;
	case phase::rest:      update_rest(context, now); break;
	case phase::starting:
	case phase::done:      break;
	}
	return m_phase == phase::done ? task_result::finished : task_result::running;
}

void survival_task::begin(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	const bot_character& character = session.character();
	m_started_ms = now;
	m_checked_hp = session.hp();
	m_zones = danger_zones(context.data, {session.navigation().map_name()}, character.level, character.max_hp);
	m_hits.reset(session);
	think(thought_kind::escape, session.account(), std::format("{} on {} ({},{}) at {}/{} HP{}: {}", m_mode == mode::escape ? "escapes"
		: m_mode == mode::logout_rest ? "rests before logging out" : "rests", session.navigation().map_name(), session.navigation().position().x,
		session.navigation().position().y, session.hp(), character.max_hp, character.poisoned ? ", poisoned" : "", m_reason));
	if (m_mode == mode::escape)
	{
		m_last_hit_ms = now;   // it was attacked just now: the recall waits from here at least
		m_last_damage_ms = now;
		m_recall_wait_ms = recall_wait(context);
		m_escape_start = session.navigation().position();
		m_threat_map = session.navigation().map_name();
		// A leg may not start yet (the cancelled walk's step in flight): update_flee retries while it is pressed
		if (!flee_leg(context, now)) m_phase = phase::flee;
		return;
	}
	settle(context, now);
}

void survival_task::track_hits(const task_context& context, bot_time now)
{
	const int hp = context.session.hp();
	// An attack restarts the server's recall lock; a poison tick does not (it names no NPC swinging at the bot)
	if (hp < m_checked_hp && (!context.session.character().poisoned || under_attack(context.session, context.data, now, context.config.escape.attacker_memory_ms)))
	{
		m_last_hit_ms = now;
		m_last_damage_ms = now;
	}
	m_checked_hp = hp;
}

bool survival_task::hit_lately(bot_time now) const
{
	return m_last_damage_ms && !reached(now, *m_last_damage_ms + hit_memory_ms);
}

bot_time survival_task::recall_wait(task_context& context) const
{
	return static_cast<bot_time>(context.config.escape.recall_lock_ms) + random_between(context.random, 0, context.config.magic.recall_jitter_max_ms);
}

bool survival_task::recall_due(const task_context& context, bot_time now, bool scroll) const
{
	if (!m_last_hit_ms || !reached(now, *m_last_hit_ms + m_recall_wait_ms)) return false;
	return !scroll || !context.brain.survival().recall_locked(now);
}

std::optional<tile_pos> survival_task::nearest_monster(const task_context& context, int reach) const
{
	const navigator& nav = context.session.navigation();
	std::optional<tile_pos> nearest;
	int best = reach + 1;
	for (const seen_entity* npc : nav.view().npcs())
	{
		const npc_info* info = context.data.npc(npc->config_id);
		if (!info || !is_prey(*info)) continue;
		const int distance = chebyshev(npc->tile, nav.position());
		if (distance < best)
		{
			best = distance;
			nearest = npc->tile;
		}
	}
	return nearest;
}

bool survival_task::walk_away(task_context& context, tile_pos away_from, int min_from, const leg_bounds& bounds, bool flight)
{
	navigator& nav = context.session.navigation();
	const map_grid* grid = context.world.maps.get(nav.map_name());
	if (!grid || nav.busy()) return false;
	const tile_pos from = nav.position();
	const std::string map = nav.map_name();
	const std::vector<leg_shun> shun = shunned_monsters(context);
	// Each tier's passes (flight_leg_passes): a full leg clear of the monsters it would meet on the way (HH-0738), then any way off
	const auto walk_one = [&](const std::function<bool(tile_pos)>& usable, const std::vector<leg_shun>& shunned)
	{
		for (auto& tiles : flight_leg_passes(from, away_from, min_from, min_from + flee_slack, usable, shunned))
		{
			std::shuffle(tiles.begin(), tiles.end(), context.random);
			for (std::size_t i = 0; i < std::min(tiles.size(), walk_tries); ++i)
			{
				if (nav.walk_to(map, tiles[i].x, tiles[i].y, travel_pace::flee)) return true;
			}
		}
		return false;
	};
	if (walk_one([&](tile_pos tile) { return bounds.keeps(from, tile) && !in_danger(m_zones, map, tile) && standable(*grid, nav, from, tile); }, shun))
	{
		return true;
	}
	if (in_hazard(nav.hazards(), from))
	{
		// Every tile far enough lies in a hostile unit's zone (HH-0695; standable refuses those): from inside one, ground gained beats
		// standing under its fire, so those tiles are taken too (walk_to lets a bot in a zone walk to one), bounds or not (HH-0712 review)
		const auto out_of_fire = [&](tile_pos tile)
		{
			return !in_danger(m_zones, map, tile) && grid->walkable(tile.x, tile.y) && !grid->teleport_tile(tile.x, tile.y)
				&& !nav.view().occupied(tile.x, tile.y) && grid->statically_reachable(from, tile);
		};
		if (walk_one(out_of_fire, {})) return true;
	}
	// A flight leg inside a danger zone with every tile far enough in one too (HH-0712 part 2: middleland's zones left bots no tile, and
	// they stood under the hits): ground gained inside the zone beats standing there, clear of the monsters it would meet when it can be.
	// A settle leg stays put instead: unhit, a walk deeper into the zone gains nothing
	if (!flight || !in_danger(m_zones, map, from)) return false;
	return walk_one([&](tile_pos tile) { return bounds.keeps(from, tile) && standable(*grid, nav, from, tile); }, shun);
}

std::vector<leg_shun> survival_task::shunned_monsters(const task_context& context) const
{
	const int cap = context.config.escape.leg_shun_max_tiles;
	std::vector<leg_shun> shun;
	if (cap <= 0) return shun;
	const navigator& nav = context.session.navigation();
	for (const seen_entity* npc : nav.view().npcs())
	{
		const npc_info* info = context.data.npc(npc->config_id);
		// Any monster, the bosses included (is_prey leaves them out); a town NPC or official has no exp
		if (!info || info->exp_max <= 0 || info->hp_max <= 0 || info->target_search_range <= 0) continue;
		const int radius = std::min(info->target_search_range, cap);
		if (chebyshev(npc->tile, nav.position()) > radius) shun.push_back({npc->tile, radius});
	}
	// Where the threat memory's lethal marks are by now (HH-0788): one out of view, and one in view walking on, shunned where it is going
	const std::vector<leg_shun> remembered = lethal_leg_shuns(context.brain.threats(), nav.map_name(), context.data, nav.position(), cap,
		[&nav](std::uint16_t id) { return nav.view().find(id) != nullptr; }, context.config.risk, now_ms());
	shun.insert(shun.end(), remembered.begin(), remembered.end());
	return shun;
}

bool survival_task::flee_leg(task_context& context, bot_time now)
{
	// Boxed in (HH-0697): no leg can take a step, and standing through the walk's retries under the hits killed bots; it fights a side
	// open instead (a step in flight is no box: its answer may move it)
	const navigator& nav = context.session.navigation();
	if (!nav.busy() && nav.free_sides(now) == 0)
	{
		if (break_out_possible(context, now))
		{
			start_break_out(context, now);
			return true;
		}
		m_next_leg_try_ms = now + context.config.escape.leg_retry_ms;   // ringed by what it does not strike: the old path (recall, rest)
		return false;
	}
	// From whatever hit it, next to it or from range (HH-0693: a war unit shoots from 3 tiles), else the nearest monster, else any way
	// off while the hits come from something it cannot see
	if (m_round_legs >= max_flee_legs || !reached(now, m_next_leg_try_ms)) return false;
	if (start_door_flight(context, now)) return true;   // a near door beats a leg it cannot outrun a caster on (HH-0773)
	const auto attacker = last_attacker(context.session, context.data, now, context.config.escape.attacker_memory_ms);
	const auto nearest = nearest_monster(context, 4);
	const auto away = flee_from(nav.position(), attacker, nearest, hit_lately(now));
	if (!away)
	{
		m_no_leg = false;   // nothing to run from: not cornered
		return false;
	}
	if (attacker) note_fled_from(nav, *attacker);   // its rest walks keep their distance from it (HH-0704)
	// After the first leg none walks back toward what it ran from nor toward where it began (HH-0712)
	const leg_bounds bounds = leg_bounds_now(nav, attacker);
	if (walk_away(context, *away, flee_distance, bounds, true))
	{
		context.session.navigation().fail_without_first_step();   // no standing through retries under the hits: it breaks out
		++m_flee_legs;
		++m_round_legs;
		m_leg_open = true;
		m_no_leg = false;
		m_phase = phase::flee;
		keep_thought(thought_kind::escape, context.session.account(), std::format("flight leg {}: runs {}+ tiles from ({},{}) away from {} at ({},{}){}",
			m_flee_legs, flee_distance, nav.position().x, nav.position().y, attacker ? "its attacker" : nearest ? "the nearest monster"
			: "the unseen hits", away->x, away->y, bounds.any() ? ", no nearer its attacker or the escape's start" : ""));
		return true;
	}
	// Boxed in (no tile to run to): the tile search waits escape.leg_retry_ms rather than run every tick; a step in flight is no box
	if (nav.busy()) return false;
	m_next_leg_try_ms = now + context.config.escape.leg_retry_ms;
	if (!std::exchange(m_no_leg, true))
	{
		// Never stands under the hits for want of a tile (HH-0712): update_recall's cornered defence fights what hits it whatever the odds,
		// the break-out anything next to it once too hurt for a defence
		think(thought_kind::escape, context.session.account(), std::format("no flight leg from ({},{}){} (danger zones, walls or monsters "
			"round it): fights back what hits it whatever the odds (too hurt, the weakest next to it), else waits out the recall lock",
			nav.position().x, nav.position().y, bounds.any() ? " that keeps its distance from its attacker and the escape's start" : ""));
	}
	return false;
}

void survival_task::update_flee(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running || nav.busy()) return;
	if (std::exchange(m_leg_open, false))
	{
		// A leg that took no step under the hits (the navigator fails such a flight at once): boxed in, or its free side leads nowhere;
		// it fights its way out rather than pick leg after leg that goes nowhere (HH-0697)
		if (flight_walked(nav.task_stats().steps_confirmed)) ++m_legs_walked;
		else
		{
			m_next_leg_try_ms = now + context.config.escape.leg_retry_ms;   // no leg after leg every tick (HH-0697 review)
			if (hit_lately(now) && break_out_possible(context, now))
			{
				start_break_out(context, now);
				return;
			}
		}
	}
	// Still hit, or something close: another leg; else stand and wait out the recall lock
	const bool pressed = hit_lately(now) || nearest_monster(context, 3);
	if (pressed && flee_leg(context, now)) return;
	m_phase = phase::recall;
	think(thought_kind::escape, context.session.account(), std::format("fled {} legs ({} walked) to {} ({},{}) at {} HP", m_flee_legs, m_legs_walked,
		nav.map_name(), nav.position().x, nav.position().y, context.session.hp()));
}

void survival_task::start_break_out(task_context& context, bot_time now, bool no_leg)
{
	navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running) nav.cancel();   // a leg planned before the ring closed
	if (std::exchange(m_leg_open, false) && nav.task_stats().steps_confirmed > 0) ++m_legs_walked;
	m_phase = phase::break_out;
	m_break_target = 0;
	m_break_skip = 0;
	m_break_free = nav.free_sides(now);
	m_break_no_leg = no_leg;
	if (no_leg)
	{
		// No leg to take while too hurt for a defence (HH-0712): no box-in, so no bad end for the spot and no box-in count; it comes back
		// here after each run that finds no leg, so it thinks once
		if (!std::exchange(m_no_leg_fight_noted, true))
		{
			think(thought_kind::escape, context.session.account(), std::format("no flight leg and too hurt for a defence on {} ({},{}) at {} HP: "
				"fights its way out through the weakest next to it", nav.map_name(), nav.position().x, nav.position().y, context.session.hp()));
		}
		return;
	}
	++m_break_outs;
	context.brain.note_box_in(nav.map_name(), nav.position());   // the spot it just left, nearby, pays a bad end
	think(thought_kind::escape, context.session.account(), std::format("boxed in on {} ({},{}) at {} HP: {} of 8 sides free and no step to take; "
		"fights its way out (box-in {} this escape)", nav.map_name(), nav.position().x, nav.position().y, context.session.hp(), m_break_free,
		m_break_outs));
}

void survival_task::run_from_break_out(task_context& context, bot_time now, std::string_view why)
{
	const navigator& nav = context.session.navigation();
	think(thought_kind::escape, context.session.account(), std::format("{} at ({},{}) after {} swings; runs", why, nav.position().x,
		nav.position().y, m_break_swings));
	m_break_target = 0;
	m_phase = phase::flee;
	flee_leg(context, now);   // none found: update_flee tries again or turns to the recall; a leg with no step breaks out again
}

void survival_task::update_break_out(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	if (nav.busy()) return;   // a swing's answer first
	// A side opened (more free than when it began, or its target died or left): through it at once, no rescan, no loot
	const int free = nav.free_sides(now);
	const seen_entity* target = m_break_target != 0 ? nav.view().find(m_break_target) : nullptr;
	const bool target_gone = m_break_target != 0 && (!target || chebyshev(target->tile, nav.position()) != 1);
	if (m_break_no_leg)
	{
		// No leg to take (HH-0712): its sides were open all along, so a side opening means nothing; a leg is looked for again every
		// escape.leg_retry_ms (flee_leg waits that out itself) and taken when one turns up
		if (reached(now, m_next_leg_try_ms) && flee_leg(context, now))
		{
			if (m_phase == phase::flee)   // else boxed in after all: flee_leg began a counted break-out
			{
				think(thought_kind::escape, session.account(), std::format("a flight leg opened from the fight at ({},{}) after {} swings; runs",
					nav.position().x, nav.position().y, m_break_swings));
				m_break_target = 0;
			}
			return;
		}
	}
	else if (free > 0 && (free > m_break_free || target_gone))
	{
		m_next_leg_try_ms = 0;
		run_from_break_out(context, now, "a side opened");
		return;
	}
	m_break_free = std::min(m_break_free, free);   // a ring closing further lowers the bar
	// Untouched for the server's recall lock (rare in a ring): the scroll or spell is the way out (update_recall)
	if (recall_ready(context, now))
	{
		m_phase = phase::recall;
		return;
	}
	if (reached(now, m_started_ms + escape_limit_ms))
	{
		settle(context, now);   // bounded as the flight and recall are
		return;
	}
	// No damage entry on its target in max_dry_swings swings (it misses, or the monster absorbs): another one next to it
	if (target && !target_gone)
	{
		if (target->damage_taken > m_break_damage_seen)
		{
			m_break_damage_seen = target->damage_taken;
			m_break_dry = 0;
		}
		else if (m_break_dry >= hunt_task::max_dry_swings)
		{
			m_break_skip = m_break_target;
			m_break_target = 0;
			target = nullptr;
		}
	}
	if (!target || target_gone)
	{
		// Chosen again only when that one died, left or went dry: the pack is read then, not every tick
		const std::vector<pack_npc> pack = pack_in_view(context, now);
		const std::vector<double> scores = break_out_scores(pack, nav.position());
		const auto skipped = std::find_if(pack.begin(), pack.end(), [this](const pack_npc& npc) { return npc.id == m_break_skip; });
		const auto best = skipped == pack.end() ? break_out_target(scores)
			: break_out_after_dry(scores, static_cast<std::size_t>(skipped - pack.begin()), m_break_dry, hunt_task::max_dry_swings);
		m_break_target = 0;
		m_break_dry = 0;
		m_break_skip = 0;
		if (!best)
		{
			// Nothing to strike next to it (players, town NPCs): with a side free it tries a leg now and then, else it waits for the lock
			if (free > 0 && reached(now, m_next_leg_try_ms))
			{
				run_from_break_out(context, now, "no monster next to it");
				m_next_leg_try_ms = now + context.config.escape.leg_retry_ms;
			}
			return;
		}
		std::size_t chosen = *best;
		const wits wit = context.brain.mind();
		if (wit.slips(context.random))
		{
			if (const auto other = wit.worse_pick(scores, chosen, context.random))
			{
				wit.note(session.account(), "break_out", std::format("swings at {} ({} HP left) instead of {} ({} HP left)", pack[*other].id,
					pack[*other].hp_left, pack[chosen].id, pack[chosen].hp_left));
				chosen = *other;
			}
		}
		if (thoughts().enabled())
		{
			think_choice(session.account(), "break_out", scores, chosen, [&](std::size_t i)
			{
				const seen_entity* npc = nav.view().find(pack[i].id);
				const npc_info* info = npc ? context.data.npc(npc->config_id) : nullptr;
				return std::format("{} ({}) {} HP left", info ? info->name : std::string("?"), pack[i].id, pack[i].hp_left);
			}, "boxed in: 1 / HP left of each attacker next to it, the weakest opens a side first", "");
		}
		m_break_target = pack[chosen].id;
		target = nav.view().find(m_break_target);
		if (!target) return;
		m_break_damage_seen = target->damage_taken;
	}
	if (session.character().combat_mode != true)
	{
		session.set_combat_mode(true);   // the server ignores a swing outside it
		return;
	}
	if (!nav.motion_ready(now)) return;
	const bot_time interval = weapon_of(context.data, session.character()).swing_ms + random_between(context.random,
		hunt_task::swing_jitter_min_ms, hunt_task::swing_jitter_max_ms);
	if (nav.attack(m_break_target, target->tile, interval) != motion_result::sent) return;
	++m_break_swings;
	++m_break_dry;
}

bool survival_task::break_out_possible(const task_context& context, bot_time now) const
{
	const navigator& nav = context.session.navigation();
	return break_out_target(break_out_scores(pack_in_view(context, now), nav.position())).has_value();
}

void survival_task::update_recall(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	const bot_character& character = session.character();
	if (m_recall_sent_ms)
	{
		if (session.placements() != m_placements_before)
		{
			m_recalled = true;
			m_fled_from.reset();   // another place now: the old tiles mean nothing to its rest walks
			m_escape_start.reset();
			context.brain.note_recall();
			think(thought_kind::escape, session.account(), std::format("recalled to {} ({},{}) at {} HP", nav.map_name(), nav.position().x,
				nav.position().y, session.hp()));
			m_zones = danger_zones(context.data, {nav.map_name()}, character.level, character.max_hp);
			settle(context, now);
			return;
		}
		const bool refused = character.uses_refused > m_refused_before || character.recalls_refused > m_restricted_before;
		if (!refused && !reached(now, *m_recall_sent_ms + recall_answer_ms)) return;
		m_recall_sent_ms.reset();
		think(thought_kind::escape, session.account(), std::format("recall {} (try {} of {})", refused ? "refused" : "unanswered", m_recall_tries,
			max_recall_tries));
		if (refused && m_recall_tries >= context.config.thoughts.refusals_to_ask)
		{
			ask(session.account(), "refused:recall", [&]
			{
				return std::format("Recall refused {} times by the server on {} at {} HP, waiting out a {} ms lock after each hit: is this rule known?",
					m_recall_tries, nav.map_name(), session.hp(), m_recall_wait_ms);
			});
		}
		if (m_recall_tries >= max_recall_tries)
		{
			settle(context, now);
			return;
		}
		m_last_hit_ms = now;   // wait the lock out again
		return;
	}
	// Hit again (next to it, from range or by something unseen; HH-0693): run on rather than stand under attack, the recall lock cannot
	// run out under hits; never while a defence runs, which would resume against a gone target after the leg (HH-0666 review)
	if (runs_again(hit_lately(now), m_hits.active()) && flee_leg(context, now)) return;
	// Its legs spent (HH-0697), or no leg to take while too hurt for a defence to fight (HH-0712), and still hit by a monster it can
	// strike: the break-out fights the weakest next to it, however hurt; a guard or boss next to it takes the old path below
	const bool legs_spent = m_round_legs >= max_flee_legs;
	const bool too_hurt = should_retreat(session.hp(), character.max_hp, context.brain.knowledge().traits().caution, 0);
	if (breaks_out(hit_lately(now), m_hits.active(), legs_spent, m_no_leg, too_hurt) && !reached(now, m_started_ms + escape_limit_ms)
		&& break_out_possible(context, now))
	{
		start_break_out(context, now, !legs_spent);
		return;
	}
	// A cornered defence looks for a flight leg every escape.leg_retry_ms (flee_leg waits that out itself) and leaves the fight for it;
	// never over the defence's own walk to its hitter (a refused try would end that walk), nor past the escape's time
	if (m_hits.cornered() && m_round_legs < max_flee_legs && nav.status() != task_status::running && !reached(now, m_started_ms + escape_limit_ms)
		&& flee_leg(context, now))
	{
		m_hits.reset(session);   // drops the defence: the leg (or a break-out, boxed in after all) is the way out
		if (m_phase == phase::flee)
		{
			think(thought_kind::escape, session.account(), std::format("a flight leg opened from the cornered fight at ({},{}); runs",
				nav.position().x, nav.position().y));
		}
		return;
	}
	// Cornered (no leg to run): it fights back rather than stand under the hits while the recall lock runs (a defence keeps the lock up),
	// whatever the odds when no leg was found (HH-0712 part 2); a defence's walk away keeps the later legs' bounds, from the attacker now,
	// else the escape's start (HH-0712)
	const auto attacker = last_attacker(session, context.data, now, context.config.escape.attacker_memory_ms);
	if (attacker) note_fled_from(nav, *attacker);
	const bool cornered = escape_cornered(m_no_leg, hit_lately(now), reached(now, m_started_ms + escape_limit_ms));
	if (m_hits.update(context, name(), now, leg_bounds_now(nav, attacker), cornered) == hit_answer::result::defending) return;
	const bool scroll = count_for(context.data, character, item_use::recall) > 0;
	const bool by_spell = !scroll && can_cast_recall(context);
	if (!scroll && !by_spell)
	{
		const std::string cannot = knows_spell(character, spell_id::recall) ? " (it knows the recall spell but cannot cast it now)" : "";
		if (start_haven(context, now))
		{
			think(thought_kind::escape, session.account(), std::format("no recall scroll{}; walks toward its town before it rests (a monster in view "
				"within {} tiles of {} ({},{}))", cannot, context.config.escape.rest_safe_tiles, nav.map_name(), nav.position().x, nav.position().y));
			return;
		}
		think(thought_kind::escape, session.account(), std::format("no recall scroll{}; rests where it fled to", cannot));
		settle(context, now);
		return;
	}
	if (reached(now, m_started_ms + escape_limit_ms))
	{
		settle(context, now);
		return;
	}
	if (!recall_due(context, now, scroll)) return;   // the lock is up (or believed so): a hit sends it running above, else it waits it out
	if (nav.status() == task_status::running) nav.cancel();   // the teleport's init data would fail a walk
	if (nav.busy()) return;
	if (by_spell && !m_caster.free_hands(session, context.config.magic, context.data, now)) return;   // a held weapon or shield blocks the cast
	m_placements_before = session.placements();
	m_refused_before = character.uses_refused;
	m_restricted_before = character.recalls_refused;
	if (by_spell)
	{
		// The answer wait starts at the release (update_cast)
		if (!m_caster.begin(session, context.data, spell_id::recall, nav.position(), nav.view().own_id(), now)) return;
		++m_recall_tries;
		m_recall_wait_ms = recall_wait(context);
		think(thought_kind::escape, session.account(), std::format("casts the recall spell at {} HP, {} MP (try {})", session.hp(), character.mp,
			m_recall_tries));
		return;
	}
	if (!context.brain.survival().use_recall(session, context.data, now)) return;   // a potion's answer is still out: next tick
	++m_recall_tries;
	m_recall_sent_ms = now;
	m_recall_wait_ms = recall_wait(context);
	think(thought_kind::escape, session.account(), std::format("reads a recall scroll at {} HP (try {})", session.hp(), m_recall_tries));
}

void survival_task::settle(task_context& context, bot_time now)
{
	m_phase = phase::settle;
	const auto monster = nearest_monster(context, rest_clearance);
	const navigator& nav = context.session.navigation();
	const bool in_zone = in_danger(m_zones, nav.map_name(), nav.position());
	// A hit since (the rest's defence) names a newer attacker; no leg walks back toward what it ran from (HH-0704: one walked onto it)
	if (const auto attacker = last_attacker(context.session, context.data, now, context.config.escape.attacker_memory_ms))
	{
		note_fled_from(nav, *attacker);
	}
	const std::optional<tile_pos> threat = rest_threat(nav);
	// No rest in a hostile unit's zone either (HH-0695): out past its closing band first. Every leg's tile is standable, so outside them all
	const hazard_settings& rules = context.config.hazard;
	if (const auto flight = plan_hazard_flight(nav.hazards(), nav.position(), rules.flee_slack_tiles, rules.closing_buffer_tiles, false);
		flight && m_settle_legs < max_settle_legs && walk_away(context, flight->zone.centre, flight->min_from, {threat, std::nullopt}))
	{
		++m_settle_legs;
		return;
	}
	// A full leg off from the monster, or out of a zone with none in sight from its own tile; keeps_distance turns it from the threat
	if ((monster || in_zone) && m_settle_legs < max_settle_legs
		&& walk_away(context, settle_away_from(monster, nav.position()), rest_clearance + 2, {threat, std::nullopt}))
	{
		++m_settle_legs;
		if (threat)
		{
			hb::logger::debug<hb::log_channel::brain>("{}: settle leg {} from ({},{}) keeps its distance from ({},{})", context.session.account(),
				m_settle_legs, nav.position().x, nav.position().y, threat->x, threat->y);
		}
		return;
	}
	start_rest(context, now);   // no leg (none keeps its distance, or the legs are spent): it stays put
}

void survival_task::update_settle(task_context& context, bot_time now)
{
	const navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running || nav.busy()) return;
	settle(context, now);
}

bool survival_task::start_door_flight(task_context& context, bot_time now)
{
	const escape_settings& escape = context.config.escape;
	if (m_mode != mode::escape || m_door_failed || escape.door_flight_max_tiles <= 0) return false;
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	if (nav.busy()) return false;
	// The recall, when it may go now, is the surer way out; the damage lock keeps it from a bot still under the spells
	if (recall_ready(context, now)) return false;
	const bot_character& character = session.character();
	const std::string map = nav.map_name();
	const tile_pos from = nav.position();
	// The map out-hit limit as the spot ranking judges a map (HH-0783): no run onto a map of monsters too strong for it
	travel_input me;
	const weapon_arm arm = weapon_of(context.data, character);
	me.me.level = std::max(character.level, 1);
	me.me.hp = me.me.max_hp = std::max(character.max_hp, 1);
	me.me.damage_per_swing = arm.damage;
	me.me.swing_ms = arm.swing_ms;
	me.me.caution = context.brain.knowledge().traits().caution;
	apply_prey_gate(me.me, context.config.travel);
	me.deaths = &context.brain.knowledge().deaths();
	me.play_seconds = context.brain.knowledge().play_seconds();
	me.monster = [&context](int config_id) { return context.brain.knowledge().monster(config_id); };
	escape_door_ask ask{map, from, session.level(), context.home_town, enemy_town_of(character.location), escape.door_flight_max_tiles};
	ask.ran_from = &m_door_ran_from;
	if (!m_door_ran_from.empty()) ask.shallower_than = m_door_last_depth;   // one run an escape, unless from a shallower map
	ask.too_dangerous = [&](std::string_view dest) { return map_too_dangerous(context.config.travel, context.data, dest, me); };
	const auto door = escape_door_from(context.world.world, context.config.travel, context.world.maps.get(map), ask);
	if (!door || !nav.go_through_door(door->dest_map, travel_pace::flee)) return false;
	m_door_dest = door->dest_map;
	m_door_ran_from.push_back(map);
	m_door_last_depth = door->from_depth;
	m_door_started_ms = m_door_step_ms = now;
	m_door_tile = from;
	m_phase = phase::door;
	const bool has_scroll = count_for(context.data, character, item_use::recall) > 0;
	think(thought_kind::escape, session.account(), std::format("cannot recall now ({}): runs for the door to {} at ({},{}), {} tiles off, from "
		"({},{}) at {} HP", has_scroll || can_cast_recall(context) ? "the damage lock" : "no scroll or spell", door->dest_map, door->tile.x,
		door->tile.y, door->tiles, from.x, from.y, session.hp()));
	return true;
}

bool survival_task::recall_ready(const task_context& context, bot_time now) const
{
	const bool has_scroll = count_for(context.data, context.session.character(), item_use::recall) > 0;
	return (has_scroll || can_cast_recall(context)) && recall_due(context, now, has_scroll);
}

void survival_task::update_door(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	const bool on_new_map = nav.map_name() != m_door_ran_from.back();   // the run's own map: a run is over when the bot is elsewhere
	// A reply awaited (a step, the teleport handshake) is no stall: the stall clock runs only while nothing is in flight
	const bool awaiting = nav.busy();
	if (!on_new_map && (awaiting || nav.position() != m_door_tile))
	{
		m_door_tile = nav.position();
		m_door_step_ms = now;
	}
	const escape_settings& escape = context.config.escape;
	const door_run::verdict verdict = judge_door_run(on_new_map, awaiting, recall_ready(context, now), nav.status() == task_status::running || awaiting,
		now, m_door_started_ms, m_door_step_ms, escape.door_flight_seconds, escape.door_flight_stall_ms);
	if (verdict == door_run::keep_on) return;
	if (verdict == door_run::through)
	{
		m_door_through = true;
		m_zones = danger_zones(context.data, {nav.map_name()}, session.character().level, session.character().max_hp);   // another map: its zones
		think(thought_kind::escape, session.account(), std::format("ran through the door to {} ({},{}) at {} HP: rests", nav.map_name(),
			nav.position().x, nav.position().y, session.hp()));
		settle(context, now);
		return;
	}
	if (nav.status() == task_status::running) nav.cancel();
	if (verdict == door_run::recall)
	{
		think(thought_kind::escape, session.account(), std::format("the recall may go now: leaves the door run to {} at ({},{})", m_door_dest,
			nav.position().x, nav.position().y));
		m_phase = phase::recall;
		return;
	}
	m_door_failed = true;
	const std::string why = verdict == door_run::too_long ? "too long" : verdict == door_run::stalled ? "no step"
		: nav.failure().empty() ? "no teleport" : std::string(nav.failure());
	think(thought_kind::escape, session.account(), std::format("the door run to {} did not get through ({}) at ({},{}): flight legs", m_door_dest,
		why, nav.position().x, nav.position().y));
	m_phase = phase::flee;
	flee_leg(context, now);   // none found: update_flee tries again or turns to the recall
}

bool survival_task::start_haven(task_context& context, bot_time now)
{
	const bot_session& session = context.session;
	const navigator& nav = session.navigation();
	const int safe_tiles = context.config.escape.rest_safe_tiles;
	const auto monster = nearest_monster(context, safe_tiles);
	const std::string side = session.character().side();
	const std::string town = side != "none" ? side : context.home_town;
	if (!wants_haven(m_mode == mode::escape, m_recalled, rest_site_safe(monster ? std::optional<int>(chebyshev(*monster, nav.position())) : std::nullopt,
		safe_tiles), m_haven_tried, nav.map_name() == town))
	{
		return false;
	}
	m_haven_tried = true;
	m_haven_map = nav.map_name();
	m_haven_started_ms = now;
	m_haven.start(town, enemy_town_of(session.character().location));   // never through an enemy map on the way
	m_phase = phase::haven;
	return true;
}

void survival_task::update_haven(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	if (hit_lately(now))
	{
		// Hit on the walk: runs again when it may; else the walk ends here and the rest's defence answers (never walking on under the hits)
		if (nav.status() == task_status::running) nav.cancel();
		if (run_again(context, now)) return;
		m_haven_tried = true;   // settle, not another walk
		think(thought_kind::escape, session.account(), std::format("hit on the haven walk at {}/{} HP and no run left to take: rests and defends here",
			session.hp(), session.character().max_hp));
		settle(context, now);
		return;
	}
	if (rested(context, now))   // HP back, or a shop within reach (HH-0727): the planner takes it from here
	{
		if (nav.status() == task_status::running) nav.cancel();
		finish(context, now, "rested");
		return;
	}
	const bool over = nav.map_name() != m_haven_map || reached(now, m_haven_started_ms + static_cast<bot_time>(context.config.escape.rest_haven_seconds) * 1000);
	if (!over)
	{
		const auto result = m_haven.update(nav, context.world.world, context.config.travel, session.level(), now, &context.brain.shared());
		if (result == route_walker::result::running) return;
	}
	if (nav.status() == task_status::running) nav.cancel();
	if (nav.map_name() != m_haven_map)
	{
		m_zones = danger_zones(context.data, {nav.map_name()}, session.character().level, session.character().max_hp);   // another map: its zones
	}
	think(thought_kind::escape, session.account(), std::format("haven walk over on {} ({},{}) at {} HP: rests", nav.map_name(), nav.position().x,
		nav.position().y, session.hp()));
	settle(context, now);
}

bool survival_task::run_again(task_context& context, bot_time now)
{
	const bot_session& session = context.session;
	const escape_settings& escape = context.config.escape;
	const bool wants = m_mode == mode::escape && rest_hit_wants_run(hit_lately(now), session.hp(), session.character().max_hp,
		escape.rest_defend_min_share, m_reflees, escape.rest_reflee_max, reached(now, m_started_ms + escape_limit_ms),
		m_rest_started_ms && reached(now, *m_rest_started_ms + rest_limit_ms));
	bool ran = false;
	if (wants)
	{
		// A fresh set of legs for this run; the leg throttle stays (HH-0697), and with no leg the old count and the defence stay
		const int legs = std::exchange(m_round_legs, 0);
		m_no_leg = false;   // a search from an earlier tile says nothing here: this run's own search decides whether it is cornered
		ran = flee_leg(context, now);
		if (ran)
		{
			++m_reflees;
			m_haven_tried = false;   // the walk toward its town may resume once the run is over (bounded by the runs)
			m_hits.reset(context.session);   // drops a defence it began
		}
		else m_round_legs = legs;
	}
	return !rest_hit_defends(wants, ran);
}

void survival_task::start_rest(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	m_phase = phase::rest;
	const bool first_rest = !m_rest_started_ms;
	if (first_rest)
	{
		m_rest_started_ms = now;   // the limit runs from the first rest, through any defence and settle after it
		context.brain.note_rest();
	}
	m_check_hp = session.hp();
	m_hp_at_rest = session.hp();
	m_stalls = 0;
	m_next_check_ms = now + progress_check_ms;
	m_next_shuffle_ms = now + static_cast<bot_time>(random_between(context.random, shuffle_min_s, shuffle_max_s)) * 1000;
	m_hits.reset(session);
	session.set_combat_mode(false);   // a resting player puts the weapon away
	if (!first_rest) return;   // once a task: a rest resumed after a defence or a settle says nothing new (HH-0666 review)
	const navigator& nav = session.navigation();
	think(thought_kind::escape, session.account(), std::format("rests on {} ({},{}) from {}/{} HP, hunger {}{}", nav.map_name(), nav.position().x,
		nav.position().y, session.hp(), session.character().max_hp, session.character().hunger, session.character().poisoned ? ", poisoned" : ""));
}

void survival_task::note_fled_from(const navigator& nav, tile_pos attacker)
{
	if (nav.map_name() != m_threat_map)
	{
		m_escape_start.reset();   // begun on another map: its tile means nothing here
		m_threat_map = nav.map_name();
	}
	m_fled_from = attacker;
}

std::optional<tile_pos> survival_task::rest_threat(const navigator& nav) const
{
	if (nav.map_name() != m_threat_map) return std::nullopt;
	return escape_threat(m_fled_from, m_escape_start);
}

std::optional<tile_pos> survival_task::start_here(const navigator& nav) const
{
	if (nav.map_name() != m_threat_map) return std::nullopt;
	return m_escape_start;
}

leg_bounds survival_task::leg_bounds_now(const navigator& nav, std::optional<tile_pos> attacker) const
{
	const std::optional<tile_pos> start = start_here(nav);
	return flight_leg_bounds(m_round_legs, escape_threat(attacker, start), start);
}

bool survival_task::rested(const task_context& context, bot_time now) const
{
	const bot_character& character = context.session.character();
	const survival_thresholds limits = context.brain.thresholds();
	const int max_hp = std::max(character.max_hp, 1);
	if (m_mode == mode::logout_rest) return !character.poisoned && context.session.hp() >= max_hp * limits.logout_hp;
	const survival_view view = context.brain.view_of(context.session, false);
	// An escape's rest (or a poisoned one) ends over the fight threshold, not at a full rest (HH-0727)
	if (m_mode == mode::escape || character.poisoned)
	{
		if (context.session.hp() >= std::min(max_hp * resume_share(view, limits), static_cast<double>(max_hp))) return true;
		// Out of potions with a shop near it does not wait to regenerate: the planner sends it to buy one
		if (reached(now, m_heal_check_ms))
		{
			m_heal_check_ms = now + 2000;
			m_heal_shop = context.brain.heal_way_now(context.session, context.home_town, now) == heal_way::shop;
		}
		return m_heal_shop;
	}
	return context.session.hp() >= std::min(max_hp * limits.rest_until_hp, static_cast<double>(max_hp));
}

void survival_task::update_rest(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	// Hurt under the share it will defend at, hit again: it runs rather than stand and fight (HH-0738); no leg to run, the defence answers
	if (run_again(context, now))
	{
		think(thought_kind::escape, session.account(), std::format("hit again at {}/{} HP while it rests, under {:.0f}% of its HP: runs rather than "
			"defend (run {} of {})", session.hp(), session.character().max_hp, context.config.escape.rest_defend_min_share * 100.0, m_reflees,
			context.config.escape.rest_reflee_max));
		return;
	}
	switch (m_hits.update(context, name(), now))
	{
	case hit_answer::result::defending: return;
	case hit_answer::result::done:
		settle(context, now);   // from wherever the defence left it
		return;
	case hit_answer::result::none: break;
	}
	if (rested(context, now))
	{
		finish(context, now, "rested");
		return;
	}
	// No waiting to regenerate for long (HH-0728, d-193): it gets up and the planner picks its next task (a restock, else the hunt)
	if (rest_cap_applies(m_mode == mode::logout_rest, session.character().poisoned) && rest_capped(*m_rest_started_ms, now, context.config.escape.rest_max_seconds))
	{
		context.brain.note_rest_capped(now);
		finish(context, now, "rest cap");
		return;
	}
	const bot_time limit = m_mode == mode::logout_rest ? logout_rest_limit_ms : rest_limit_ms;
	if (reached(now, *m_rest_started_ms + limit))
	{
		const std::string why = std::format("{} min up", limit / 60000);
		ask_failed_escape(context, now, why);
		finish(context, now, why);
		return;
	}
	if (reached(now, m_next_check_ms))
	{
		m_next_check_ms = now + progress_check_ms;
		m_stalls = session.hp() > m_check_hp ? 0 : m_stalls + 1;
		m_check_hp = session.hp();
		// A poisoned bot resting for its logout waits for the cure (a chance every tick), whatever its HP does
		if (m_stalls >= max_stalls && !(m_mode == mode::logout_rest && session.character().poisoned))
		{
			const std::string why = std::format("its HP does not come back ({})", rest_stall_cause(context.brain.view_of(session, false)));
			ask_failed_escape(context, now, why);
			finish(context, now, why);
			return;
		}
	}
	navigator& nav = session.navigation();
	if (nav.status() != task_status::running && !nav.busy() && hands_free_for_casting(context.data, session.character()))
	{
		const std::optional<int> heal = heal_to_cast(context.config.magic, context.data, session.character(), session.hp());
		if (heal && m_caster.begin(session, context.data, *heal, nav.position(), nav.view().own_id(), now))
		{
			hb::logger::debug<hb::log_channel::brain>("{}: heals by spell while it rests at {}/{} HP", session.account(), session.hp(),
				session.character().max_hp);
			return;
		}
	}
	if (!reached(now, m_next_shuffle_ms) || nav.status() == task_status::running || nav.busy()) return;
	m_next_shuffle_ms = now + static_cast<bot_time>(random_between(context.random, shuffle_min_s, shuffle_max_s)) * 1000;
	if (!chance(context.random, shuffle_chance)) return;
	const map_grid* grid = context.world.maps.get(nav.map_name());
	if (!grid) return;
	const tile_pos from = nav.position();
	const tile_pos tile{from.x + random_between(context.random, -2, 2), from.y + random_between(context.random, -2, 2)};
	if (tile != from && keeps_distance(from, tile, rest_threat(nav)) && !in_danger(m_zones, nav.map_name(), tile)
		&& standable(*grid, nav, from, tile))
	{
		nav.walk_to(nav.map_name(), tile.x, tile.y, travel_pace::stroll);
	}
}

void survival_task::update_cast(task_context& context, bot_time now)
{
	const cast_outcome outcome = m_caster.update(context.session, context.config.magic, context.random, now);
	if (outcome == cast_outcome::none) return;
	if (outcome == cast_outcome::released)
	{
		if (m_phase == phase::recall) m_recall_sent_ms = now;   // the teleport (init data) or nothing: update_recall follows it
		return;
	}
	context.brain.note_cast(outcome, now);
	const magic_info* spell = context.data.magic(m_caster.magic_id());
	hb::logger::debug<hb::log_channel::brain>("{}: cast of {} {}", context.session.account(), spell ? spell->name : "?", cast_outcome_name(outcome));
	// A recall that went nowhere before its release counts as a try (begun at update_recall): the lock is waited out again, or it
	// settles once the tries are spent
	if (m_phase != phase::recall || m_recall_sent_ms) return;
	if (m_recall_tries >= max_recall_tries)
	{
		think(thought_kind::escape, context.session.account(), std::format("recall spell {} (try {} of {})", cast_outcome_name(outcome), m_recall_tries,
			max_recall_tries));
		settle(context, now);
		return;
	}
	m_last_hit_ms = now;
}

bool survival_task::can_cast_recall(const task_context& context) const
{
	const bot_character& character = context.session.character();
	const magic_settings& magic = context.config.magic;
	const magic_info* spell = context.data.magic(spell_id::recall);
	return magic.recall_spell && spell && known_spell(magic, context.data, character, spell_role::recall) && character.mp >= spell->mana_cost;   // held items are released first (update_recall)
}

void survival_task::finish(task_context& context, bot_time now, std::string_view why)
{
	m_caster.abandon(context.session);
	const bot_session& session = context.session;
	if (m_rest_started_ms) context.brain.note_idle(session, "rest", *m_rest_started_ms, now);
	think(thought_kind::escape, session.account(), std::format("{} over after {:.0f} s: {} ({} HP{}{}{})", name(), (now - m_started_ms) / 1000.0,
		why, session.hp(), m_phase == phase::rest ? std::format(", from {}", m_hp_at_rest) : std::string(),
		m_mode == mode::escape ? std::format(", {} flight legs ({} walked), boxed in {} times", m_flee_legs, m_legs_walked, m_break_outs)
		: std::string(), m_recalled ? ", recalled" : ""));
	m_phase = phase::done;
}

void survival_task::ask_failed_escape(const task_context& context, bot_time now, std::string_view why) const
{
	if (m_mode != mode::escape) return;
	const bot_session& session = context.session;
	ask(session.account(), "escape_failed", [&]
	{
		return std::format("Its escape on {} ended at {}/{} HP after {:.0f} s and {} flight legs{}{}: {} (it fled at: {}) - should it have recalled, "
			"drunk, eaten or left the map instead?", session.navigation().map_name(), session.hp(), session.character().max_hp,
			(now - m_started_ms) / 1000.0, m_flee_legs, m_recall_tries > 0 ? std::format(", {} recall tries", m_recall_tries) : std::string(),
			m_recalled ? ", recalled" : "", why, m_reason);
	});
}

} // namespace hb::bot_host
