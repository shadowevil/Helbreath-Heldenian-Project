// bot_tasks_survival.cpp: the escape and rest task. Notes: bot_tasks_survival.h.

#include "bot_tasks_survival.h"
#include "bot_brain.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_survival.h"
#include "bot_thoughts.h"
#include "log.h"
#include <algorithm>
#include <format>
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
	case phase::starting: return "starting";
	case phase::flee:     return "flee";
	case phase::recall:   return "recall";
	case phase::settle:   return "settle";
	case phase::rest:     return "rest";
	case phase::done:     return "done";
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
				return std::format("Died during its escape on {} after {:.0f} s and {} flight legs{} (it fled at: {}): should it have fled sooner, "
					"drunk, recalled or fought back?", session.navigation().map_name(), (now - m_started_ms) / 1000.0, m_flee_legs,
					m_recall_tries > 0 ? std::format(", {} recall tries", m_recall_tries) : std::string(), m_reason);
			});
		}
		finish(context, now, "it died (the restart heals)");
		return task_result::finished;
	}
	if (session.dead()) return task_result::running;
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
	case phase::flee:     update_flee(context, now); break;
	case phase::recall:   update_recall(context, now); break;
	case phase::settle:   update_settle(context, now); break;
	case phase::rest:     update_rest(context, now); break;
	case phase::starting:
	case phase::done:     break;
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

bool survival_task::walk_away(task_context& context, tile_pos away_from, int min_from)
{
	navigator& nav = context.session.navigation();
	const map_grid* grid = context.world.maps.get(nav.map_name());
	if (!grid || nav.busy()) return false;
	const tile_pos from = nav.position();
	const std::string map = nav.map_name();
	auto tiles = walk_away_tiles(from, away_from, min_from, min_from + flee_slack,
		[&](tile_pos tile) { return !in_danger(m_zones, map, tile) && standable(*grid, nav, from, tile); });
	if (tiles.empty() && in_hazard(nav.hazards(), from))
	{
		// Every tile far enough lies in a hostile unit's zone (HH-0695; standable refuses those): from inside one, ground gained beats
		// standing under its fire, so those tiles are taken too (walk_to lets a bot in a zone walk to one)
		tiles = walk_away_tiles(from, away_from, min_from, min_from + flee_slack, [&](tile_pos tile)
		{
			return !in_danger(m_zones, map, tile) && grid->walkable(tile.x, tile.y) && !grid->teleport_tile(tile.x, tile.y)
				&& !nav.view().occupied(tile.x, tile.y) && grid->statically_reachable(from, tile);
		});
	}
	std::shuffle(tiles.begin(), tiles.end(), context.random);
	for (std::size_t i = 0; i < std::min(tiles.size(), walk_tries); ++i)
	{
		if (nav.walk_to(map, tiles[i].x, tiles[i].y, travel_pace::flee)) return true;
	}
	return false;
}

bool survival_task::flee_leg(task_context& context, bot_time now)
{
	// From whatever hit it, next to it or from range (HH-0693: a war unit shoots from 3 tiles), else the nearest monster, else any way
	// off while the hits come from something it cannot see
	if (m_flee_legs >= max_flee_legs || !reached(now, m_next_leg_try_ms)) return false;
	const navigator& nav = context.session.navigation();
	const auto attacker = last_attacker(context.session, context.data, now, context.config.escape.attacker_memory_ms);
	const auto nearest = nearest_monster(context, 4);
	const auto away = flee_from(nav.position(), attacker, nearest, hit_lately(now));
	if (!away) return false;
	if (walk_away(context, *away, flee_distance))
	{
		++m_flee_legs;
		m_phase = phase::flee;
		keep_thought(thought_kind::escape, context.session.account(), std::format("flight leg {}: runs {}+ tiles from ({},{}) away from {} at ({},{})",
			m_flee_legs, flee_distance, nav.position().x, nav.position().y, attacker ? "its attacker" : nearest ? "the nearest monster"
			: "the unseen hits", away->x, away->y));
		return true;
	}
	// Boxed in (no tile to run to): the tile search waits escape.leg_retry_ms rather than run every tick; a step in flight is no box
	if (!nav.busy()) m_next_leg_try_ms = now + context.config.escape.leg_retry_ms;
	return false;
}

void survival_task::update_flee(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running || nav.busy()) return;
	// Still hit, or something close: another leg; else stand and wait out the recall lock
	const bool pressed = hit_lately(now) || nearest_monster(context, 3);
	if (pressed && flee_leg(context, now)) return;
	m_phase = phase::recall;
	think(thought_kind::escape, context.session.account(), std::format("fled {} legs to {} ({},{}) at {} HP", m_flee_legs, nav.map_name(),
		nav.position().x, nav.position().y, context.session.hp()));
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
	// Cornered (no leg to run): it fights back rather than stand under the hits while the recall lock runs (a defence keeps the lock up)
	if (m_hits.update(context, name(), now) == hit_answer::result::defending) return;
	const bool scroll = count_for(context.data, character, item_use::recall) > 0;
	const bool by_spell = !scroll && can_cast_recall(context);
	if (!scroll && !by_spell)
	{
		think(thought_kind::escape, session.account(), std::format("no recall scroll{}; rests where it fled to",
			knows_spell(character, spell_id::recall) ? " (it knows the recall spell but cannot cast it now)" : ""));
		settle(context, now);
		return;
	}
	if (reached(now, m_started_ms + escape_limit_ms))
	{
		settle(context, now);
		return;
	}
	if (m_last_hit_ms && !reached(now, *m_last_hit_ms + m_recall_wait_ms)) return;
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
		m_recall_wait_ms = recall_lock_ms + random_between(context.random, 0, context.config.magic.recall_jitter_max_ms);
		think(thought_kind::escape, session.account(), std::format("casts the recall spell at {} HP, {} MP (try {})", session.hp(), character.mp,
			m_recall_tries));
		return;
	}
	if (!context.brain.survival().use_recall(session, context.data, now)) return;   // a potion's answer is still out: next tick
	++m_recall_tries;
	m_recall_sent_ms = now;
	m_recall_wait_ms = recall_lock_ms + random_between(context.random, 0, context.config.magic.recall_jitter_max_ms);
	think(thought_kind::escape, session.account(), std::format("reads a recall scroll at {} HP (try {})", session.hp(), m_recall_tries));
}

void survival_task::settle(task_context& context, bot_time now)
{
	m_phase = phase::settle;
	const auto monster = nearest_monster(context, rest_clearance);
	const navigator& nav = context.session.navigation();
	const bool in_zone = in_danger(m_zones, nav.map_name(), nav.position());
	// No rest in a hostile unit's zone either (HH-0695): out past its closing band first. Every leg's tile is standable, so outside them all
	const hazard_settings& rules = context.config.hazard;
	if (const auto flight = plan_hazard_flight(nav.hazards(), nav.position(), rules.flee_slack_tiles, rules.closing_buffer_tiles, false);
		flight && m_settle_legs < max_settle_legs && walk_away(context, flight->zone.centre, flight->min_from))
	{
		++m_settle_legs;
		return;
	}
	if ((monster || in_zone) && m_settle_legs < max_settle_legs && walk_away(context, monster.value_or(nav.position()), rest_clearance + 2))
	{
		++m_settle_legs;
		return;
	}
	start_rest(context, now);
}

void survival_task::update_settle(task_context& context, bot_time now)
{
	const navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running || nav.busy()) return;
	settle(context, now);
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

bool survival_task::rested(const task_context& context) const
{
	const bot_character& character = context.session.character();
	const survival_thresholds limits = context.brain.thresholds();
	const int max_hp = std::max(character.max_hp, 1);
	if (m_mode == mode::logout_rest) return !character.poisoned && context.session.hp() >= max_hp * limits.logout_hp;
	return context.session.hp() >= std::min(max_hp * limits.rest_until_hp, static_cast<double>(max_hp));
}

void survival_task::update_rest(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	switch (m_hits.update(context, name(), now))
	{
	case hit_answer::result::defending: return;
	case hit_answer::result::done:
		settle(context, now);   // from wherever the defence left it
		return;
	case hit_answer::result::none: break;
	}
	if (rested(context))
	{
		finish(context, now, "rested");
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
			const std::string why = std::format("its HP does not come back (hunger {}: regeneration stops at 0 until it eats)", session.character().hunger);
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
	if (tile != from && !in_danger(m_zones, nav.map_name(), tile) && standable(*grid, nav, from, tile)) nav.walk_to(nav.map_name(), tile.x, tile.y, travel_pace::stroll);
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
	think(thought_kind::escape, session.account(), std::format("{} over after {:.0f} s: {} ({} HP{}{}{})", name(), (now - m_started_ms) / 1000.0,
		why, session.hp(), m_phase == phase::rest ? std::format(", from {}", m_hp_at_rest) : std::string(),
		m_mode == mode::escape ? std::format(", {} flight legs", m_flee_legs) : std::string(), m_recalled ? ", recalled" : ""));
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
