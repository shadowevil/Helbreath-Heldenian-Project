// bot_tasks_pvp.cpp: the fight with a player. Notes: bot_tasks_pvp.h.

#include "bot_tasks_pvp.h"
#include "bot_brain.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_magic.h"
#include "bot_planner.h"
#include "bot_survival.h"
#include "bot_thoughts.h"
#include "log.h"
#include <algorithm>
#include <cstdlib>
#include <format>
#include <limits>
#include <utility>

namespace hb::bot_host
{

constexpr int swing_jitter_min_ms = 40;     // as the hunt's: a click never lands on the exact frame
constexpr int swing_jitter_max_ms = 250;
constexpr int pickup_jitter_min_ms = 420;
constexpr int pickup_jitter_max_ms = 750;
constexpr bot_time replan_spacing_ms = 400;

pvp_fighter self_fighter(const bot_session& session)
{
	const bot_character& character = session.character();
	const std::string side = character.side();
	pvp_fighter self;
	// side() returns a std::string: the view must name a literal that outlives it
	self.side = side == "aresden" ? std::string_view("aresden") : side == "elvine" ? std::string_view("elvine") : std::string_view("none");
	self.pk = character.pk_count > 0;
	self.hunter = character.location.find("hunter") != std::string::npos;
	self.tile = session.navigation().position();
	return self;
}

pvp_fighter fighter_of(const seen_entity& player)
{
	return {player.side, player.pk, player.hunter, player.untouchable, player.tile};
}

bool in_own_party(const bot_session& session, const seen_entity& player)
{
	const auto& members = session.social().party.members();
	return !player.name.empty() && std::find(members.begin(), members.end(), player.name) != members.end();
}

pvp_verdict::type verdict_now(const task_context& context, const seen_entity& player)
{
	const map_info* map = context.data.world().find_map(context.session.navigation().map_name());
	return pvp_verdict_of(self_fighter(context.session), fighter_of(player), map, in_own_party(context.session, player));
}

bool player_swing_counts(const bot_session& session, const game_data& data, const seen_entity& player, bot_time now)
{
	const auto drop = session.last_hp_drop_ms();
	if (!session.character().poisoned && drop && !reached(now, *drop + bot_brain::attacked_window_ms)) return true;
	const map_info* map = data.world().find_map(session.navigation().map_name());
	return pvp_verdict_of(fighter_of(player), self_fighter(session), map, in_own_party(session, player)) != pvp_verdict::refused;
}

std::string describe_reading(const pvp_reading& reading)
{
	return std::format("level {} vs ~{}, gear {:.0f} vs {:.0f}, HP {:.0f}% vs ~{:.0f}%, {} vs {}", reading.me.level, reading.them.level, reading.me.gear,
		reading.them.gear, reading.me.hp_share * 100.0, reading.them.hp_share * 100.0, reading.me.side_count, reading.them.side_count);
}

pvp_reading read_odds(const task_context& context, const seen_entity& player, bot_time now)
{
	const bot_session& session = context.session;
	const bot_character& character = session.character();
	const navigator& nav = session.navigation();
	const pvp_settings& settings = context.config.pvp;
	const map_info* map = context.data.world().find_map(nav.map_name());
	pvp_reading reading;

	std::array<std::int16_t, 8> own_gear{};
	std::size_t worn = 0;
	for (const int slot : character.equipped_slots())
	{
		if (worn < own_gear.size()) own_gear[worn++] = static_cast<std::int16_t>(character.bag[static_cast<std::size_t>(slot)].item_id);
	}
	reading.me.level = std::max(character.level, 1);
	reading.me.gear = gear_value(context.data, own_gear);
	reading.me.hp_share = static_cast<double>(session.hp()) / std::max(character.max_hp, 1);
	reading.them.level = estimate_level(context.data, player.gear, character.level, map);
	reading.them.gear = gear_value(context.data, player.gear);
	reading.them.hp_share = estimate_hp_share(player.damage_since(now - settings.damage_window_ms), character.max_hp, character.level,
		reading.them.level);

	const std::string own_side = character.side();
	const tile_pos self = nav.position();
	for (const seen_entity* other : nav.view().players())
	{
		if (other->id == player.id) continue;
		if (chebyshev(other->tile, self) <= settings.numbers_radius && ((own_side != "none" && other->side == own_side && !other->pk) || in_own_party(session, *other)))
		{
			++reading.me.side_count;
		}
		// Their side: their town's players (an enemy's), or, for a criminal, other criminals: the bot's own side never helps one of its own
		// gone criminal
		else if (chebyshev(other->tile, player.tile) <= settings.numbers_radius
			&& ((other->side == player.side && other->side != own_side) || (player.pk && other->pk)))
		{
			++reading.them.side_count;
		}
	}
	const double memory = settings.grudge_memory_hours * 3600.0;
	const double play = context.brain.knowledge().play_seconds();
	if (const grudge_record* grudge = find_grudge(context.brain.knowledge().grudges(), player.name))
	{
		grudge_record now = *grudge;
		fade_grudge(now, play, memory);
		reading.wins = now.wins;
		reading.losses = now.kills;
	}
	reading.odds = pvp_odds(settings, reading.me, reading.them, reading.wins, reading.losses);
	return reading;
}

pvp_task::pvp_task(task_context& context, const seen_entity& target, kind why, std::string reason)
	: m_target(target.id)
	, m_name(target.name)
	, m_kind(why)
	, m_reason(std::move(reason))
	, m_target_hits(target.hits_taken)
	, m_seen_deaths(context.session.deaths())
{
}

std::string_view pvp_task::phase_name() const
{
	switch (m_phase)
	{
	case phase::approach: return "approach";
	case phase::fight:    return "fight";
	case phase::loot:     return "loot";
	}
	return "unknown";
}

void pvp_task::abandon(task_context& context, bot_time now, bool /*losing_fight*/)
{
	m_caster.abandon(context.session);
	note_end(context, false, now);   // the population drops a finished task too: noted once
}

void pvp_task::note_end(task_context& context, bool won, bot_time now)
{
	if (std::exchange(m_noted, true)) return;
	context.brain.note_pvp_end(m_name, won, now);
}

task_result pvp_task::finish(task_context& context, bot_time now, bool won, std::string_view why)
{
	m_caster.abandon(context.session);
	navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running) nav.cancel();
	think(thought_kind::pvp, context.session.account(), std::format("pvp with {} ends after {:.1f} s, {} swings: {}", m_name,
		(now - m_started_ms) / 1000.0, m_swings, why));
	note_end(context, won, now);
	return task_result::finished;
}

bool pvp_task::in_reach(tile_pos from, tile_pos target) const
{
	return m_by_spell ? in_cast_reach(from, target, m_cast_distance) : chebyshev(from, target) <= 1;
}

task_result pvp_task::update(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (session.current_state() != bot_session::state::in_game || session.dead()) return task_result::running;
	if (!m_started)
	{
		m_started = true;
		m_started_ms = now;
		m_approach_since_ms = now;
		m_next_odds_ms = now + context.config.pvp.scan_ms;
		m_cast_distance = random_between(context.random, context.config.magic.cast_distance_min, context.config.magic.cast_distance_max);
		think(thought_kind::pvp, session.account(), std::format("pvp: {} {} ({})", answering() ? "answers" : "attacks", m_name, m_reason));
	}
	if (session.deaths() != m_seen_deaths) return finish(context, now, false, "it died");
	if (m_caster.active())
	{
		const cast_outcome outcome = m_caster.update(session, context.config.magic, context.random, now);
		if (outcome == cast_outcome::released) m_last_blow_ms = now;
		else if (outcome != cast_outcome::none) context.brain.note_cast(outcome, now);
	}
	if (m_phase == phase::loot) return update_loot(context, now);

	navigator& nav = session.navigation();
	const pvp_settings& settings = context.config.pvp;
	const seen_entity* target = nav.view().find(m_target);
	// A swing landed when the target's hits rise soon after it (a swing sent may miss or be refused)
	if (target && target->hits_taken != m_target_hits)
	{
		if (target->hits_taken > m_target_hits && m_swing_sent_ms && !reached(now, *m_swing_sent_ms + settings.hit_landing_ms))
		{
			m_last_blow_ms = now;
			m_swing_sent_ms.reset();
		}
		m_target_hits = target->hits_taken;
	}
	if (const seen_death* death = nav.view().death_of(m_target); death && death->at_ms >= m_started_ms)
	{
		// The killing hit's damage entry comes with the death, the target gone from view: a swing just sent counts as it
		const bool landed = m_last_blow_ms && death->at_ms - *m_last_blow_ms <= settings.kill_credit_ms;
		const bool killing_swing = m_last_blow_ms && m_swing_sent_ms && death->at_ms - *m_swing_sent_ms <= settings.hit_landing_ms;
		const bool mine = landed || killing_swing;
		if (!mine) return finish(context, now, false, "someone else's blow killed it");
		note_end(context, true, now);
		think(thought_kind::pvp, session.account(), std::format("pvp: killed {} on {} ({},{}) after {} swings", m_name, nav.map_name(),
			death->tile.x, death->tile.y, m_swings));
		m_caster.abandon(session);
		m_death_tile = death->tile;
		m_death_ms = death->at_ms;
		m_loot_until_ms = now + settings.loot_window_ms;
		m_phase = phase::loot;
		return task_result::running;
	}
	if (!target) return finish(context, now, false, "out of sight");
	std::string why;
	if (!still_on(context, *target, now, why)) return finish(context, now, false, why);
	if (m_phase == phase::approach) update_approach(context, *target, now);
	else update_fight(context, *target, now);
	return task_result::running;
}

bool pvp_task::still_on(task_context& context, const seen_entity& target, bot_time now, std::string& why)
{
	const pvp_settings& settings = context.config.pvp;
	const personality& traits = context.brain.knowledge().traits();
	const pvp_verdict::type verdict = verdict_now(context, target);
	if (!verdict_accepted(settings, traits.aggression, verdict))
	{
		why = std::format("hitting it now is {}", pvp_verdict_name(verdict));
		return false;
	}
	if (reached(now, m_started_ms + static_cast<bot_time>(settings.max_fight_seconds) * 1000))
	{
		why = std::format("{} s are up", settings.max_fight_seconds);
		return false;
	}
	if (m_phase == phase::approach && reached(now, m_approach_since_ms + static_cast<bot_time>(settings.approach_timeout_seconds) * 1000))
	{
		why = std::format("not reached in {} s", settings.approach_timeout_seconds);
		return false;
	}
	if (m_kind == kind::cornered)
	{
		// No escape left, the odds do not end it; an attacker that stopped hitting it does (a ranged one must not drag it about)
		const bot_time memory = context.config.escape.attacker_memory_ms;
		if (hit_me_lately(target, now, memory) || !reached(now, m_started_ms + memory)) return true;
		why = std::format("cornered, and {} has not hit it for {} ms", m_name, memory);
		return false;
	}
	if (!reached(now, m_next_odds_ms)) return true;
	m_next_odds_ms = now + settings.scan_ms;
	const double odds = read_odds(context, target, now).odds;
	const double line = answering() ?pvp_line(settings, settings.answer_odds, traits.aggression, traits.caution)
		: start_line(settings, traits.aggression, traits.caution, context.brain.grudge_of(target.name));
	if (odds < line * settings.leave_odds_share)
	{
		why = std::format("the odds turned ({:.2f} against a line of {:.2f})", odds, line);
		return false;
	}
	return true;
}

void pvp_task::update_approach(task_context& context, const seen_entity& target, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (!m_by_spell && context.brain.knowledge().build() == build_kind::mage && context.brain.casting(context.session, now)) m_by_spell = true;
	const tile_pos from = nav.position();
	if (in_reach(from, target.tile))
	{
		if (nav.status() == task_status::running) nav.cancel();
		m_phase = phase::fight;
		return;
	}
	const bool walking = nav.status() == task_status::running;
	if (walking && m_walk_target_tile == target.tile) return;
	if (!reached(now, m_next_replan_ms) || nav.busy()) return;
	m_next_replan_ms = now + replan_spacing_ms;
	const map_grid* grid = context.world.maps.get(nav.map_name());
	if (!grid) return;
	// The free tile next to it nearest the bot (a caster stops at its distance on the way: in_reach is checked each tick)
	std::optional<tile_pos> goal;
	int goal_distance = std::numeric_limits<int>::max();
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const tile_pos tile{target.tile.x + dx, target.tile.y + dy};
			if ((dx == 0 && dy == 0) || !standable(*grid, nav, from, tile) || nav.view().blocked(tile.x, tile.y, now)) continue;
			if (const int distance = chebyshev(from, tile); distance < goal_distance)
			{
				goal = tile;
				goal_distance = distance;
			}
		}
	}
	if (goal && nav.walk_to(nav.map_name(), goal->x, goal->y, travel_pace::approach)) m_walk_target_tile = target.tile;
}

bool pvp_task::fight_by_spell(task_context& context, const seen_entity& target, bot_time now)
{
	bot_session& session = context.session;
	const magic_settings& magic = context.config.magic;
	if (m_caster.active())
	{
		if (m_caster.holding()) m_caster.aim(target.tile);
		return true;
	}
	if (!context.brain.casting(session, now))
	{
		m_by_spell = false;   // out of MP: its weapon from here (the brain's loadout puts one in hand)
		context.brain.hands_now();
		return false;
	}
	navigator& nav = session.navigation();
	if (!m_caster.free_hands(session, magic, context.data, now) || !nav.motion_ready(now)) return true;
	// A player's HP and resistance are not seen: the spell is chosen as for a monster of the HP the odds estimate (no area spell, d-159)
	const bot_character& character = session.character();
	npc_info as_target;
	as_target.hp_min = as_target.hp_max = std::max(character.max_hp * estimate_level(context.data, target.gear, character.level,
		context.data.world().find_map(nav.map_name())) / std::max(character.level, 1), 1);
	const auto choice = choose_attack_spell(magic, context.data, character, as_target, false);
	if (!choice) return true;   // no MP for one now: survival drinks, or casting() turns to the weapon
	if (!m_caster.begin(session, context.data, choice->magic_id, target.tile, target.id, now)) return true;
	const magic_info* spell = context.data.magic(choice->magic_id);
	hb::logger::debug<hb::log_channel::brain>("{}: pvp: casts {} at {} on ({},{})", session.account(), spell ? spell->name : "?", m_name, target.tile.x,
		target.tile.y);
	return true;
}

void pvp_task::update_fight(task_context& context, const seen_entity& target, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	if (!in_reach(nav.position(), target.tile) && !m_caster.holding())
	{
		m_approach_since_ms = now;   // it stepped away: a fresh approach time
		m_walk_target_tile.reset();
		m_phase = phase::approach;
		return;
	}
	if (session.character().combat_mode != true)
	{
		session.set_combat_mode(true);
		return;
	}
	if (m_by_spell && fight_by_spell(context, target, now)) return;
	if (m_caster.active() || !nav.motion_ready(now) || chebyshev(nav.position(), target.tile) > 1) return;
	const weapon_arm arm = weapon_of(context.data, session.character());
	const bot_time interval = arm.swing_ms + random_between(context.random, swing_jitter_min_ms, swing_jitter_max_ms);
	if (nav.attack(m_target, target.tile, interval) != motion_result::sent) return;
	m_swing_sent_ms = now;
	++m_swings;
	hb::logger::debug<hb::log_channel::brain>("{}: pvp: swing {} at {} on ({},{})", session.account(), m_swings, m_name, target.tile.x, target.tile.y);
}

task_result pvp_task::update_loot(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	if (nav.busy()) return task_result::running;   // a pickup's answers come before its confirm
	if (m_obtained_before)
	{
		const int gained = session.character().items_obtained - *m_obtained_before;
		m_picked += std::max(gained, 0);
		context.brain.note_items(std::max(gained, 0), 0);
		m_obtained_before.reset();
	}
	if (reached(now, m_loot_until_ms)) return finish(context, now, true, std::format("its kill, {} items picked up", m_picked));
	// Only what fell from its own victim: an item dropped on the death tile about the moment of the death (a player's drop names no source)
	const std::vector<ground_item>* stack = nav.view().items_at(m_death_tile);
	if (!stack) return task_result::running;   // drops may still come within the window
	const ground_item& top = stack->back();
	const bool victims = top.dropped && top.source_npc == 0 && std::abs(top.seen_ms - m_death_ms) <= world_view::drop_match_ms;
	if (!victims) return finish(context, now, true, std::format("its kill, {} items picked up; the rest is not the victim's", m_picked));
	if (judge_item(context.data, session.character(), top.item_id, top.count, context.brain.knowledge().traits().greed,
		is_caster(context.data, session.character(), context.brain.build()), session.refused_equips(), context.config.errands.loot).verdict == keep_verdict::leave)
	{
		context.brain.note_items(0, 1);
		return finish(context, now, true, std::format("its kill, {} items picked up; the next is not worth carrying", m_picked));
	}
	if (nav.position() != m_death_tile)
	{
		if (nav.status() == task_status::running || !reached(now, m_next_replan_ms)) return task_result::running;
		m_next_replan_ms = now + replan_spacing_ms;
		if (!nav.walk_to(nav.map_name(), m_death_tile.x, m_death_tile.y, travel_pace::approach)) return finish(context, now, true, "no path to its drop");
		return task_result::running;
	}
	m_obtained_before = session.character().items_obtained;
	const bot_time interval = random_between(context.random, pickup_jitter_min_ms, pickup_jitter_max_ms);
	if (nav.pick_up(interval) != motion_result::sent) m_obtained_before.reset();
	return task_result::running;
}

} // namespace hb::bot_host
