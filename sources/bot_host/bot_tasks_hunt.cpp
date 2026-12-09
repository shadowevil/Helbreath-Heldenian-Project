// bot_tasks_hunt.cpp: the hunt task. Notes: bot_tasks_hunt.h.

#include "bot_tasks_hunt.h"
#include "bot_brain.h"
#include "bot_errands.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_magic.h"
#include "bot_map.h"
#include "bot_reports.h"
#include "bot_routes.h"
#include "bot_spots.h"
#include "bot_survival.h"
#include "bot_thoughts.h"
#include "game/action/attack_reach.h"
#include "game/action/cast_range.h"
#include "item/item_enums.h"
#include "log.h"
#include <algorithm>
#include <format>
#include <limits>
#include <numeric>
#include <utility>

namespace hb::bot_host
{

namespace item_ids = hb::shared::item;

constexpr int roam_tile_tries = 40;
constexpr int roam_crowd_tries = 30;       // of them, the tries that pass over a tile with a crowd round it (HH-0740); the rest take any
constexpr bot_time arrival_check_ms = 2000;  // the arrival at the spot is checked this often
constexpr int centre_search_tiles = 4;     // a walk to the spot's centre takes a standable tile this near it
constexpr int walk_away_slack = 3;               // walking away outside the spot looks this much past the distance it wants
constexpr std::size_t walk_away_tries = 5;      // ... and tries this many of the tiles it found
constexpr int pickup_jitter_min_ms = 120;
constexpr int pickup_jitter_max_ms = 450;
constexpr bot_time replan_spacing_ms = 400;
constexpr bot_time ignore_lost_ms = 15000;
constexpr bot_time ignore_courtesy_ms = 60000;
constexpr bot_time ignore_gave_up_ms = 60000;
constexpr bot_time loot_tile_timeout_ms = 8000;   // to reach one loot tile and empty it
constexpr bot_time too_fast_rest_ms = 5000;        // after leaving a target on timing refusals
constexpr bot_time loot_settle_ms = 1500;         // after a kill, how long a drop may still come before the loot is given up
constexpr bot_time pack_reject_log_ms = 5000;     // one "passes over" line this often at most (scans come every 500 ms)
constexpr bot_time pack_sample_ms = 1000;         // the attackers next to it are sampled once a second in a fight

bool sheathe_now(const hunt_settings& settings, double sociability, double caution, std::optional<bot_time> idle_since_ms, bot_time now,
	const threat_count& threat, bool in_danger_zone)
{
	if (!settings.sheathe_between_fights || sociability < 1.0 - settings.sheathe_share || !idle_since_ms) return false;
	if (threat.engaged() > 0 || in_danger_zone) return false;
	return reached(now, *idle_since_ms + static_cast<bot_time>(settings.sheathe_idle_ms * (1.0 + caution)));
}

critical_arm critical_arm_of(int weapon_class, int item_id)
{
	namespace type = hb::shared::action::attack_type;
	namespace wc = item_ids::weapon_class;
	constexpr int storm_bringer_item = 845;   // fixed: the server's storm_bringer_id (combat_manager.cpp)
	// fixed: the server's skill per class (check_attack_type): 5 open hand, 7 short sword, 8 long sword, 9 fencing, 10 axe, 14 hammer, 21 wand
	switch (weapon_class)
	{
	case wc::none:        return {type::open_hand_critical, 5};
	case wc::dagger:
	case wc::short_sword: return {type::short_sword_critical, 7};
	case wc::fencing:     return {type::fencing_critical, 9};
	case wc::long_sword:  return {item_id == storm_bringer_item ? type::storm_blade_critical : type::long_sword_critical, 8};
	case wc::axe:         return {type::axe_critical, 10};
	case wc::hammer:      return {type::hammer_critical, 14};
	case wc::wand:        return {type::wand_critical, 21};
	default:              return {};   // a bow: a bot never shoots one
	}
}

critical_arm critical_arm_of(const game_data& data, const bot_character& character)
{
	const int item_id = equipped_weapon(data, character);
	const item_info* info = item_id != 0 ? data.item(item_id) : nullptr;
	if (item_id != 0 && !info) return {};   // a weapon the data does not know: no guess at its class
	return critical_arm_of(info ? info->weapon_class : item_ids::weapon_class::none, item_id);
}

critical_verdict judge_critical(const hunt_settings& rules, const critical_arm& arm, const bot_character& character, const critical_fight& fight)
{
	return judge_critical(rules, arm, character, character.super_attack_left, fight);
}

int critical_ledger::charges(int server_count)
{
	if (server_count != seen)
	{
		seen = server_count;
		unanswered = 0;
	}
	return std::max(server_count - unanswered, 0);
}

critical_verdict judge_critical(const hunt_settings& rules, const critical_arm& arm, const bot_character& character, int charges,
	const critical_fight& fight)
{
	if (!rules.critical_strikes) return {false, false, "off"};
	if (arm.attack_type == 0 || arm.skill < 0 || arm.skill >= static_cast<int>(character.skill_mastery.size())) return {false, false, "no critical for the weapon"};
	if (character.skill_mastery[static_cast<std::size_t>(arm.skill)] < 100) return {false, false, "weapon skill under 100"};
	if (charges <= 0) return {false, false, "no charges"};
	if (fight.swings_left <= rules.critical_easy_swings) return {false, true, "dies in a few swings anyway"};
	if (fight.emergency) return {true, true, "emergency"};
	if (charges <= rules.critical_reserve) return {false, true, "reserve kept"};
	if (fight.boss) return {true, true, "boss"};
	if (rules.critical_hp > 0 && fight.hp_mid >= rules.critical_hp) return {true, true, "hard: high HP"};
	if (rules.critical_kill_seconds > 0.0 && fight.expected_kill_s >= rules.critical_kill_seconds) return {true, true, "hard: long to kill"};
	if (rules.critical_risk > 0.0 && fight.risk >= rules.critical_risk) return {true, true, "dangerous"};
	return {false, true, "easy prey"};
}

bool critical_after_slip(const critical_verdict& verdict, int spare, critical_slip& slip, const wits& wit, std::mt19937& random,
	std::string_view account)
{
	if (!verdict.judged) return false;
	if (!std::exchange(slip.rolled, true) && wit.slips(random))
	{
		if (verdict.use)
		{
			slip.forget = true;
			wit.note(account, "critical", std::format("forgets its criticals at a target that wants them ({})", verdict.why));
		}
		else if (spare > 0)
		{
			slip.waste = wit.count(random, spare);
			wit.note(account, "critical", std::format("wastes {} critical(s) on a target that needs none ({})", slip.waste, verdict.why));
		}
	}
	if (verdict.use) return !slip.forget;
	if (slip.waste <= 0 || spare <= 0) return false;
	--slip.waste;
	return true;
}

std::string npc_name(const game_data& data, int config_id)
{
	const npc_info* npc = data.npc(config_id);
	return npc ? npc->name : std::format("npc config {}", config_id);
}

static std::string item_name(const game_data& data, int item_id)
{
	const item_info* item = data.item(item_id);
	return item ? item->name : std::format("item {}", item_id);
}

hunt_task::hunt_task(task_context& context, hunting_spot spot, bot_time duration_ms, int depth, bool gate_dropped)
	: m_depth(depth)
	, m_spot(std::move(spot))
	, m_gate_dropped(gate_dropped)
	, m_duration_ms(duration_ms)
	, m_seen_deaths(context.session.deaths())
	, m_cannot_carry_before(context.session.character().cannot_carry)
{
}

void hunt_task::set_prey_gate(fighter& me, const travel_settings& settings, bool gate_dropped)
{
	if (!gate_dropped) apply_prey_gate(me, settings);
}

std::unique_ptr<hunt_task> hunt_task::defend(task_context& context, const leg_bounds& walk_bounds, bool cornered)
{
	const navigator& nav = context.session.navigation();
	const tile_pos at = nav.position();
	hunting_spot round{nav.map_name(), at.x - defend_radius, at.y - defend_radius, 2 * defend_radius + 1, 2 * defend_radius + 1, -1, 0};
	auto task = std::make_unique<hunt_task>(context, std::move(round), defend_duration_ms);
	task->m_defend = true;
	task->m_cornered = cornered;
	task->m_walk_bounds = walk_bounds;
	return task;
}

std::string_view hunt_task::phase_name() const
{
	switch (m_phase)
	{
	case phase::starting: return "starting";
	case phase::travel:   return "travel";
	case phase::roam:     return "roam";
	case phase::pause:    return "pause";
	case phase::approach: return "approach";
	case phase::fight:    return "fight";
	case phase::back_off: return "back off";
	case phase::pit:      return "pit";
	case phase::loot:     return "loot";
	case phase::ending:   return "ending";
	}
	return "unknown";
}

task_result hunt_task::update(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (session.dead() && m_visit_since_ms && !m_death_exp)
	{
		m_death_exp = context.data.total_exp(session.character().level, session.character().exp);   // before the death's exp loss lands
	}
	if (session.current_state() != bot_session::state::in_game || session.dead()) return task_result::running;
	if (m_visit_since_ms) m_visit_min_hp = std::min(m_visit_min_hp, session.hp());
	if (m_phase == phase::starting)
	{
		m_started_ms = now;
		m_end_ms = now + m_duration_ms;
		if (m_defend)
		{
			think(thought_kind::fight, session.account(), std::format("defends itself on {} ({},{}) at {} HP{}", m_spot.map,
				session.navigation().position().x, session.navigation().position().y, session.hp(),
				m_cornered ? ", cornered (no flight leg): fights what hits it whatever the odds" : ""));
		}
		else
		{
			think(thought_kind::spot, session.account(), std::format("hunt at {} ({},{} {}x{}, {} x{}) for {} min", m_spot.map, m_spot.x, m_spot.y,
				m_spot.width, m_spot.height, npc_name(context.data, m_spot.npc_config_id), m_spot.max_mobs, m_duration_ms / 60000));
		}
		begin(context, now);
	}
	if (session.deaths() != m_seen_deaths)
	{
		// Restarted somewhere else: whatever it was fighting is gone; back to the spot
		m_seen_deaths = session.deaths();
		close_visit(context, now, visit_end::died);
		think(thought_kind::spot, session.account(), std::format("hunt goes on after death {}; back to {}", m_seen_deaths, m_spot.map));
		forget_area(context);
		begin(context, now);
	}
	else if (session.navigation().map_name() != m_map)
	{
		const bool on_spot_map = session.navigation().map_name() == m_spot.map;
		if (!on_spot_map) close_visit(context, now, visit_end::normal);   // through a door, or recalled, away from it
		forget_area(context);   // a door on the way: kills and loot of the last map are out of reach
		// Back through a door onto the spot's map mid-hunt: a new visit (travel's arrival opens its own)
		if (on_spot_map && m_phase != phase::travel && m_phase != phase::ending && !begin_visit(context, now)) return task_result::running;
	}
	if (m_caster.active()) on_cast(context, m_caster.update(session, context.config.magic, context.random, now), now);
	feed_cast_trace(context, now);
	refresh_route_dangers(context, now);   // on the way and at the spot alike (HH-0773)
	check_leave(context, now);             // in any phase (HH-0791): a lethal mark closing waits for no pause
	// Whatever took the phase from a pit (a retreat, a hazard or box-in walk, a death, a door, a drop) ended it: one exit for all (HH-0748)
	if (m_pit.active && m_phase != phase::pit) end_pit(context, now, "another rule took over", true);
	// A heal stands still to its release; a pit's held cast is re-aimed by update_pit
	if (m_caster.holding() && m_phase != phase::fight && m_phase != phase::pit) return task_result::running;
	log_pack_summary(context, now, false);
	settle_flight(context, now);
	if (m_leave_after_flight && session.navigation().status() != task_status::running)
	{
		// The packs drove it off: a bad visit (fled), so the spot does not look well hunted; then it wraps up as on a stop
		m_leave_after_flight = false;
		m_leaving = true;
		close_visit(context, now, visit_end::fled);
		think(thought_kind::spot, session.account(), std::format("leaves {}: broke off from {} packs in {} s", m_spot.key(), m_disengages.size(),
			context.config.pack.disengage_window_seconds));
	}
	// Travel too (HH-0695): a unit closing on a bot on its way to the spot is walked away from before it strikes
	const bool watching = m_phase != phase::ending && m_phase != phase::starting;
	if (watching && check_hazard(context, now)) return task_result::running;
	// A ring closing round it (HH-0697): wherever it fights or stands at the spot, never on a walk already under way
	// A back-off's hold at the wall or corridor tile it chose for its few sides is left alone
	const bool walking = session.navigation().status() == task_status::running;
	const bool at_ground = m_phase == phase::approach || m_phase == phase::fight || m_phase == phase::loot
		|| m_phase == phase::pause || ((m_phase == phase::roam || m_phase == phase::pit) && !walking);
	if (!at_ground)
	{
		// A walk or a wait is no box: the recall's clock starts over, and a later box-in gets its own read
		m_boxed_since_ms.reset();
		m_boxed_recalled = false;
	}
	if (at_ground && check_boxed_recall(context, now)) return task_result::running;
	if (at_ground && check_box_in(context, now)) return task_result::running;

	switch (m_phase)
	{
	case phase::travel:   return update_travel(context, now);
	case phase::roam:     update_roam(context, now); break;
	case phase::pause:    update_pause(context, now); break;
	case phase::approach: update_approach(context, now); break;
	case phase::fight:    update_fight(context, now); break;
	case phase::back_off: update_back_off(context, now); break;
	case phase::pit:      update_pit(context, now); break;
	case phase::loot:     update_loot(context, now); break;
	case phase::ending:   return update_ending(context, now);
	case phase::starting: break;
	}
	return task_result::running;
}

bool hunt_task::wrapping_up(bot_time now) const
{
	return m_stop_requested || m_leaving || reached(now, m_end_ms);
}

bool hunt_task::grace_over(bot_time now)
{
	if (!wrapping_up(now)) return false;
	if (!m_wrap_since_ms) m_wrap_since_ms = now;
	return reached(now, *m_wrap_since_ms + stop_grace_ms);
}

void hunt_task::give_up_unkillable(task_context& context, bot_time now, const seen_entity& target)
{
	const tile_pos tile = target.tile;
	const auto earlier = m_ignored.find(m_target);
	if (earlier == m_ignored.end() || earlier->second.life != m_target_life || !earlier->second.overrun_noted)   // once an entry's life (HH-0736)
	{
		const overrun_fight fight = fight_summary(context, target);
		// Only a monster that outlived the damage it could take, or took none from attacks that landed, is a finding; short of that the
		// fight was slow (HH-0755). Damage and healing both count from the pick
		const hunt_settings& rules = context.config.hunt;
		const npc_info* info = context.data.npc(m_target_config);
		const int needed = info ? unkillable_damage(*info, now - m_target_picked_ms, rules.unkillable_damage_share) : 0;
		const std::string name = npc_name(context.data, m_target_config);
		if (unkillable_finding(fight, needed, rules.unkillable_zero_damage_attacks))
		{
			report_candidate(context.session.account(), "unkillable", std::format("{} ({}) at ({},{}) not dead after {:.0f} s of fighting (expected "
				"{:.1f} s); left, not taken again for {} min{}", name, m_target, tile.x, tile.y, fought_ms(now) / 1000.0, m_expected_kill_s,
				unkillable_ignore_ms / 60000, overrun_fight_text(fight)), "does it heal, or is the kill-time estimate wrong for it");
		}
		else
		{
			hb::logger::debug<hb::log_channel::brain>("{}: a slow fight, no unkillable report: {} ({}) not dead after {:.0f} s (expected {:.1f} s) "
				"with {} damage since the pick, short of the {} it could outlive{}", context.session.account(), name, m_target,
				fought_ms(now) / 1000.0, m_expected_kill_s, fight.damage, needed, overrun_fight_text(fight));
		}
	}
	drop_target(context, now, unkillable_ignore_ms, give_up::overrun, "it does not die");
	roam(context, now, tile, retreat_distance);
}

overrun_fight hunt_task::fight_summary(const task_context& context, const seen_entity& target) const
{
	// What it sent and what came back (HH-0755): a mode or a refusal the host can see shows here
	const bot_character& character = context.session.character();
	const auto casts = [&](cast_outcome outcome) { return m_target_casts[static_cast<std::size_t>(outcome)]; };
	overrun_fight fight;
	fight.combat_mode = character.combat_mode_text();
	fight.by_spell = m_by_spell;
	fight.fists = weapon_of(context.data, character).item_id == 0;
	fight.swings = m_swings;
	fight.casts = m_casts;
	fight.landed = casts(cast_outcome::landed);
	fight.fizzled = casts(cast_outcome::fizzled);
	fight.interrupted = casts(cast_outcome::interrupted);
	fight.unanswered = casts(cast_outcome::unpaid) + casts(cast_outcome::refused) + casts(cast_outcome::abandoned);
	fight.hits = std::max(target.hits_taken - m_pick_hits, 0);   // a view entry made afresh restarts its counts
	fight.damage = std::max(target.damage_taken - m_pick_damage, 0);
	fight.dry = m_dry_swings;
	fight.dry_limit = m_dry_limit;
	fight.step_backs = m_precast_step_backs;
	fight.no_attack_exits = m_no_attack_exits;
	fight.refused = std::max(motions_refused(context.session.navigation()) - m_refused_at_pick, 0);
	return fight;
}

bool hunt_task::hands_outpace(task_context& context, const seen_entity& target) const
{
	const npc_info* info = context.data.npc(target.config_id);
	if (!info) return true;
	bot_session& session = context.session;
	const bot_character& character = session.character();
	const hands_step hands = caster_hands(context.data, character, hands_mode::melee, session.refused_equips(), &context.config.errands.loot);
	const int item = hands.equip >= 0 ? character.bag[static_cast<std::size_t>(hands.equip)].item_id : equipped_weapon(context.data, character);
	const weapon_arm arm = arm_of(context.data, character, item);
	fighter hands_fighter;
	hands_fighter.damage_per_swing = arm.damage;
	hands_fighter.swing_ms = arm.swing_ms;
	return outpaces_regen(fighter_damage_per_second(hands_fighter), *info, context.config.hunt.min_damage_over_regen);
}

void hunt_task::turn_from_casting(task_context& context, const seen_entity& target, bot_time weapon_ms, std::string_view why, bot_time now)
{
	m_interrupts_in_row = 0;
	m_cut_off_run = 0;
	if (!hands_outpace(context, target) && !hits_me(context, target, now))
	{
		const tile_pos tile = target.tile;
		drop_target(context, now, ignore_gave_up_ms, give_up::outpaced, std::format("{}, and its weapon would hurt it slower than it heals", why));
		roam(context, now, tile, retreat_distance);
		return;
	}
	m_by_spell = false;
	if (weapon_ms > 0)
	{
		context.brain.weapon_until(now + weapon_ms);
		hb::logger::debug<hb::log_channel::brain>("{}: turns to its weapon at {} ({}) for {} s: {}", context.session.account(),
			npc_name(context.data, m_target_config), m_target, weapon_ms / 1000, why);
	}
	else context.brain.hands_now();
}

int hunt_task::motions_refused(const navigator& nav)
{
	const auto& rejected = nav.total_stats().rejected;
	return std::accumulate(rejected.begin(), rejected.end(), 0);
}

void hunt_task::forget_area(task_context& context)
{
	abandon_cast(context);
	m_map = context.session.navigation().map_name();
	m_target = 0;
	m_kills.clear();
	m_loot_skipped.clear();
	m_left_drops.clear();
	m_gold_failed.clear();
	m_loot_tile.reset();
	m_ignored.clear();
	m_fought_ms.clear();
	m_lost_places.clear();
	m_losses.clear();
	m_recentre = false;
	m_detour_slips.clear();
	m_chaser_noticed_ms.reset();
	// The packs of the last place are not here (a death or another map)
	m_wary_until_ms = 0;
	m_crowded_since_ms.reset();
	m_packed_since_ms.reset();
	m_crowd_quiet_ms.reset();
	m_pack_quiet_ms.reset();
	m_hold_until_ms.reset();
	m_box_since_ms.reset();
	m_box_quiet_ms.reset();
	m_box_closed = false;
	m_box_counted = false;
	m_fight_max_adjacent = 0;
	m_leave_after_flight = false;   // a death or a door ended the flight: no fled visit for it
	m_flight_pending = false;
	m_hazard_walk = false;
	m_ring_walk_since_ms.reset();   // a walk-out that stalled here says nothing about the next ring
	m_ring_walk_stalled = false;
}

bot_time hunt_task::fought_ms(bot_time now) const
{
	// From its first swing: walking up to it (and failing to) is no fighting
	const auto earlier = m_fought_ms.find(m_target);
	const bool same = earlier != m_fought_ms.end() && earlier->second.life == m_target_life;   // not an earlier monster of its id
	return (same ? earlier->second.ms : 0) + (m_first_swing_ms ? now - *m_first_swing_ms : 0);
}

bool hunt_task::too_hurt(const task_context& context) const
{
	return should_retreat(context.session.hp(), context.session.character().max_hp, context.brain.knowledge().traits().caution, 0);
}

void hunt_task::begin(task_context& context, bot_time now)
{
	const bot_character& character = context.session.character();
	// The spawn areas too strong for it on the spot's map, and the kinds of its mix that would kill it fast (HH-0669)
	m_zones = danger_zones(context.data, {m_spot.map}, character.level, character.max_hp);
	m_zone_configs = dangerous_kinds(context.data, m_spot, character.level, character.max_hp);
	for (const danger_zone& zone : m_zones) m_zone_configs.push_back(zone.npc_config_id);
	m_map = context.session.navigation().map_name();
	m_prey_seen_ms = now;
	m_last_hp = context.session.hp();
	m_travel_answer = false;
	m_travel_hit_since_ms.reset();
	if (m_defend)
	{
		// Out of a hostile unit's zone first (a step aside, HH-0695), else its attacker when it can beat it, else away from it
		if (!check_hazard(context, now)) on_hit_idle(context, now);
		else if (m_phase == phase::starting) m_phase = phase::roam;   // a step still out: the walk out starts next tick, the start runs once
		return;
	}
	// What it expects there now, before it looks (HH-0792): the arrival's look compares the present with it
	m_expected = context.brain.expect_spot(context.session, m_spot, now);
	m_present_looked = false;
	if (context.session.navigation().map_name() != m_spot.map)
	{
		m_route.start(m_spot.map, enemy_town_of(character.location));
		m_phase = phase::travel;
		return;
	}
	if (!begin_visit(context, now)) return;
	roam(context, now);
}

task_result hunt_task::update_travel(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (wrapping_up(now) && !nav.busy())
	{
		if (nav.status() == task_status::running) nav.cancel();   // a stop does not wait for the walk to the spot
		m_phase = phase::ending;
		return task_result::running;
	}
	// A monster hitting it on the way is answered (HH-0703: 32 s and 7 potions of a door walk under a helhound's spells): fought when it
	// can beat it, else walked away from; only what hits it, never prey it passes. An HP fall nothing explains within the grace (poison)
	// walks on
	note_hit(context);
	if (m_hit_pending && !nav.busy())
	{
		if (!hitter_in_view(context, now))
		{
			// The damage may come before the spell that names its caster (HH-0703 review): the fall is kept a moment for it
			if (!m_travel_hit_since_ms) m_travel_hit_since_ms = now;
			if (reached(now, *m_travel_hit_since_ms + context.config.hunt.travel_hit_grace_ms))
			{
				m_hit_pending = false;
				m_travel_hit_since_ms.reset();
			}
		}
		else
		{
			m_hit_pending = false;
			m_travel_hit_since_ms.reset();
			if (nav.status() == task_status::running) nav.cancel();
			m_travel_answer = true;
			m_prey_seen_ms = now;   // the walk there is no want of prey
			on_hit_idle(context, now);
			return task_result::running;
		}
	}
	switch (m_route.update(nav, context.world.world, context.config.travel, context.session.level(), now, &context.brain.shared()))
	{
	case route_walker::result::running: return task_result::running;
	case route_walker::result::failed:
		m_failure = std::format("cannot reach {}: {}", m_spot.map, m_route.failure());
		// A trip to the spot's part of its map (its doors onto itself, HH-0762) that failed books the spot as begin_visit books one no door
		// leads to, so the next choice does not send it the same way again
		if (m_route.has_goal_tiles()) context.brain.note_spot_visit(m_spot, context.config.travel.unreachable_seconds, 0.0, 0, 0, 0, false, false);
		return task_result::failed;
	case route_walker::result::arrived: break;
	}
	m_prey_seen_ms = now;
	if (!begin_visit(context, now)) return task_result::running;
	roam(context, now);
	return task_result::running;
}

bool hunt_task::begin_visit(task_context& context, bot_time now)
{
	if (m_defend || m_visit_since_ms) return true;
	const bot_session& session = context.session;
	const bot_character& character = session.character();
	const map_grid* grid = context.world.maps.get(m_spot.map);
	const tile_pos here = session.navigation().position();
	switch (arrival_at_spot(context.world.world, grid, here, m_spot))
	{
	case spot_arrival::visit:
		break;
	case spot_arrival::by_doors:
		// Behind the map's doors onto itself (dglv2's regions, HH-0762): a route takes them to the spot's part of the map first
		m_route.start(m_spot.map, enemy_town_of(character.location), spot_sample_tiles(*grid, m_spot));
		m_phase = phase::travel;
		return false;
	case spot_arrival::unreachable:
		// A part of the map no walk or door leads to (dglv2's pockets): the ranking refuses these (HH-0759), so this is the backstop for
		// a door to the initial point or a bot moved since it chose; booked as a long visit with nothing, so the estimate drops
		report_candidate(session.account(), "unreachable_spot", std::format("spot {} cannot be reached from ({},{}); booked as {} s with no exp",
			m_spot.key(), here.x, here.y, context.config.travel.unreachable_seconds),
			"should the catalogue drop this spot");
		context.brain.note_spot_visit(m_spot, context.config.travel.unreachable_seconds, 0.0, 0, 0, 0, false, false);
		m_phase = phase::ending;
		return false;
	}
	m_visit_since_ms = now;
	m_visit_exp = context.data.total_exp(character.level, character.exp);
	m_visit_kills = m_kill_count;
	m_visit_gold = character.gold();
	m_visit_potions = count_for(context.data, character, item_use::health);
	m_visit_found_prey = false;
	m_visit_boxed = false;
	m_visit_arrival_hp = m_visit_min_hp = session.hp();
	m_visit_breaks = 0;
	m_arrived = false;
	m_recentre = false;
	m_exit_door.reset();
	m_next_exit_door_ms = now;   // the exit plan is made at arrival (HH-0791)
	context.brain.note_visit_open(m_spot);
	return true;
}

void hunt_task::close_visit(task_context& context, bot_time now, visit_end end)
{
	if (!m_visit_since_ms) return;
	const bot_character& character = context.session.character();
	const double seconds = (now - *m_visit_since_ms) / 1000.0;
	// A death's exp loss is the death's: the exp counted is what it had when the death was first seen
	const std::uint64_t exp_now = m_death_exp ? *m_death_exp : context.data.total_exp(character.level, character.exp);
	const double exp = exp_now > m_visit_exp ? static_cast<double>(exp_now - m_visit_exp) : 0.0;
	const int potions = std::max(m_visit_potions - count_for(context.data, character, item_use::health), 0);
	const bool died = end == visit_end::died;
	m_visit_since_ms.reset();
	m_death_exp.reset();
	const std::uint64_t gold_now = character.gold();
	note_visit_rates(context.session.account(), character.level, m_spot.map, seconds / 60.0, exp,   // the spot's map: a fled bot is elsewhere
		gold_now > m_visit_gold ? static_cast<double>(gold_now - m_visit_gold) : 0.0);
	// A death is a whole bad end. A flight or a ring closed (or nearly) round it counts only when it cost HP, and break-offs only in
	// numbers (HH-0730: any flight counted, and 92% of visits ended badly); a ring still ends the "went well" run (HH-0697)
	const int max_hp = character.max_hp;
	const int lowest_hp = std::min(m_visit_min_hp, context.session.hp());
	const double hp_lost_share = hp_lost_since(m_visit_arrival_hp, lowest_hp, max_hp);
	const double bad_end = bad_end_amount(context.config.travel, died, end == visit_end::fled || m_visit_boxed, hp_lost_share, m_visit_breaks);
	context.brain.note_spot_visit(m_spot, seconds, exp, m_kill_count - m_visit_kills, died ? 1 : 0, potions,
		m_visit_found_prey && end == visit_end::normal && !m_visit_boxed, bad_end);
	if (end == visit_end::fled) context.brain.note_flight(m_spot);
}

void hunt_task::abandon(task_context& context, bot_time now, bool losing_fight)
{
	log_pack_summary(context, now, true);   // an escape's hunt is the one most worth measuring
	close_visit(context, now, losing_fight ? visit_end::fled : visit_end::dropped);
}

void hunt_task::check_leave(task_context& context, bot_time now)
{
	// A wrap-up for supplies or the clock still turns into a risk leave: a lethal mark closing waits for no walk out
	if (m_defend || m_risk_leave || check_exit(context, now) || m_leaving) return;
	if ((m_phase != phase::roam && m_phase != phase::pause) || !reached(now, m_next_drain_check_ms)) return;
	const travel_settings& travel = context.config.travel;
	m_next_drain_check_ms = now + static_cast<bot_time>(travel.drain_check_seconds) * 1000;
	const bot_session& session = context.session;
	const bot_character& character = session.character();
	std::string_view why;
	if (!map_admits_level(context.world.world, m_spot.map, character.level, travel.level_band_margin))
	{
		why = "its level is leaving the map's band";
	}
	else
	{
		why = drained(travel, m_depth, count_for(context.data, character, item_use::health), context.brain.can_recall(session),
			count_for(context.data, character, item_use::food), character.hunger);
	}
	if (why.empty()) return;
	m_leaving = true;
	think(thought_kind::spot, session.account(), std::format("leaves {} ({} doors deep): {}", m_spot.key(), m_depth, why));
}

std::optional<escape_door> hunt_task::exit_door(const task_context& context) const
{
	const bot_session& session = context.session;
	const navigator& nav = session.navigation();
	return context.brain.refuge_door(context, {nav.map_name(), nav.position(), session.level(), context.home_town,
		enemy_town_of(session.character().location), context.config.risk.exit_door_max_tiles});
}

exit_plan hunt_task::current_exit(const task_context& context, bot_time now) const
{
	const risk_settings& rules = context.config.risk;
	const bot_time lock_left = context.brain.survival().recall_lock_left(now);
	exit_options options;
	// A scroll the ending would read: one lock too long to wait out (leaving_recall_step) is no recall now
	options.recall = !m_recall_tried && context.brain.can_recall(context.session) && lock_left <= context.config.escape.recall_lock_wait_max_ms;
	options.lock_left_ms = lock_left;
	options.read_ms = rules.recall_read_ms;
	if (m_exit_door) options.door_tiles = chebyshev(m_exit_door->tile, context.session.navigation().position());   // from where it stands now
	options.run_step_ms = context.config.movement.run_step_interval_ms;
	options.walk_tiles = rules.exit_door_max_tiles;
	return plan_exit(options);
}

bool hunt_task::check_exit(task_context& context, bot_time now)
{
	const bot_session& session = context.session;
	const navigator& nav = session.navigation();
	const bool at_spot = m_visit_since_ms && m_phase != phase::travel && m_phase != phase::starting && m_phase != phase::ending
		&& nav.map_name() == m_spot.map;
	if (!at_spot) return false;
	const risk_settings& rules = context.config.risk;
	if (reached(now, m_next_exit_door_ms))
	{
		m_exit_door = exit_door(context);
		m_next_exit_door_ms = now + rules.exit_refresh_ms;
	}
	const exit_plan plan = current_exit(context, now);
	const bot_knowledge& knowledge = context.brain.knowledge();
	const auto rate = [&](const threat_mark& mark)
	{
		const npc_info* info = context.data.npc(mark.config_id);
		return info ? mark_damage_rate(*info, knowledge.monster(mark.config_id), rules.learned_hit_samples) : 0.0;
	};
	const std::optional<tile_pos> exit_tile = plan.way == exit_way::door && m_exit_door ? std::optional<tile_pos>(m_exit_door->tile) : std::nullopt;
	const threat_memory& threats = context.brain.threats();
	const exit_verdict verdict = exit_check(session.hp(), exit_threats(threats, m_spot.map, nav.position(), exit_tile, now, rules, m_gate_dropped,
		rate), plan, rules);
	if (!verdict.leave) return false;
	m_leaving = true;
	m_risk_leave = true;
	m_exit_plan = plan;
	close_visit(context, now, visit_end::fled);   // driven off by what would kill it: a flight, a bad end only when it cost HP
	// The map is not chosen again at once: a door leave must not walk straight back into what it left (ping-pong)
	if (verdict.why == "contact coming") context.brain.note_exit_cool_off(m_spot.map, now);
	const threat_mark* mark = threats.find(m_spot.map, verdict.mark);
	think(thought_kind::spot, session.account(), std::format("leaves {} by {} ({:.1f} s out): {}, {} ({}) at ({},{}), {} HP, margin {:.1f} s, "
		"the run's damage {:.0f}", m_spot.key(), exit_way_name(plan.way), plan.exit_seconds, verdict.why,
		mark ? npc_name(context.data, mark->config_id) : std::string("a mark"), verdict.mark, mark ? mark->tile.x : 0, mark ? mark->tile.y : 0,
		session.hp(), verdict.margin, verdict.run_damage));
	if (plan.way != exit_way::walk) m_phase = phase::ending;   // the scroll while the lock is down, or the door, now: no wrap-up walk
	return true;
}

bool hunt_task::door_before_ending(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	if (!m_door_leave_from.empty())
	{
		// The run goes on until another map, its walk ends (refused, stalled or arrived without the teleport) or risk.exit_door_seconds
		const bool on_way = nav.status() == task_status::running || nav.busy();
		const bool in_time = !reached(now, m_door_leave_since_ms + static_cast<bot_time>(context.config.risk.exit_door_seconds) * 1000);
		if (nav.map_name() == m_door_leave_from && on_way && in_time) return true;
		if (nav.map_name() != m_door_leave_from) m_recall_tried = true;   // through: no scroll read on the far side
		else if (!in_time)
		{
			hb::logger::log<hb::log_channel::brain>("{}: the run for the exit door off {} took {} s: given up", session.account(), m_door_leave_from,
				context.config.risk.exit_door_seconds);
		}
		m_door_leave_from.clear();
		return false;
	}
	if (!m_risk_leave || m_door_leave_tried || m_defend || nav.map_name() != m_spot.map) return false;   // a recall took it away already
	m_door_leave_tried = true;
	const auto door = exit_door(context);
	if (!door || !nav.go_through_door(door->dest_map, travel_pace::flee)) return false;
	m_door_leave_from = nav.map_name();
	m_door_leave_since_ms = now;
	think(thought_kind::escape, session.account(), std::format("runs for the door to {} at ({},{}), {} tiles off, from ({},{}) at {} HP to leave {}",
		door->dest_map, door->tile.x, door->tile.y, door->tiles, nav.position().x, nav.position().y, session.hp(), m_spot.map));
	return true;
}

bool hunt_task::recall_before_ending(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (m_recall_sent_ms)
	{
		// The teleport moves it (a new placement), or the wait runs out (refused, or the scroll was not read)
		return session.placements() == m_recall_placements
			&& !reached(now, *m_recall_sent_ms + static_cast<bot_time>(context.config.travel.recall_wait_ms));
	}
	const travel_settings& travel = context.config.travel;
	if (m_recall_tried || m_defend || !(m_stop_requested || m_leaving) || !reads_leaving_recall(m_risk_leave, m_depth, travel)) return false;
	if (count_for(context.data, session.character(), item_use::recall) == 0) return false;
	survival_guard& guard = context.brain.survival();
	switch (leaving_recall_step(guard.recall_lock_left(now), context.config.escape.recall_lock_wait_max_ms))
	{
	case leaving_recall::skip:
		m_recall_tried = true;   // the lock has too long to run: the hunt ends where it stands
		return false;
	case leaving_recall::wait:
		return true;
	case leaving_recall::read:
		break;
	}
	m_recall_placements = session.placements();
	if (!m_recall_try_since_ms) m_recall_try_since_ms = now;
	if (!guard.use_recall(session, context.data, now))
	{
		// A use out or its pause: next tick, but not for ever (no slot to read, a refused send)
		if (!recall_try_expired(*m_recall_try_since_ms, now, context.config.escape.recall_try_max_ms)) return true;
		m_recall_tried = true;
		return false;
	}
	m_recall_tried = true;   // one try: a refused read ends the hunt where it stands
	m_recall_sent_ms = now;
	hb::logger::log<hb::log_channel::brain>("{}: reads a recall scroll to leave {} ({} doors deep)", session.account(), m_spot.map, m_depth);
	return true;
}

void hunt_task::note_arrival(task_context& context, bot_time now)
{
	if (m_defend || !m_visit_since_ms || !reached(now, m_next_arrival_check_ms)) return;
	m_next_arrival_check_ms = now + arrival_check_ms;
	const navigator& nav = context.session.navigation();
	if (nav.map_name() != m_spot.map) return;
	if (tiles_from_spot(m_spot, nav.position()) <= std::max(context.config.hunt.leash_tiles, 1)) m_arrived = true;
	if (m_arrived && !m_present_looked) look_at_present(context, now);
}

void hunt_task::look_at_present(task_context& context, bot_time now)
{
	m_present_looked = true;
	const explore_settings& rules = context.config.explore;
	const travel_settings& travel = context.config.travel;
	const place_present present = context.brain.present_at_spot(context.session, m_spot, now);
	const std::vector<surprise_finding> findings = surprises_of(m_expected, present, rules);
	const int free_players = free_crowd_players(travel, crowd_tolerance(context.brain.knowledge().traits().sociability));
	const bool replan = !m_leaving && crowd_replans(m_expected, present, free_players, travel.crowd_penalty, rules);
	think(thought_kind::spot, context.session.account(), describe_present(m_spot.key(), m_expected, present, findings, replan),
		findings.empty() ? hb::logger::level::debug : hb::logger::level::log);
	if (!replan) return;
	// Booked as a visit of its seconds and exp; the spot cools off, and once back the next choice expects this crowd, so it is not
	// re-planned again
	m_leaving = true;
	context.brain.note_crowd_leave(m_spot, now);
}

bool hunt_task::walk_to_centre(task_context& context)
{
	navigator& nav = context.session.navigation();
	const map_grid* grid = context.world.maps.get(m_spot.map);
	if (!grid || nav.map_name() != m_spot.map) return false;
	const tile_pos from = nav.position();
	const tile_pos centre{m_spot.x + m_spot.width / 2, m_spot.y + m_spot.height / 2};
	const tile_filter avoid = [zones = m_zones, hazards = nav.hazards(), map = m_spot.map](int x, int y)
	{
		return in_danger(zones, map, {x, y}) || in_hazard(hazards, {x, y});
	};
	for (int radius = 0; radius <= centre_search_tiles; ++radius)
	{
		for (int dy = -radius; dy <= radius; ++dy)
		{
			for (int dx = -radius; dx <= radius; ++dx)
			{
				if (std::max(std::abs(dx), std::abs(dy)) != radius) continue;
				const tile_pos tile{centre.x + dx, centre.y + dy};
				if (chebyshev(from, tile) < 3 || avoid(tile.x, tile.y) || !m_walk_bounds.keeps(from, tile) || !standable(*grid, nav, from, tile)) continue;
				if (nav.walk_to(m_spot.map, tile.x, tile.y, travel_pace::travel, avoid)) return true;
			}
		}
	}
	return false;
}

void hunt_task::refresh_route_dangers(task_context& context, bot_time now)
{
	const travel_settings& rules = context.config.travel;
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	const std::string map = nav.map_name();
	// Another map at once: arriving clears the navigator's areas, and the first walk from the door must have them
	const bool new_map = map != m_route_dangers_map;
	if (!rules.route_shun || (!new_map && !reached(now, m_route_dangers_ms + rules.route_shun_refresh_ms))) return;
	// On arrival again a hazard refresh later: by then bot_brain::update_hazards has fed the threat memory what stands in view here
	m_route_dangers_ms = new_map ? now - rules.route_shun_refresh_ms + bot_brain::hazard_refresh_ms : now;
	m_route_dangers_map = map;
	// The kinds it would not fight rested, and where the threat memory's lethal marks are by now (HH-0788): kept through the escape
	// that ends a hunt and a door's round trip, which the hunt's own list was not
	const bot_character& character = session.character();
	const auto refused = [&](int config_id) { return context.brain.refuses_rested(session, config_id, now); };
	const std::vector<tile_pos> seen_tiles = context.brain.threats().predicted_lethal(map, now, context.config.risk.predict_max_steps,
		m_gate_dropped);
	const bot_knowledge& knowledge = context.brain.knowledge();
	nav.set_route_dangers(route_danger_zones(rules, context.data, map, character.level, refused, &knowledge.deaths(), knowledge.play_seconds(), seen_tiles),
		route_shun_rules{.expansions = static_cast<std::size_t>(rules.route_shun_expansions), .area_factor = rules.route_shun_area_factor,
			.max_stretch = rules.route_shun_max_stretch, .slack_tiles = rules.route_shun_slack_tiles,
			.fail_memory_ms = static_cast<bot_time>(rules.route_shun_fail_seconds) * 1000, .drop_tiers = rules.route_shun_drop_tiers});
}

void hunt_task::roam(task_context& context, bot_time now, std::optional<tile_pos> away_from, int min_from, const std::vector<tile_pos>& shun,
	int clear_tiles)
{
	navigator& nav = context.session.navigation();
	m_idle_hp = context.session.hp();
	if (m_travel_answer && !away_from)
	{
		resume_travel(context, now);   // the hit on the way is answered: on to the spot, never a roam for prey here (HH-0703)
		return;
	}
	const tile_pos from = nav.position();
	const travel_pace pace = away_from ? travel_pace::flee : travel_pace::travel;   // walking away under attack is an escape
	const map_grid* grid = context.world.maps.get(m_spot.map);
	if (grid && nav.map_name() == m_spot.map)
	{
		// A wrong turn on the way keeps out of the danger zones too (HH-0688), out of the hostile units' zones (HH-0695) and clear of the
		// monsters shunned (HH-0686); the filter holds its own copies
		const tile_filter avoid = [zones = m_zones, hazards = nav.hazards(), map = m_spot.map, shun, clear_tiles](int x, int y)
		{
			return in_danger(zones, map, {x, y}) || in_hazard(hazards, {x, y}) || near_any({x, y}, shun, clear_tiles);
		};
		// Back to the middle after repeated losses out of sight (HH-0740); a walk that cannot start falls through to the roam
		if (m_recentre && !away_from)
		{
			m_recentre = false;
			if (walk_to_centre(context))
			{
				m_phase = phase::roam;
				return;
			}
		}
		const hunt_settings& hunt_rules = context.config.hunt;
		const std::vector<tile_pos> players = away_from ? std::vector<tile_pos>{} : nav.view().player_tiles();
		for (int attempt = 0; attempt < roam_tile_tries; ++attempt)
		{
			const tile_pos tile{m_spot.x + random_between(context.random, 0, m_spot.width - 1), m_spot.y + random_between(context.random, 0,
				m_spot.height - 1)};
			if (chebyshev(from, tile) < 3 || avoid(tile.x, tile.y) || !m_walk_bounds.keeps(from, tile) || !standable(*grid, nav, from, tile)) continue;
			// Another part of the spot when players crowd this one (HH-0740); the last tries take any
			if (attempt < roam_crowd_tries && players_near(players, tile, hunt_rules.crowd_radius_tiles) >= hunt_rules.crowd_players) continue;
			// Walking away goes a bounded way, never across the map with what hits it behind it (HH-0701)
			if (away_from && (chebyshev(*away_from, tile) < min_from || !within_flee_reach(from, tile, context.config.hunt.flee_walk_max_tiles))) continue;
			if (nav.walk_to(m_spot.map, tile.x, tile.y, pace, avoid))
			{
				m_phase = phase::roam;
				return;
			}
		}
	}
	// Walking away and the spot is too small or too far, or on another map (a hit on the way, HH-0703): any tile round the bot, out of
	// the danger zones (never stand still under attack)
	if (away_from)
	{
		if (walk_away(context, *away_from, min_from, min_from + walk_away_slack, pace, shun, clear_tiles, m_walk_bounds))
		{
			m_phase = phase::roam;
			return;
		}
		hb::logger::debug<hb::log_channel::brain>("{}: nowhere to walk away to from ({},{})", context.session.account(), from.x, from.y);
	}
	pause(context, now);
}

void hunt_task::resume_travel(task_context& context, bot_time now)
{
	m_travel_answer = false;
	navigator& nav = context.session.navigation();
	if (nav.map_name() != m_spot.map)
	{
		if (nav.status() == task_status::running && !nav.busy()) nav.cancel();
		m_route.start(m_spot.map, enemy_town_of(context.session.character().location));
		m_phase = phase::travel;
		m_travel_hit_since_ms.reset();   // a stamp from before the answer must not drop this leg's first hit
		return;
	}
	// The answer's walk crossed onto the spot's map: the visit opened at the door (update), so the hunt goes on there
	if (!begin_visit(context, now)) return;
	roam(context, now);
}

bool hunt_task::walk_away(task_context& context, tile_pos away_from, int min_from, int reach, travel_pace pace, const std::vector<tile_pos>& shun,
	int clear_tiles, const leg_bounds& bounds, const map_info* keep_out)
{
	navigator& nav = context.session.navigation();
	const map_grid* grid = context.world.maps.get(nav.map_name());
	if (!grid) return false;
	const tile_pos from = nav.position();
	const std::string map = nav.map_name();
	auto tiles = walk_away_tiles(from, away_from, min_from, reach,
		[&](tile_pos tile)
		{
			return !in_danger(m_zones, map, tile) && !near_any(tile, shun, clear_tiles) && bounds.keeps(from, tile)
				&& !attack_spell_refused_at(keep_out, tile) && standable(*grid, nav, from, tile);   // standable: no hazard tile
		});
	std::shuffle(tiles.begin(), tiles.end(), context.random);
	// Tiles out of the route dangers first (HH-0773: a flight into 2ndmiddle's middle met more helhounds); the zone it stands in aside
	const std::vector<danger_zone> round = zones_to_round(nav.route_dangers(), map, from, {});
	std::stable_partition(tiles.begin(), tiles.end(), [&](tile_pos tile) { return !in_danger(round, map, tile); });
	for (std::size_t attempt = 0; attempt < std::min<std::size_t>(tiles.size(), walk_away_tries); ++attempt)
	{
		if (nav.walk_to(map, tiles[attempt].x, tiles[attempt].y, pace)) return true;
	}
	return false;
}

void hunt_task::retreat(task_context& context, bot_time now, tile_pos from_target)
{
	const bot_session& session = context.session;
	think(thought_kind::fight, session.account(), std::format("retreats from {} ({}) at {} of {} HP after {} swings",
		npc_name(context.data, m_target_config), m_target, session.hp(), session.character().max_hp, m_swings));
	drop_target(context, now, ignore_gave_up_ms, give_up::retreat, "retreat");
	roam(context, now, from_target, retreat_distance);
}

void hunt_task::pause(task_context& context, bot_time now)
{
	m_idle_hp = context.session.hp();
	const double scale = context.brain.knowledge().traits().pause_scale;
	const int seconds = chance(context.random, 0.15) ? random_between(context.random, 5, 15) : random_between(context.random, 1, 5);
	m_pause_until_ms = now + static_cast<bot_time>((seconds * 1000 + random_between(context.random, 0, 999)) * scale);
	m_phase = phase::pause;
}

void hunt_task::update_roam(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	note_arrival(context, now);
	if (wrapping_up(now))
	{
		// Wrapping up, it still turns on what hits it when it can beat it (HH-0701: a leaving mage walked 59 s with a chaser behind it)
		if (answer_chaser(context, now, false)) return;
	}
	// A player's trade or party request holds it (HH-0670): no new fight, so its weapon can stay away
	else if (reached(now, m_next_scan_ms) && !context.brain.social_hold(now))
	{
		m_next_scan_ms = now + scan_interval_ms;
		if (scan(context, now))
		{
			m_idle_since_ms.reset();
			return;
		}
		if (go_for_free_gold(context, now)) return;
	}
	note_hit(context);   // a hit mid-walk is kept for the walk's end
	maybe_sheathe(context, now);
	if (nav.status() == task_status::running)
	{
		// A stop does not wait for a plain walk; a flight (a break-off, a walk out of a ring) runs out first, or the hunt ends where the
		// pack stands (HH-0697: the leave's wrap-up cancelled a break-off 31 ms in, and the bot was boxed in where it stopped)
		if (wrapping_up(now) && !nav.busy() && nav.pace() != travel_pace::flee) nav.cancel();
		return;
	}
	if (take_hit(context) && !wrapping_up(now))
	{
		on_hit_idle(context, now);
		return;
	}
	// A defence ends once it has walked away untouched, never while a ring holds round it (HH-0697 review: a walk-out that failed)
	if ((m_defend || wrapping_up(now)) && !nav.busy() && !(m_defend && ringed()))
	{
		if (!m_defend && chaser_holds_ending(context, now)) return;
		m_phase = phase::ending;
		return;
	}
	pause(context, now);
}

bool hunt_task::answer_chaser(task_context& context, bot_time now, bool force)
{
	notice_chaser(context, now);
	if (!chaser_answer_due(m_chaser_noticed_ms, m_chaser_late_ms, now) || context.brain.social_hold(now)) return false;
	if (!force && !reached(now, m_next_scan_ms)) return false;
	m_next_scan_ms = now + scan_interval_ms;
	if (!scan(context, now)) return false;
	m_idle_since_ms.reset();
	return true;
}

bool hunt_task::chaser_holds_ending(task_context& context, bot_time now)
{
	if (answer_chaser(context, now, true)) return true;
	// A slip's late turn is waited out before the hunt ends: it reacts late, never not at all
	return m_chaser_noticed_ms && !chaser_answer_due(m_chaser_noticed_ms, m_chaser_late_ms, now);
}

void hunt_task::notice_chaser(task_context& context, bot_time now)
{
	if (m_defend || m_chaser_noticed_ms) return;
	const bot_session& session = context.session;
	// A monster's hit only (HH-0701 review): the scan fights monsters, a player's hit is the pvp step's
	const bot_time memory_ms = context.config.escape.attacker_memory_ms;
	bool monster_hit = monster_attacks_me(session, now, memory_ms);
	for (const seen_entity* npc : session.navigation().view().npcs())
	{
		if (monster_hit) break;
		monster_hit = hit_me_lately(*npc, now, memory_ms);
	}
	if (!monster_hit) return;
	// One decision a wrap-up: a slip turns late (d-182; intelligence 1 draws nothing)
	m_chaser_noticed_ms = now;
	const wits wit = context.brain.mind();
	const hunt_settings& hunt = context.config.hunt;
	const double late_size = wit.grow(hunt.chaser_slip_mild, hunt.chaser_slip_gross);
	m_chaser_late_ms = wit.slips(context.random) ? static_cast<bot_time>(hunt.chaser_late_ms * late_size) : 0;
	const navigator& nav = session.navigation();
	think(thought_kind::fight, session.account(), std::format("hit at {}/{} HP while the hunt wraps up ({}); answers what hits it when it can "
		"beat it{}", session.hp(), session.character().max_hp, nav.status() == task_status::running ? "walking" : "standing",
		m_chaser_late_ms > 0 ? std::format(", {} ms late", m_chaser_late_ms) : std::string()));
	if (m_chaser_late_ms > 0) wit.note(session.account(), "chaser", std::format("turns {} ms late at {} HP", m_chaser_late_ms, session.hp()));
}

void hunt_task::update_pause(task_context& context, bot_time now)
{
	note_arrival(context, now);
	const bool held = m_defend && ringed();   // a ringed defence stays open (HH-0697 review)
	if (wrapping_up(now) && !held)
	{
		if (context.session.navigation().busy()) return;
		if (!m_defend && chaser_holds_ending(context, now)) return;   // what hits it is answered first (HH-0701 review)
		m_phase = phase::ending;
		return;
	}
	if (take_hit(context))
	{
		on_hit_idle(context, now);   // never stand still under attack
		return;
	}
	if (m_defend)
	{
		// Nothing hits it now (the attacker is dead or left behind): the defence is over, once no ring holds round it
		if (!context.session.navigation().busy() && !held) m_phase = phase::ending;
		return;
	}
	if (m_travel_answer)
	{
		// The hit on the way is answered (HH-0703): on to the spot, no prey taken here
		if (!context.session.navigation().busy()) resume_travel(context, now);
		return;
	}
	if (reached(now, m_next_scan_ms) && !context.brain.social_hold(now))
	{
		m_next_scan_ms = now + scan_interval_ms;
		if (scan(context, now))
		{
			m_idle_since_ms.reset();
			return;
		}
		if (go_for_free_gold(context, now)) return;
	}
	maybe_sheathe(context, now);
	// At hunger 0 nothing regenerates and the brain would choose no rest: it stands here as before rather than wander between hunts
	// A mage with free hands heals by spell between fights (a weapon in hand would make the server refuse it)
	if (cast_on_self(context, heal_to_cast(context.config.magic, context.data, context.session.character(), context.session.hp()), now)) return;
	if (m_hurt_since_ms && !too_hurt(context)) m_hurt_since_ms.reset();   // healed (a scan skipped for the swing budget does not clear it)
	if (m_hurt_since_ms && !m_defend && context.session.character().hunger != 0 && reached(now, *m_hurt_since_ms + hurt_pause_limit_ms))
	{
		// Standing at the spot heals it no faster than a rest away from the prey: the brain chooses next (a rest, HH-0666)
		think(thought_kind::spot, context.session.account(), std::format("too hurt to hunt for {} s at {}/{} HP; the hunt ends",
			hurt_pause_limit_ms / 1000, context.session.hp(), context.session.character().max_hp));
		m_phase = phase::ending;
		return;
	}
	if (reached(now, m_prey_seen_ms + no_prey_timeout_ms))
	{
		// Nothing to hunt here for a while (others clear it, or it does not spawn what the table says): let the brain choose again
		think(thought_kind::spot, context.session.account(), std::format("no prey at {} ({},{}) for {} s; the hunt ends", m_spot.map, m_spot.x,
			m_spot.y, no_prey_timeout_ms / 1000));
		m_phase = phase::ending;
		return;
	}
	if (reached(now, m_pause_until_ms)) roam(context, now);
}

engagement hunt_task::engagement_of(const task_context& context, const seen_entity& npc) const
{
	engagement seen;
	seen.player_since_ms = npc.player_since_ms;
	seen.player_last_ms = npc.player_last_ms;
	seen.player_id = npc.player_id;
	seen.damaged_ms = npc.damaged_ms;
	seen.own_id = context.session.navigation().view().own_id();
	if (npc.id == m_target)
	{
		seen.own_first_swing_ms = m_first_swing_ms;
		// Damage beyond its own swings is a player sign too (it names no player): the earlier start and the later sign count
		if (m_extra_since_ms && (!seen.player_since_ms || *m_extra_since_ms < *seen.player_since_ms))
		{
			seen.player_since_ms = m_extra_since_ms;
			seen.player_id = 0;
		}
		if (m_extra_last_ms && (!seen.player_last_ms || *m_extra_last_ms > *seen.player_last_ms)) seen.player_last_ms = m_extra_last_ms;
	}
	for (const tile_pos tile : context.session.navigation().view().player_tiles())
	{
		if (chebyshev(tile, npc.tile) <= 1) seen.player_adjacent = true;
	}
	return seen;
}

bool hunt_task::attacks_me(const seen_entity& npc, tile_pos self, bot_time now, bot_time memory_ms)
{
	return npc.swung_ms && now - *npc.swung_ms <= memory_ms && npc.swung_at == self && chebyshev(npc.tile, self) <= 1;
}

bool hunt_task::hits_me(const task_context& context, const seen_entity& npc, bot_time now) const
{
	const bot_time memory_ms = context.config.escape.attacker_memory_ms;
	return attacks_me(npc, context.session.navigation().position(), now, memory_ms) || hit_me_lately(npc, now, memory_ms);
}

bool hunt_task::should_retreat_now(const task_context& context, const seen_entity& target, bot_time now) const
{
	// Cornered there is nowhere to retreat to (HH-0712 part 2): it fights on; the escape ends the defence once a flight leg opens
	if (m_cornered) return false;
	// The target's best hit and the rest of the threat round the bot
	const npc_info* info = context.data.npc(target.config_id);
	const int threat = (info ? info->max_damage : 0)
		+ threat_round(context.session, context.data, now, context.config.escape.attacker_memory_ms, target.id);
	return should_retreat(context.session.hp(), context.session.character().max_hp, context.brain.knowledge().traits().caution, threat);
}

void hunt_task::on_hit_idle(task_context& context, bot_time now)
{
	// Hit while not fighting: fight back when it can, else walk on, away from whatever hits it. A walk out of a ring walks on: a new walk
	// away on each hit would start it over (HH-0736)
	if (walking_out_of_ring(context, now, context.session.navigation().free_sides(now) == 0) || scan(context, now)) return;
	const bot_session& session = context.session;
	const navigator& nav = session.navigation();
	const hunt_settings& rules = context.config.hunt;
	const seen_entity* hitter = hitter_in_view(context, now);
	const npc_info* info = hitter ? context.data.npc(hitter->config_id) : nullptr;
	// Past its search range, so it does not walk straight up again (HH-0703: a helhound looks 7 tiles, the old walk was 6)
	const int walk_tiles = hitter_walk_tiles(rules.defend_retreat_tiles, info ? info->target_search_range : 0);
	// One the scan judged and would not take; in a defence or on the way, any while it cannot fight (too hurt, out of mana, a give-up);
	// never one held off by the swing budget
	const bool rejected = hitter && m_rejected_hitter == hitter->id;
	if (hitter && counts_as_unbeatable(rejected && m_rejected_judged, (rejected && !m_rejected_judged) || !m_scan_held.empty(), m_defend || m_travel_answer))
	{
		answer_unbeatable(context, *hitter, rejected ? m_rejected_why : m_scan_held, walk_tiles, now);
	}
	// Whatever hit it last, next to it or from range (HH-0693); with no attacker seen, any way off
	const tile_pos away = last_attacker(session, context.data, now, context.config.escape.attacker_memory_ms).value_or(nav.position());
	hb::logger::debug<hb::log_channel::brain>("{}: hit while not fighting at {} HP; walks {} tiles off", session.account(), session.hp(), walk_tiles);
	roam(context, now, away, walk_tiles);
}

const seen_entity* hunt_task::hitter_in_view(const task_context& context, bot_time now) const
{
	const world_view& view = context.session.navigation().view();
	if (const seen_entity* rejected = m_rejected_hitter != 0 ? view.find(m_rejected_hitter) : nullptr; rejected && hits_me(context, *rejected, now))
	{
		return rejected;
	}
	const seen_entity* latest = nullptr;
	bot_time latest_ms = 0;
	for (const seen_entity* npc : view.npcs())
	{
		if (!hits_me(context, *npc, now)) continue;
		const bot_time at = std::max(npc->hit_me_ms.value_or(0), npc->swung_ms.value_or(0));
		if (!latest || at > latest_ms)
		{
			latest = npc;
			latest_ms = at;
		}
	}
	return latest;
}

void hunt_task::answer_unbeatable(task_context& context, const seen_entity& hitter, std::string_view why, int walk_tiles, bot_time now)
{
	const hunt_settings& rules = context.config.hunt;
	const bot_session& session = context.session;
	unbeatable_hits& episode = context.brain.unbeatable();
	const bool fresh = note_unbeatable_hit(episode, now, rules.unbeatable_hit_window_ms);
	const std::string name = npc_name(context.data, hitter.config_id);
	if (fresh && rules.unbeatable_hitter_escape)
	{
		// A slip (d-182) runs late: it takes more hits first, one for a bright bot, up to unbeatable_slip_max_hits for a new player;
		// intelligence 1 draws nothing
		const wits wit = context.brain.mind();
		if (wit.slips(context.random))
		{
			episode.slip_hits = wit.count(context.random, rules.unbeatable_slip_max_hits);
			wit.note(session.account(), "unbeatable", std::format("takes {} more hits from {} ({}) before it runs", episode.slip_hits, name, hitter.id));
		}
	}
	const int distance = chebyshev(session.navigation().position(), hitter.tile);
	if (!unbeatable_escape_due(rules.unbeatable_hitter_escape, episode, rules.unbeatable_hits_before_escape))
	{
		if (fresh)
		{
			think(thought_kind::fight, session.account(), std::format("hit by {} ({}) from {} tiles at {}/{} HP and will not fight it ({}); walks {} "
				"tiles off", name, hitter.id, distance, session.hp(), session.character().max_hp, why, walk_tiles));
		}
		return;
	}
	// The brain runs it (wants_escape) unless an escape just ran; then the walk away goes on and the next hit asks again. Driven off on the
	// way with no visit open, the spot goes with the ask: the escape books it as fled when it runs (bot_brain::escape_task)
	const bool on_route = m_travel_answer && !m_visit_since_ms;
	context.brain.ask_escape(now, std::format("{} ({}) hit it {} times from {} tiles and it will not fight it ({})", name, hitter.id, episode.hits,
		distance, why), on_route ? std::optional<hunting_spot>(m_spot) : std::nullopt);
	hb::logger::debug<hb::log_channel::brain>("{}: asks for an escape from {} ({}) after {} hits ({}){}", session.account(), name, hitter.id,
		episode.hits, why, on_route ? " on its way to the spot" : "");
}

bool hunt_task::check_hazard(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (m_hazard_walk)
	{
		if (nav.status() == task_status::running) return true;   // walking out: no scan, no fight until it is out
		m_hazard_walk = false;
		// A walk out that took no step (HH-0697 review): the next try waits, rather than a new walk and thought every tick
		if (!flight_walked(nav.task_stats().steps_confirmed)) m_hazard_retry_ms = now + context.config.escape.leg_retry_ms;
	}
	if (!reached(now, m_hazard_retry_ms)) return false;
	const hazard_settings& rules = context.config.hazard;
	const tile_pos from = nav.position();
	const bool travelling = m_phase == phase::travel;
	const auto flight = plan_hazard_flight(nav.hazards(), from, rules.flee_slack_tiles, rules.closing_buffer_tiles, !m_defend && !travelling);
	if (!flight) return false;
	if (nav.busy()) return true;   // a step or swing still out: the walk starts at its answer
	const hazard_zone& zone = flight->zone;
	const bot_session& session = context.session;
	end_pit(context, now, "a hostile unit is near", true);   // the held cast dropped and the pit counted before the walk (HH-0748)
	if (m_target != 0) drop_target(context, now, ignore_lost_ms, give_up::lost, "a hostile unit is near");
	// On the way to the spot: a doorway walked for through the zone (no way round) is refused a while, so the route waits rather than
	// send it the same way in again; a unit merely closing near a clear path refuses nothing and the route goes on after the walk out
	if (travelling) nav.refuse_goals();
	if (!walk_away(context, zone.centre, flight->min_from, flight->min_from + walk_away_slack, travel_pace::flee))
	{
		m_hazard_retry_ms = now + context.config.escape.leg_retry_ms;
		hb::logger::debug<hb::log_channel::brain>("{}: no tile out of the zone of {} ({}) from ({},{})", session.account(),
			npc_name(context.data, zone.config_id), zone.id, from.x, from.y);
		return false;
	}
	m_hazard_walk = true;
	if (!travelling) m_phase = phase::roam;   // a route to the spot goes on from where the walk out ends (route_walker plans again)
	m_idle_hp = session.hp();
	think(thought_kind::hazard, session.account(), std::format("keeps out of {} ({}) at ({},{}): {} tiles off, its zone {} tiles{}; walks away",
		npc_name(context.data, zone.config_id), zone.id, zone.centre.x, zone.centre.y, chebyshev(from, zone.centre), zone.radius,
		zone.closing ? ", closing in" : ""));
	if (flight->counts) count_flight_if_walked(nav);   // driven off again and again, it leaves the spot as after the packs' break-offs
	return true;
}

void hunt_task::count_flight_if_walked(const navigator& nav)
{
	m_flight_pending = true;
	m_flight_serial = nav.task_serial();
}

void hunt_task::settle_flight(const task_context& context, bot_time now)
{
	const navigator& nav = context.session.navigation();
	if (!m_flight_pending || (nav.task_serial() == m_flight_serial && nav.status() == task_status::running)) return;
	m_flight_pending = false;
	// Replaced by another task, its steps are unknown: not counted (a flight that went nowhere never drives it off the spot)
	if (nav.task_serial() == m_flight_serial && flight_walked(nav.task_stats().steps_confirmed)) note_flight(context, now);
}

void hunt_task::note_flight(const task_context& context, bot_time now)
{
	const pack_settings& rules = context.config.pack;
	const bot_time window_ms = static_cast<bot_time>(rules.disengage_window_seconds) * 1000;
	std::erase_if(m_disengages, [now, window_ms](bot_time at) { return now - at > window_ms; });
	m_disengages.push_back(now);
	if (m_visit_since_ms) ++m_visit_breaks;
	// It leaves once the walk away is done (a wrap-up now would cancel it inside the danger)
	if (!m_leaving && static_cast<int>(m_disengages.size()) >= rules.disengage_leave_count) m_leave_after_flight = true;
}

void hunt_task::check_weapon(task_context& context, bot_time now)
{
	if (!reached(now, m_next_weapon_check_ms)) return;
	m_next_weapon_check_ms = now + weapon_check_ms;
	bot_session& session = context.session;
	const bool caster = is_caster(context.data, session.character(), context.brain.build());   // its hands are the brain's (HH-0687)
	if (!caster && equipped_weapon(context.data, session.character()) == 0)
	{
		if (const int slot = usable_weapon_slot(context.data, session.character(), session.refused_equips()); slot >= 0)
		{
			session.equip_item(slot);
			return;
		}
		if (session.first_no_weapon_notice())
		{
			hb::logger::warn<hb::log_channel::brain>("{}: no usable weapon (broken or none); hunts bare-handed at {:.1f} damage a hit until it "
				"can repair or buy one (B5)", session.account(), fist_damage(session.character().stats.str));
		}
	}
	const int better = gear_upgrade_slot(context.data, session.character(), session.refused_equips(), context.config.errands.loot, caster);
	if (better < 0) return;
	const item_slot& slot = session.character().bag[static_cast<std::size_t>(better)];
	if (session.equip_item(better))
	{
		hb::logger::log<hb::log_channel::brain>("{}: equips {}{} (slot {}), better than what it wears", session.account(), item_name(context.data, slot.item_id),
			attribute_note(slot), better);
	}
}

bool hunt_task::waits_for_mana(task_context& context, bot_time now)
{
	const magic_settings& magic = context.config.magic;
	bot_session& session = context.session;
	if (m_defend || !magic.wait_for_mana || !context.brain.out_of_mana(session, now))
	{
		if (m_mana_wait_since_ms && !m_mana_wait_over) context.brain.note_idle(session, "mana", *m_mana_wait_since_ms, now);   // a cap's end counted it
		m_mana_wait_since_ms.reset();
		m_mana_wait_over = false;
		return false;
	}
	if (monster_attacks_me(session, now, context.config.escape.attacker_memory_ms)) return false;
	const bot_character& character = session.character();
	if (!m_mana_wait_since_ms)
	{
		m_mana_wait_since_ms = now;
		hb::logger::log<hb::log_channel::brain>("{}: out of mana at {}/{} MP; waits for it between fights", session.account(), character.mp,
			character.max_mp);
	}
	if (m_mana_wait_over) return false;
	if (!reached(now, *m_mana_wait_since_ms + static_cast<bot_time>(magic.mana_wait_max_seconds) * 1000)) return true;
	m_mana_wait_over = true;
	context.brain.note_idle(session, "mana", *m_mana_wait_since_ms, now);
	hb::logger::log<hb::log_channel::brain>("{}: waited {} s for its mana at {}/{} MP; hunts with its weapon until it is back", session.account(),
		magic.mana_wait_max_seconds, character.mp, character.max_mp);
	return false;
}

void hunt_task::note_hit(const task_context& context)
{
	const int hp = context.session.hp();
	if (hp < m_idle_hp) m_hit_pending = true;
	m_idle_hp = hp;
	if (m_hit_pending) m_idle_since_ms.reset();   // a hit is no idle time: the sheathe delay starts again after it
}

void hunt_task::maybe_sheathe(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	if (m_defend || m_hit_pending || session.character().combat_mode == false) return;
	if (!m_idle_since_ms) m_idle_since_ms = now;
	const auto& traits = context.brain.knowledge().traits();
	const navigator& nav = session.navigation();
	const threat_count threat = count_threat(pack_of(context, now), nav.position());
	const bool danger_near = in_danger(m_zones, nav.map_name(), nav.position())
		|| in_hazard(nav.hazards(), nav.position(), context.config.hazard.closing_buffer_tiles);
	if (!sheathe_now(context.config.hunt, traits.sociability, traits.caution, m_idle_since_ms, now, threat, danger_near))
	{
		return;
	}
	if (session.set_combat_mode(false)) hb::logger::debug<hb::log_channel::brain>("{}: idle between fights; puts its weapon away", session.account());
}

bool hunt_task::take_hit(const task_context& context)
{
	note_hit(context);
	return std::exchange(m_hit_pending, false);
}

bool hunt_task::scan(task_context& context, bot_time now)
{
	const bot_session& session = context.session;
	const navigator& nav = session.navigation();
	const map_grid* grid = context.world.maps.get(nav.map_name());
	m_rejected_hitter = 0;
	m_scan_held = {};
	if (!grid) return false;
	check_weapon(context, now);
	std::erase_if(m_ignored, [now](const auto& entry) { return reached(now, entry.second.until_ms); });
	if (!reached(now, m_too_fast_rest_until_ms)) return false;   // the server's swing budget refills first
	// Boxed in (HH-0697): the attacker next to it with the least HP left is the way out, however hurt it is and whatever it is worth
	const bool boxed = nav.free_sides(now) == 0;
	if (walking_out_of_ring(context, now, boxed))
	{
		m_prey_seen_ms = now;   // a walk out of a ring is no want of prey, and no pick cuts it short (HH-0736)
		return false;
	}
	if (too_hurt(context) && !boxed && !m_cornered)
	{
		m_prey_seen_ms = now;   // resting is not a want of prey
		if (!m_hurt_since_ms) m_hurt_since_ms = now;
		m_scan_held = "too hurt to fight";
		return false;
	}
	m_hurt_since_ms.reset();
	if (waits_for_mana(context, now))
	{
		m_prey_seen_ms = now;   // waiting for its MP is not a want of prey
		m_scan_held = "out of mana";
		return false;
	}
	// Broke off from a pack a moment ago (HH-0686): it re-engages later, but answers anything hitting it now
	const bool wary = !m_defend && !boxed && !reached(now, m_wary_until_ms);
	if (wary) m_prey_seen_ms = now;   // no want of prey
	const bool wrapping = !m_defend && wrapping_up(now);

	const bot_character& character = session.character();
	const weapon_arm arm = weapon_of(context.data, character);
	fighter me;
	me.level = character.level;
	me.hp = session.hp();
	me.max_hp = character.max_hp;
	me.damage_per_swing = arm.damage;
	me.swing_ms = arm.swing_ms + (swing_jitter_min_ms + swing_jitter_max_ms) / 2;
	me.caution = context.brain.knowledge().traits().caution;
	set_prey_gate(me, context.config.travel, m_gate_dropped);

	// A caster scores each monster by its best spell for it (HH-0668)
	const magic_settings& magic = context.config.magic;
	const bool by_spell = context.brain.casting(session, now);
	const bot_time cast_cycle = landed_cast_cycle_ms(magic, cast_cycle_ms(magic, nav.cast_frames_ms()), context.brain.cast_interrupt_share());
	const int potion_mp = by_spell ? mana_in_potions(context.data, character) : 0;

	const tile_pos from = nav.position();
	const seen_entity* best = nullptr;
	target_score best_score;
	double best_value = 0.0;
	int held_back = 0;
	// Every monster it could fight, for a slip that takes a worse one (HH-0688)
	struct candidate
	{
		const seen_entity* npc = nullptr;
		target_score score;
		bool adjacent = false;
		bool held = false;   // held by a leave entry that gives way only when nothing else passes the filters
	};
	std::vector<candidate> candidates;
	std::vector<double> raw_values;   // before the pack's discount: what a slip goes by (it may pull from inside a pack)
	std::vector<bool> attacking;
	std::vector<int> neighbour_counts;
	std::vector<bool> pulls;          // its pull would bring a pack it breaks off from
	std::vector<bool> exempt;         // hitting the bot, or in a defence: answered wherever it stands
	const bot_time attacker_window_ms = context.config.escape.attacker_memory_ms;
	const int threat_now = threat_round(context.session, context.data, now, attacker_window_ms);
	// The pack round the bot (HH-0686): the edge of a group first, and no pull that brings a pack it would break off from
	const pack_settings& pack_rules = context.config.pack;
	const std::vector<pack_npc>& pack = pack_of(context, now);
	const threat_count threat = count_threat(pack, from);
	const bool pack_blocked = should_disengage(threat, me.hp, pack_rules, me.caution);   // the break-off test now: no new prey while it holds
	const std::vector<double> break_out = boxed ? break_out_scores(pack, from) : std::vector<double>{};
	// On the way to the spot (HH-0700: 8.6 min of slimes and cats behind a fence 120 tiles short of it), prey must be worth the detour
	const hunt_settings& hunt_rules = context.config.hunt;
	const bool on_spot_map = nav.map_name() == m_spot.map;
	std::vector<player_spot> players;
	if (hunt_rules.contest_tiles > 0)
	{
		for (const seen_entity* player : nav.view().players())
		{
			if (player_contests(player->active_ms, now, hunt_rules.contest_active_ms)) players.push_back({player->id, player->tile});
		}
	}
	const std::uint16_t own_id = nav.view().own_id();
	const bool detour = !m_defend && !boxed && on_the_way(on_spot_map, tiles_from_spot(m_spot, from), hunt_rules.detour_from_spot_tiles);
	// Walking to the spot is no want of prey; standing short of it (no walk, another map) is (HH-0700 review)
	if (detour && m_phase == phase::roam && nav.status() == task_status::running) m_prey_seen_ms = now;
	const npc_info* spot_prey = detour ? context.data.npc(m_spot.npc_config_id) : nullptr;
	// Where a monster it would not fight stands (HH-0773: zombies fought in 2ndmiddle's helhound belt on the way): no detour prey near one
	std::vector<shun_mark> detour_shun;
	if (detour && hunt_rules.detour_shun_tiles > 0)
	{
		for (const seen_entity* npc : nav.view().npcs())
		{
			const npc_info* info = npc->config_id >= 0 ? context.data.npc(npc->config_id) : nullptr;
			if (info && refuses_as_judged(magic, context.data, character, *info, context.brain.knowledge().monster(info->id), me, by_spell, cast_cycle,
				potion_mp))
			{
				detour_shun.push_back({npc->id, npc->tile});
			}
		}
	}
	const bool shunned_here = near_shunned(from, detour_shun, hunt_rules.detour_shun_tiles, own_id);
	// The spot's prey fought as the candidates are: by its best spell for a caster, its weapon record set aside
	fighter spot_mine = me;
	const monster_stats* spot_learned = spot_prey ? context.brain.knowledge().monster(m_spot.npc_config_id) : nullptr;
	monster_stats spot_cast_record;
	if (const auto by_cast = spot_prey && by_spell ? spell_fighter(magic, context.data, character, *spot_prey, me, cast_cycle, potion_mp,
		magic.area_spells) : std::nullopt)
	{
		spot_mine = by_cast->me;
		if (spot_learned)
		{
			spot_cast_record = *spot_learned;
			spot_cast_record.swings_to_kill = 0.0;
			spot_learned = &spot_cast_record;
		}
	}
	const wits wit = context.brain.mind();
	const std::vector<tile_pos> view_player_tiles = by_spell ? nav.view().player_tiles() : std::vector<tile_pos>{};
	const double area_threat_budget = pack_rules.disengage_min_threat_share * std::max(character.max_hp, 1);   // as the fight reads it
	int lost_skipped = 0;
	// A defence, a wrap-up and a hit answered on the way take only what hits it, next to it or from range (HH-0701, HH-0703)
	const bool hitters_only = scans_hitters_only(wrapping, m_defend, m_travel_answer);
	const auto reject_hitter = [&](const seen_entity& npc, std::string_view why, double risk = -1.0, bool judged = true)
	{
		m_rejected_hitter = npc.id;
		m_rejected_why = why;
		m_rejected_judged = judged;
		if (!reached(now, m_next_hitter_log_ms)) return;
		m_next_hitter_log_ms = now + pack_reject_log_ms;
		hb::logger::debug<hb::log_channel::brain>("{}: will not fight {} ({}) hitting it from {} tiles: {}{}", session.account(),
			npc_name(context.data, npc.config_id), npc.id, chebyshev(from, npc.tile), why, risk >= 0.0 ? std::format(", risk {:.2f}", risk) : std::string());
	};
	const death_weighting memory = death_weighting_for(context.config.travel, 0);   // a kind's death memory: no level rule
	for (const seen_entity* npc : nav.view().npcs())
	{
		const bool attacker = attacks_me(*npc, from, now, attacker_window_ms);   // one it left for place or HP may still hit it: that one it may answer
		if (npc->config_id < 0) continue;
		bool held_by_entry = false;
		// Such a hitter skips the place, detour and pack checks below
		const bool hitter = wrap_up_hitter(hitters_only, attacker, hit_me_lately(*npc, now, attacker_window_ms));
		const bool taken_anyway = cornered_takes(m_cornered, hitter);   // no flight leg: none of the refusals below stands it under the hits
		if (const auto ignored = m_ignored.find(npc->id); ignored != m_ignored.end())
		{
			if (ignored->second.life != npc->life) m_ignored.erase(ignored);   // its id came back as another monster
			else
			{
				// A soft hold (boxed in, or a hitter within the leave's cooldown) goes through every filter below and is taken only when
				// nothing else passes them: the filters are the scan's own, not a prediction of them (HH-0736)
				const leave_hold hold = leave_entry_hold(boxed, attacker && ignored->second.attacker_overrides,
					!reached(now, ignored->second.cooldown_until_ms));
				held_by_entry = hold == leave_hold::soft;
				if (hold == leave_hold::hard && !taken_anyway)
				{
					if (hitter) reject_hitter(*npc, "left alone after a give-up", -1.0, false);
					continue;
				}
			}
		}
		if (hitters_only && !hitter) continue;
		if (wary && !attacker) continue;   // a break-off's cooldown answers what hits it from next to it, nothing else
		if (!taken_anyway && std::find(m_zone_configs.begin(), m_zone_configs.end(), npc->config_id) != m_zone_configs.end())
		{
			if (hitter) reject_hitter(*npc, "a kind too strong for it here");
			continue;   // wandered out
		}
		const int distance = chebyshev(from, npc->tile);
		const auto in_pack = std::find_if(pack.begin(), pack.end(), [npc](const pack_npc& other) { return other.id == npc->id; });
		// Ringed, only what is next to it: a break_out_scores candidate
		const double way_out = boxed && in_pack != pack.end() ? break_out[static_cast<std::size_t>(in_pack - pack.begin())] : -1.0;
		if (boxed && way_out < 0.0) continue;
		// A hitter in a danger zone next to it is judged as any other (HH-0712): a zone alone is no reason to stand under its hits
		const bool zoned = in_danger(m_zones, nav.map_name(), npc->tile);
		if (distance > max_target_range || scan_zone_refuses(taken_anyway, zoned, hitter, distance <= 1))
		{
			if (hitter) reject_hitter(*npc, distance > max_target_range ? "out of its target range" : "in a danger zone");
			continue;
		}
		if (zoned && m_zone_hitter_noted != npc->id)
		{
			m_zone_hitter_noted = npc->id;
			think(thought_kind::fight, session.account(), std::format("{} ({}) hits it from next to it in a danger zone: judges it as any other "
				"rather than stand under its hits", npc_name(context.data, npc->config_id), npc->id));
		}
		// In a hostile unit's zone, or next to it: its approach tile would be (HH-0695). One hitting the bot is still answered
		if (!attacker && in_hazard(nav.hazards(), npc->tile, 1)) continue;
		// At the edge of view, or near where a target went out of sight (HH-0700): it is lost at the first step away. One hitting the bot
		// is still answered
		const bool weighs_place = !hitter && !m_defend && !boxed;
		if (weighs_place && near_view_edge(from, npc->tile, hunt_rules.view_edge_tiles)) continue;
		// Never beyond the spot's leash once there (HH-0740: chases of 45 to 88 tiles); a hitter is answered wherever it is
		if (weighs_place && on_spot_map && beyond_leash(m_arrived, tiles_from_spot(m_spot, npc->tile), hunt_rules.leash_tiles)) continue;
		if (!grid->statically_reachable(from, npc->tile))
		{
			if (hitter) reject_hitter(*npc, "it cannot walk to it");
			continue;
		}
		const npc_info* info = context.data.npc(npc->config_id);
		if (!info) continue;
		// The rest of the threat: the sum less this one's own share when it is counted in it
		const int others = threat_now - threat_share(threat_source_of(*npc, *info, now, attacker_window_ms), from);
		fighter mine = me;
		const monster_stats* learned = context.brain.knowledge().monster(npc->config_id);
		monster_stats cast_record;
		double mana_factor = 1.0;
		// Priced by the spell the fight will cast here: an area spell that its square, or standing inside its reach, rules out is not counted (HH-0766)
		const bool area_ok = by_spell && magic.area_spells && area_castable_at(magic, context.data, character, *info, distance,
			[&](int reach)
			{
				return scan_area(npc->tile, reach, magic.area_clearance_tiles, view_player_tiles,
					area_neighbours(context, pack, npc->id, now), area_threat_budget);
			});
		const auto by_cast = by_spell ? spell_fighter(magic, context.data, character, *info, me, cast_cycle, potion_mp, area_ok) : std::nullopt;
		if (by_cast)
		{
			mine = by_cast->me;
			if (learned)
			{
				cast_record = *learned;
				cast_record.swings_to_kill = 0.0;   // learned by the weapon: not the casts
				learned = &cast_record;
			}
			mana_factor = by_cast->mana_factor;
		}
		// A fight slower than the monster's regeneration is not taken (HH-0763)
		mine.min_damage_over_regen = hunt_rules.min_damage_over_regen;
		// The prey gate is for new prey: what hits the bot, or a defence, is fought as before (a refusal would only add escapes, HH-0729)
		if (hitter || attacker || m_defend || boxed) mine.max_hit_share = mine.max_kill_risk = mine.min_damage_over_regen = 0.0;
		const prey_check check = check_prey(*info, learned, mine, distance, others);
		if (check.held_back_by_hp) ++held_back;
		if (!scan_takes(check.score.eligible, boxed, taken_anyway))
		{
			// Too risky for it (a helhound for a level 41 warrior: risk 0.67-1.07 against 0.585, HH-0703), or one hit could kill it
			if (hitter) reject_hitter(*npc, check.score.why_not, check.score.risk, !check.held_back_by_hp);   // too hurt: its own state
			continue;
		}
		if (!taken_anyway && player_engaged(engagement_of(context, *npc), now)) continue;
		// What the approach's first tick would leave at 0 swings is no candidate (HH-0740); it counts as no prey, so a dense spawn does not
		// hold the hunt open (no_prey_timeout_ms). What hits it is exempt
		if (!boxed && !m_defend && !attacker && !hitter)
		{
			const char* gated = pack_blocked ? "a pack is already aggroed round it" : should_retreat_now(context, *npc, now) ? "too hurt to fight it" : nullptr;
			if (gated)
			{
				if (reached(now, m_next_reject_log_ms))
				{
					m_next_reject_log_ms = now + pack_reject_log_ms;
					hb::logger::debug<hb::log_channel::brain>("{}: will not take {} ({}): {}", session.account(), npc_name(context.data, npc->config_id),
						npc->id, gated);
				}
				continue;
			}
		}
		// A player nearer to it will have it before the bot gets there: 0-swing courtesy leaves (HH-0740)
		if (weighs_place && contested_by_player(players, npc->tile, from, own_id, hunt_rules.contest_tiles)) continue;
		// Only prey it could take counts as waited on (HH-0700 review): prey it never could must not hold off the no-prey timeout
		if (weighs_place && near_lost_place(m_lost_places, npc->tile, hunt_rules.lost_place_tiles, now))
		{
			++lost_skipped;   // prey it waits on, not a want of prey (a lost slime in its own spot's pen must not end the hunt)
			continue;
		}
		// No prey a lethal monster would reach before the fight is over (HH-0788: the threat memory, its predicted walk); what hits it is
		// still answered; with the prey gate dropped, kinds lethal by the gate alone are prey like any other
		if (weighs_place)
		{
			if (const threat_mark* closing = context.brain.threats().closes_on_prey(nav.map_name(), npc->tile, npc->id, now,
				check.score.seconds_to_kill, context.config.risk, m_gate_dropped))
			{
				if (reached(now, m_next_reject_log_ms))
				{
					m_next_reject_log_ms = now + pack_reject_log_ms;
					hb::logger::debug<hb::log_channel::brain>("{}: will not take {} ({}): {} ({}) would reach it within the fight ({:.1f} s)",
						session.account(), npc_name(context.data, npc->config_id), npc->id, npc_name(context.data, closing->config_id), closing->id,
						check.score.seconds_to_kill);
				}
				continue;
			}
		}
		if (detour && !hitter && (shunned_here || near_shunned(npc->tile, detour_shun, hunt_rules.detour_shun_tiles, npc->id)))
		{
			if (reached(now, m_next_reject_log_ms))
			{
				m_next_reject_log_ms = now + pack_reject_log_ms;
				hb::logger::debug<hb::log_channel::brain>("{}: passes over {} ({}) on the way: a monster it would not fight is closer than {} tiles to {}",
					session.account(), npc_name(context.data, npc->config_id), npc->id, hunt_rules.detour_shun_tiles, shunned_here ? "it" : "that prey");
			}
			continue;
		}
		if (detour && !hitter && spot_prey)
		{
			const double spot_value = check_prey(*spot_prey, spot_learned, spot_mine, distance, others).score.value;
			if (!worth_detour(check.score.value, spot_value, hunt_rules.detour_value_floor) && !detour_slip(context, wit, *npc, check.score.value,
				spot_value)) continue;
		}
		// One hitting the bot is fought back first, when it can be beaten (a player turns on what attacks them)
		const auto record = m_damage_record.find(npc->config_id);
		const double hurts = record != m_damage_record.end() ? damage_record_factor(record->second.first, record->second.second) : 1.0;
		// A kind that killed it lately is worth less while the memory lasts (HH-0666)
		const double remembered = danger_factor(kind_danger(context.brain.knowledge().deaths(), npc->config_id,
			context.brain.knowledge().play_seconds(), memory), me.caution, memory);
		const double value = boxed ? way_out : check.score.value * hurts * remembered * mana_factor * (attacker ? attacker_bonus : 1.0);
		const bool weighed = !m_defend && !boxed && !hitter && in_pack != pack.end();
		const pack_neighbours around = weighed ? neighbours_of(pack, *in_pack, pack_rules) : pack_neighbours{};
		candidates.push_back({npc, check.score, distance <= 1, held_by_entry});
		raw_values.push_back(value);
		attacking.push_back(attacker);
		neighbour_counts.push_back(around.count);
		pulls.push_back(weighed && pulls_pack(threat, *in_pack, around, me.hp, pack_rules, me.caution));
		exempt.push_back(!weighed);
	}
	// The edge of a group first; a pull that brings a pack only when every other would too (a dense spawn)
	const std::vector<double> values = pack_values(raw_values, neighbour_counts, pulls, exempt, pack_rules);
	std::size_t chosen = 0;   // best's place in candidates
	int pack_rejected = 0;
	std::vector<bool> held_flags;
	std::vector<bool> adjacent_flags;
	for (const candidate& each : candidates)
	{
		held_flags.push_back(each.held);
		adjacent_flags.push_back(each.adjacent);
	}
	bool best_held = false;
	if (const auto pick = pick_with_holds(values, held_flags, adjacent_flags))
	{
		chosen = pick->first;
		best_held = pick->second;
		best = candidates[chosen].npc;
		best_score = candidates[chosen].score;
		best_value = values[chosen];
	}
	for (std::size_t i = 0; i < values.size(); ++i) pack_rejected += values[i] < 0.0 && !candidates[i].held ? 1 : 0;
	if (pack_rejected > 0)
	{
		++m_pack_rejects;
		if (reached(now, m_next_reject_log_ms))
		{
			m_next_reject_log_ms = now + pack_reject_log_ms;
			hb::logger::debug<hb::log_channel::brain>("{}: pack: passes over {} monsters whose pull would bring a pack ({} attackers next to it, "
				"{} closing){}", session.account(), pack_rejected, threat.adjacent, threat.closing,
				best ? std::format("; takes {} ({})", npc_name(context.data, best->config_id), best->id) : std::string("; nothing else to take"));
		}
	}
	if (!best)
	{
		// Prey it is too hurt for, or waits on near a lost place: not a want of prey. Prey it passes over for packs is a want of prey: a
		// spot of nothing else ends
		if (prey_waits(held_back, lost_skipped)) m_prey_seen_ms = now;
		return false;
	}
	// A slip takes a worse monster it could fight instead (HH-0688): the next-best for a bright bot, any of them for a new player
	// (worse_pick). Each passed the same prey checks, so it is never one it must not take, and while anything attacks the bot only another
	// attacker (slip_target_scores). It goes by the values before the pack's discount (HH-0686), so a slip may pull a monster from inside a
	// pack
	const std::vector<double> slip_scores = slip_target_scores(raw_values, attacking);
	std::optional<std::size_t> other;
	if (!best_held && runner_up(slip_scores, chosen) && wit.slips(context.random)) other = wit.worse_pick(slip_scores, chosen, context.random);
	if (other && candidates[*other].held) other.reset();   // a slip never takes what a leave entry holds
	if (other)
	{
		const bool packed = values[*other] < 0.0 || neighbour_counts[*other] > 0;
		wit.note(session.account(), packed ? "pack_target" : "target", std::format("{} ({}, value {:.2f}, {} neighbours) instead of {} ({}, value {:.2f})",
			npc_name(context.data, candidates[*other].npc->config_id), candidates[*other].npc->id, raw_values[*other], neighbour_counts[*other],
			npc_name(context.data, best->config_id), best->id, best_value));
		best = candidates[*other].npc;
		best_score = candidates[*other].score;
		chosen = *other;
	}
	if (thoughts().enabled())
	{
		// A slip is weighed on the slip's own scores (before the pack's discount), so the pick it made shows its value, not a closed -1
		think_choice(session.account(), "target", other ? slip_scores : values, chosen, [&](std::size_t i)
		{
			return std::format("{} ({}) {} tiles", npc_name(context.data, candidates[i].npc->config_id), candidates[i].npc->id,
				chebyshev(from, candidates[i].npc->tile));
		}, boxed ? std::string("boxed in: 1 / HP left of each attacker next to it, the weakest opens a way out")
			: other ? std::string("a slip: values before the pack discount")
			: std::format("values after the pack discount, {} passed over for a pack", pack_rejected), "");
	}

	restart_fight_clock(boxed, m_ignored, m_fought_ms, best->id);
	m_target = best->id;
	m_target_config = best->config_id;
	m_target_life = best->life;
	m_target_tile = best->tile;
	m_target_picked_ms = now;
	m_target_since_ms = now;
	m_walk_target_tile.reset();
	m_expected_kill_s = best_score.seconds_to_kill;
	m_expected_risk = best_score.risk;
	m_critical_slip = {};
	m_criticals = 0;
	m_first_swing_ms.reset();
	m_last_swing_ms.reset();
	m_swings = 0;
	m_casts = 0;
	m_swings_at_hit = 0;
	m_dry_swings = 0;
	m_hits_seen = best->hits_taken;
	m_damage_seen = best->damage_taken;
	m_zero_hits = 0;
	m_hits_at_pick = best->hits_taken;
	m_pick_hits = best->hits_taken;
	m_pick_damage = best->damage_taken;
	m_dry_limit = 0;
	m_target_casts = {};
	m_refused_at_pick = motions_refused(nav);
	m_extra_since_ms.reset();
	m_extra_last_ms.reset();
	m_noted_joiner = false;
	m_too_fast_at_pick = nav.consecutive_too_fast();   // refusals before this target are not its own
	m_damage_taken = 0;
	m_hits_taken = 0;
	m_last_hp = session.hp();
	m_prey_seen_ms = now;
	m_visit_found_prey = true;
	if (!by_spell) context.brain.hands_now();   // a caster's fight by weapon (out of mana, or answering a hit while it waits): no 3 s lag
	m_hit_pending = false;   // it turns to fight: an idle hit before this is answered
	m_by_spell = by_spell;   // no spell affordable now (a potion is due): fight_by_spell waits for the MP or turns to the weapon
	m_cast_distance = random_between(context.random, magic.cast_distance_min, magic.cast_distance_max);
	m_interrupts_in_row = 0;
	m_cut_off_run = 0;
	m_precast_step_backs = 0;
	m_shield_unconfirmed = 0;
	m_offset_aim.reset();
	m_no_attack_exits = 0;
	m_spell_roll_cast = -1;
	m_weaker_casts = 0;
	m_hold_until_ms.reset();
	m_fight_max_adjacent = threat.adjacent;
	hb::logger::debug<hb::log_channel::brain>("{}: target {} ({}) at ({},{}), {} tiles: value {:.2f}, risk {:.2f}, {:.1f} s to kill{}; pack: {} "
		"adjacent, {} closing, {} neighbours", session.account(), npc_name(context.data, m_target_config), m_target, best->tile.x, best->tile.y,
		chebyshev(from, best->tile), best_score.value, best_score.risk, best_score.seconds_to_kill,
		m_by_spell ? std::format(", by spell from {} tiles", m_cast_distance) : "", threat.adjacent, threat.closing, neighbour_counts[chosen]);
	m_phase = in_reach(from, best->tile) ? phase::fight : phase::approach;
	return true;
}

/// <summary>Why the bot yields a monster, with the signs that decided it (for the live check of the first-strike rule).</summary>
static std::string courtesy_reason(const engagement& seen, bot_time now)
{
	const auto ago = [now](const std::optional<bot_time>& at) { return at ? std::format("{:.1f} s ago", (now - *at) / 1000.0) : std::string("never"); };
	if (!seen.own_first_swing_ms)
	{
		return std::format("a player has it (signs since {}, by {}; damage {}; a player next to it: {})", ago(seen.player_since_ms),
			seen.player_id, ago(seen.damaged_ms), seen.player_adjacent ? "yes" : "no");
	}
	return std::format("a player struck first (signs since {}, by {}; its own first swing {})", ago(seen.player_since_ms), seen.player_id,
		ago(seen.own_first_swing_ms));
}

const seen_death* hunt_task::target_death(const world_view& view) const
{
	const seen_death* death = view.death_of(m_target);
	return death && death->at_ms >= m_target_picked_ms ? death : nullptr;
}

void hunt_task::drop_target(task_context& context, bot_time now, bot_time ignore_ms, give_up::type kind, std::string_view why)
{
	abandon_cast(context);
	if (m_target != 0)
	{
		close_fight_pack(context);
		const pack_settings& pack_rules = context.config.pack;
		const bot_time cooldown_ms = kind == give_up::pack ? pack_rules.leave_cooldown_pack_ms : pack_rules.leave_cooldown_ms;
		// The entry lasts at least its cooldown, or the cooldown would end with it (HH-0736)
		const auto earlier = m_ignored.find(m_target);
		const bool repeat_overrun = kind == give_up::overrun && earlier != m_ignored.end() && earlier->second.life == m_target_life
			&& earlier->second.overrun_noted;
		m_ignored[m_target] = ignore_entry{now + std::max(ignore_ms, cooldown_ms), attacker_overrides(kind), now + cooldown_ms,
			kind == give_up::overrun, m_target_life};
		m_fought_ms[m_target] = fought_time{m_target_life, fought_ms(now)};   // fight_overrun counts every fight with the same monster
		if (kind == give_up::courtesy) context.brain.note_courtesy();
		if (!repeat_overrun)   // boxed in with only it next to it, each overrun leaves it again: told once while its entry lasts
		{
			think(thought_kind::target, context.session.account(), std::format("left {} ({}) after {} swings: {}", npc_name(context.data,
				m_target_config), m_target, m_swings, why), kind == give_up::courtesy ? hb::logger::level::log : hb::logger::level::debug);
		}
	}
	m_target = 0;
	navigator& nav = context.session.navigation();
	if (nav.status() == task_status::running) nav.cancel();
	m_next_scan_ms = now;
	pause(context, now);
	m_pause_until_ms = std::min(m_pause_until_ms, now + 1500);   // look round briefly, then roam on
}

bool hunt_task::detour_slip(task_context& context, const wits& wit, const seen_entity& npc, double value, double spot_value)
{
	if (const auto rolled = m_detour_slips.find(npc.id); rolled != m_detour_slips.end() && rolled->second.first == npc.life)
	{
		return rolled->second.second;
	}
	// Rolls of monsters no longer in view, or whose id came back as another, are dropped (as m_ignored's are)
	const world_view& view = context.session.navigation().view();
	std::erase_if(m_detour_slips, [&view](const auto& entry)
	{
		const seen_entity* seen = view.find(entry.first);
		return !seen || seen->life != entry.second.first;
	});
	const bool chases = wit.slips(context.random);
	m_detour_slips[npc.id] = {npc.life, chases};
	if (chases)
	{
		wit.note(context.session.account(), "detour", std::format("chases {} ({}, value {:.2f}) on the way, the spot's prey worth {:.2f} here",
			npc_name(context.data, npc.config_id), npc.id, value, spot_value));
	}
	return chases;
}

void hunt_task::lose_target(task_context& context, bot_time now)
{
	const hunt_settings& rules = context.config.hunt;
	// Only prey lost before a swing marks its place: one that runs off mid-fight says nothing about the prey round where it went
	if (m_swings == 0)
	{
		if (rules.lost_place_cooldown_ms > 0) m_lost_places.push_back({m_target_tile, now + rules.lost_place_cooldown_ms});
		m_losses.push_back(now);
		// Repeated losses out of sight: back to the spot's middle, where the prey is, not after what runs off (HH-0740)
		if (m_arrived && loss_loop(m_losses, now, rules.lost_loop_window_ms, rules.leash_recentre_losses)) m_recentre = true;
		if (loss_loop(m_losses, now, rules.lost_loop_window_ms, rules.lost_loop_count))
		{
			const tile_pos at = context.session.navigation().position();
			ask(context.session.account(), "target_loop", [&]
			{
				return std::format("lost {} targets out of sight with no swing in {} s near ({},{}), the last at ({},{}), {} tiles from the spot {}: "
					"is the prey behind a fence, at the edge of view, or not worth the walk?", m_losses.size(), rules.lost_loop_window_ms / 1000,
					at.x, at.y, m_target_tile.x, m_target_tile.y, tiles_from_spot(m_spot, at), m_spot.key());
			});
		}
	}
	drop_target(context, now, ignore_lost_ms, give_up::lost, std::format("out of sight, last seen at ({},{})", m_target_tile.x, m_target_tile.y));
}

void hunt_task::update_approach(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (const seen_death* death = target_death(nav.view()))
	{
		on_target_died(context, *death, now);
		return;
	}
	const seen_entity* target = nav.view().find(m_target);
	if (!target)
	{
		lose_target(context, now);
		return;
	}
	m_target_tile = target->tile;
	if (wrapping_up(now) && !hits_me(context, *target, now))   // what hits it is answered to the end (HH-0701)
	{
		drop_target(context, now, ignore_lost_ms, give_up::ending, "the hunt is ending");   // no new fight once it should stop
		return;
	}
	// Prey that ran past the leash is not followed (HH-0740); what hits it is answered wherever it goes
	if (!m_defend && nav.map_name() == m_spot.map && !hits_me(context, *target, now)
		&& beyond_leash(m_arrived, tiles_from_spot(m_spot, target->tile), context.config.hunt.leash_tiles))
	{
		m_recentre = true;
		drop_target(context, now, ignore_lost_ms, give_up::lost, std::format("it went {} tiles from the spot, beyond the leash", tiles_from_spot(m_spot, target->tile)));
		return;
	}
	// Cornered (HH-0712 part 2): what hits it is fought whoever else fights it and wherever it stands
	const bool cornered_hitter = cornered_takes(m_cornered, hits_me(context, *target, now));
	if (const engagement seen = engagement_of(context, *target); !cornered_hitter && player_engaged(seen, now))
	{
		drop_target(context, now, ignore_courtesy_ms, give_up::courtesy, courtesy_reason(seen, now));
		return;
	}
	if (should_retreat_now(context, *target, now))
	{
		retreat(context, now, target->tile);
		return;
	}
	if (const auto& pack = pack_of(context, now); check_disengage(context, pack, threat_now(context, pack, now), now)) return;
	if (reached(now, m_target_since_ms + approach_timeout_ms))
	{
		drop_target(context, now, ignore_gave_up_ms, give_up::lost, std::format("not reached in {} s", approach_timeout_ms / 1000));
		return;
	}
	const tile_pos from = nav.position();
	if (in_reach(from, target->tile))
	{
		if (nav.status() == task_status::running) nav.cancel();
		m_phase = phase::fight;
		return;
	}
	// Out of reach in a danger zone (a hitter next to it taken there, HH-0712, that stepped off): not followed into the zone
	if (!cornered_hitter && in_danger(m_zones, nav.map_name(), target->tile))
	{
		drop_target(context, now, ignore_lost_ms, give_up::lost, "it went into a danger zone");
		return;
	}

	const bool walking = nav.status() == task_status::running;
	if (walking && m_walk_target_tile == target->tile) return;
	if (!reached(now, m_next_replan_ms) || nav.busy()) return;
	m_next_replan_ms = now + replan_spacing_ms;

	// The free tile next to it nearest the bot (players come at a monster from their own side)
	const map_grid* grid = context.world.maps.get(nav.map_name());
	if (!grid) return;
	std::optional<tile_pos> goal;
	int goal_distance = std::numeric_limits<int>::max();
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const tile_pos tile{target->tile.x + dx, target->tile.y + dy};
			// standable: never into a hostile unit's zone for prey (HH-0695)
			if ((dx == 0 && dy == 0) || !standable(*grid, nav, from, tile) || nav.view().blocked(tile.x, tile.y, now)) continue;
			const int distance = chebyshev(from, tile);
			if (distance < goal_distance)
			{
				goal = tile;
				goal_distance = distance;
			}
		}
	}
	if (!goal || !nav.walk_to(nav.map_name(), goal->x, goal->y, travel_pace::approach))
	{
		if (!walking) drop_target(context, now, ignore_lost_ms, give_up::lost, "no free tile next to it");
		return;
	}
	m_walk_target_tile = target->tile;
}

void hunt_task::update_fight(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	if (const seen_death* death = target_death(nav.view()))
	{
		on_target_died(context, *death, now);
		return;
	}
	const seen_entity* target = nav.view().find(m_target);
	if (!target)
	{
		lose_target(context, now);
		return;
	}
	m_target_tile = target->tile;
	// Boxed in, the stop waits: leaving the target mid-ring stands it among the pack (HH-0697: each defence left one at 75 s). A target
	// hitting it is fought to the end, never turned from with the chaser behind it (HH-0701; a losing fight is the retreat's and escape's)
	if (ending_leaves_target(grace_over(now), nav.free_sides(now) > 0, hits_me(context, *target, now)))
	{
		drop_target(context, now, ignore_lost_ms, give_up::ending, std::format("the hunt is ending ({} s past the stop)", stop_grace_ms / 1000));
		return;
	}
	if (fight_overrun(fought_ms(now), m_expected_kill_s))
	{
		give_up_unkillable(context, now, *target);
		return;
	}
	// A fight its damage cannot win against the monster's regeneration is left long before the overrun (HH-0763); one hitting the bot is
	// fought on (HH-0701, as below), and so is one in a defence or boxed in
	const npc_info* info = context.data.npc(m_target_config);
	if (info && m_first_swing_ms && outpaced_leave_allowed(m_defend, nav.free_sides(now) > 0, hits_me(context, *target, now)))
	{
		const hunt_settings& rules = context.config.hunt;
		const int damage = target->damage_taken - m_pick_damage;
		const bot_time fighting_ms = now - *m_first_swing_ms;
		if (fight_outpaced(damage, fighting_ms, m_expected_kill_s, *info, rules.min_damage_over_regen, rules.regen_check_seconds))
		{
			const tile_pos tile = target->tile;
			drop_target(context, now, ignore_gave_up_ms, give_up::outpaced, std::format("{} damage in {:.0f} s, slower than it heals ({:.2f} HP/s){}",
				damage, fighting_ms / 1000.0, npc_regen_per_second(*info), overrun_fight_text(fight_summary(context, *target))));
			roam(context, now, tile, retreat_distance);
			return;
		}
	}
	if (target->hits_taken - m_hits_at_pick > m_swings)
	{
		// More damage entries than its own swings: someone else hits it (a spell or an arrow names no tile). Under first strike this
		// sign starts after the bot's own first swing, so it only drives the "fights on" log line; it never makes the bot leave
		if (!m_extra_since_ms) m_extra_since_ms = now;
		m_extra_last_ms = now;
		m_hits_at_pick = target->hits_taken - m_swings;   // counted: the next extra hit is a new sign
	}
	engagement seen = engagement_of(context, *target);
	seen.player_adjacent = false;   // it stands at its target already: one who walks up after it joins later
	if (!cornered_takes(m_cornered, hits_me(context, *target, now)) && player_engaged(seen, now))   // cornered, what hits it is fought (HH-0712)
	{
		drop_target(context, now, ignore_courtesy_ms, give_up::courtesy, courtesy_reason(seen, now));
		return;
	}
	if (m_first_swing_ms && !m_noted_joiner && seen.player_last_ms && now - *seen.player_last_ms < courtesy_ms)
	{
		m_noted_joiner = true;
		think(thought_kind::target, session.account(), std::format("fights on at {} ({}): it struck first, a player joined after",
			npc_name(context.data, m_target_config), m_target));
	}
	if (session.hp() < m_last_hp)
	{
		m_damage_taken += m_last_hp - session.hp();
		++m_hits_taken;
	}
	m_last_hp = session.hp();
	// Boxed in there is nowhere to retreat to (HH-0697): it fights its way out (the escape, if HP runs low, breaks out the same way)
	if (should_retreat_now(context, *target, now) && nav.free_sides(now) > 0)
	{
		retreat(context, now, target->tile);
		return;
	}
	const std::vector<pack_npc>& pack = pack_of(context, now);   // once a tick
	const threat_count threat = threat_now(context, pack, now);
	// Boxed in (HH-0697 review): no back-off walk can start, and the target should be the weakest next to it (checked once a box-in;
	// a slip's pick then stands)
	const bool boxed = nav.free_sides(now) == 0;
	if (!boxed) m_box_repicked = false;
	else if (!std::exchange(m_box_repicked, true))
	{
		// A monster it left is the weakest only when it is all there is: the fresh target is not swapped for it (HH-0736)
		std::vector<bool> left;
		for (const pack_npc& other : pack) left.push_back(m_ignored.contains(other.id));
		const auto weakest = break_out_target(break_out_without_left(break_out_scores(pack, nav.position()), left));
		if (weakest && pack[*weakest].id != m_target)
		{
			// The target it turns from is no monster it left: no entry for it, or both would be held and the scan would take the dummy
			const std::uint16_t turned_from = m_target;
			const auto entry = m_ignored.find(turned_from);
			const std::optional<ignore_entry> before = entry != m_ignored.end() ? std::optional<ignore_entry>(entry->second) : std::nullopt;
			drop_target(context, now, ignore_lost_ms, give_up::pack, "boxed in: the weakest next to it first");
			if (before) m_ignored[turned_from] = *before;
			else m_ignored.erase(turned_from);
			scan(context, now);
			return;
		}
	}
	if (check_disengage(context, pack, threat, now) || (!boxed && check_back_off(context, pack, threat, now))) return;
	// Refusals since this target was picked (the run resets to 0 on a confirmed motion, below the baseline)
	if (const int refused = std::max(nav.consecutive_too_fast() - m_too_fast_at_pick, 0); refused >= too_fast_give_up)
	{
		drop_target(context, now, ignore_lost_ms, give_up::too_fast, std::format("{} swings refused as too fast", refused));
		m_too_fast_rest_until_ms = now + too_fast_rest_ms;   // and let the server's budget refill before the next target
		m_pause_until_ms = m_too_fast_rest_until_ms;
		return;
	}
	if (m_by_spell)
	{
		fight_by_spell(context, *target, seen, now);
		return;
	}
	if (m_caster.active()) return;   // a cast on itself still out: no swing before its answer
	if (chebyshev(nav.position(), target->tile) > 1)
	{
		m_target_since_ms = now;   // a fresh approach time: it stepped away
		m_walk_target_tile.reset();
		m_phase = phase::approach;
		return;
	}
	if (session.character().combat_mode != true)
	{
		session.set_combat_mode(true);
		return;
	}
	if (!nav.motion_ready(now) || !follow_target_hits(context, *target, seen, max_dry_swings, now)) return;
	const weapon_arm arm = weapon_of(context.data, session.character());
	const bot_time interval = arm.swing_ms + random_between(context.random, swing_jitter_min_ms, swing_jitter_max_ms);
	const int attack_type = next_attack_type(context, *target, arm, now);
	if (nav.attack(m_target, target->tile, interval, attack_type) != motion_result::sent) return;
	if (attack_type != hb::shared::action::attack_type::plain)
	{
		// Counted down here until the server's SuperAttackLeft answer replaces the count
		const int before = m_critical_ledger.charges(session.character().super_attack_left);
		m_critical_ledger.sent();
		++m_criticals;
		hb::logger::log<hb::log_channel::brain>("{}: uses a critical strike on {} ({}) ({}), {} charges left (was {}), {} at this target",
			session.account(), npc_name(context.data, m_target_config), m_target, m_critical_why, before - 1, before, m_criticals);
	}
	if (!m_first_swing_ms)
	{
		m_first_swing_ms = now;
		m_losses.clear();   // it reached a target: no pick-and-lose loop (HH-0700 review)
	}
	m_last_swing_ms = now;
	++m_swings;
	hb::logger::debug<hb::log_channel::brain>("{}: swing {} at {} ({}) on ({},{}), next in {} ms", session.account(), m_swings,
		npc_name(context.data, m_target_config), m_target, target->tile.x, target->tile.y, interval);
}

int hunt_task::next_attack_type(task_context& context, const seen_entity& target, const weapon_arm& arm, bot_time now)
{
	const hunt_settings& rules = context.config.hunt;
	bot_session& session = context.session;
	const bot_character& me = session.character();
	critical_fight fight;
	fight.expected_kill_s = m_expected_kill_s;
	fight.risk = m_expected_risk;
	if (const npc_info* info = context.data.npc(m_target_config))
	{
		fight.hp_mid = (info->hp_min + info->hp_max) / 2.0;
		fight.boss = !is_prey(*info) && info->hp_max > 0 && info->exp_max > 0;   // an exp-giving monster that is no prey: a boss (is_prey)
	}
	fight.swings_left = std::max(fight.hp_mid - target.damage_taken, 0.0) / std::max(arm.damage * prior_hit_chance, 0.1);
	// Boxed in as the box-in rules read it (pack.box_in_free_sides); no grid, no sides to count
	const navigator& nav = session.navigation();
	const bool boxed = nav.grid() != nullptr && nav.free_sides(now) <= context.config.pack.box_in_free_sides;
	fight.emergency = (m_defend || m_cornered || boxed) && rules.critical_emergency_hp_share > 0.0 && me.max_hp > 0
		&& session.hp() < rules.critical_emergency_hp_share * me.max_hp;
	const critical_arm crit = critical_arm_of(context.data, me);
	const int charges = m_critical_ledger.charges(me.super_attack_left);
	const critical_verdict verdict = judge_critical(rules, crit, me, charges, fight);
	m_critical_why = verdict.why;
	const bool use = critical_after_slip(verdict, charges - rules.critical_reserve, m_critical_slip, context.brain.mind(), context.random,
		session.account());
	if (use && !verdict.use) m_critical_why = "a slip";
	return use ? crit.attack_type : hb::shared::action::attack_type::plain;
}

void hunt_task::update_back_off(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	if (const seen_death* death = target_death(nav.view()))
	{
		on_target_died(context, *death, now);
		return;
	}
	const seen_entity* target = nav.view().find(m_target);
	if (!target)
	{
		lose_target(context, now);
		return;
	}
	m_target_tile = target->tile;
	// As the fight reads the stop (HH-0736): leaving a hitter here, the scan took it back and the fight stepped back again
	if (ending_leaves_target(grace_over(now), nav.free_sides(now) > 0, hits_me(context, *target, now)))
	{
		drop_target(context, now, ignore_lost_ms, give_up::ending, std::format("the hunt is ending ({} s past the stop)", stop_grace_ms / 1000));
		return;
	}
	if (should_retreat_now(context, *target, now))
	{
		retreat(context, now, target->tile);
		return;
	}
	const std::vector<pack_npc>& pack = pack_of(context, now);   // once a tick
	if (check_disengage(context, pack, threat_now(context, pack, now), now)) return;
	// A ringed bot's walk keeps retrying its blocked way: a short step gets hold_ms, then it fights where it stands
	const bot_time step_deadline_ms = m_target_since_ms + context.config.pack.hold_ms;
	if (nav.status() == task_status::running && !nav.busy() && reached(now, step_deadline_ms)) nav.cancel();
	if (nav.status() == task_status::running || nav.busy()) return;   // still stepping back
	// At the tile: the target follows it there, or after hold_ms it walks to the target again; a monster hitting it ends the wait
	if (!m_hold_until_ms) m_hold_until_ms = now + context.config.pack.hold_ms;
	const bool came = in_reach(nav.position(), target->tile);
	const bool hit = std::any_of(pack.begin(), pack.end(), [](const pack_npc& npc) { return npc.attacking; });
	if (!came && !hit && !reached(now, *m_hold_until_ms)) return;
	m_hold_until_ms.reset();
	m_target_since_ms = now;   // a fresh approach time
	m_walk_target_tile.reset();
	if (came)
	{
		m_phase = phase::fight;
		return;
	}
	// What followed it hits it: the scan answers it (an attacker scores attacker_bonus higher), else back to the target
	if (hit && scan(context, now)) return;
	m_phase = phase::approach;
}

std::vector<pack_npc> pack_in_view(const task_context& context, bot_time now)
{
	std::vector<pack_npc> pack;
	fill_pack(context, now, pack);
	return pack;
}

void fill_pack(const task_context& context, bot_time now, std::vector<pack_npc>& pack)
{
	const navigator& nav = context.session.navigation();
	const tile_pos self = nav.position();
	pack.clear();
	for (const seen_entity* npc : nav.view().npcs())
	{
		const npc_info* info = context.data.npc(npc->config_id);
		if (!info || !is_prey(*info)) continue;   // a guard or a shopkeeper is never part of a pack
		const int hp_left = std::max((info->hp_min + info->hp_max) / 2 - npc->damage_taken, 1);
		pack.push_back({npc->id, npc->tile, info->max_damage, hunt_task::attacks_me(*npc, self, now, context.config.escape.attacker_memory_ms),
			closing_in(*npc, self, now, context.config.pack), hp_left});
	}
}

const std::vector<pack_npc>& hunt_task::pack_of(const task_context& context, bot_time now)
{
	// Read once a tick (the box-in check, the fight and the scan share it), into a buffer that keeps its capacity
	const tile_pos self = context.session.navigation().position();
	if (!m_pack_read || m_pack_ms != now || m_pack_self != self)
	{
		fill_pack(context, now, m_pack);
		m_pack_read = true;
		m_pack_ms = now;
		m_pack_self = self;
	}
	return m_pack;
}

bool hunt_task::episode_quiet(std::optional<bot_time>& quiet_since, bool condition, const task_context& context, bot_time now) const
{
	if (condition)
	{
		quiet_since.reset();
		return false;
	}
	if (!quiet_since) quiet_since = now;
	return reached(now, *quiet_since + static_cast<bot_time>(context.config.pack.closing_memory_ms));
}

threat_count hunt_task::threat_now(const task_context& context, const std::vector<pack_npc>& pack, bot_time now)
{
	const threat_count threat = count_threat(pack, context.session.navigation().position());
	m_fight_max_adjacent = std::max(m_fight_max_adjacent, threat.adjacent);
	if (reached(now, m_next_sample_ms))
	{
		m_next_sample_ms = now + pack_sample_ms;
		++m_adjacent_samples[std::min<std::size_t>(static_cast<std::size_t>(threat.adjacent), m_adjacent_samples.size() - 1)];
		m_summary_max_adjacent = std::max(m_summary_max_adjacent, threat.adjacent);
	}
	return threat;
}

bool hunt_task::check_disengage(task_context& context, const std::vector<pack_npc>& pack, const threat_count& threat, bot_time now)
{
	// Not in a defence, nor again in the cooldown: what still hits it then is fought (the scan lets attackers through); nor boxed in,
	// where no walk can start and the break-out fight is the way (HH-0697)
	if (m_defend || !reached(now, m_wary_until_ms) || context.session.navigation().free_sides(now) == 0) return false;
	const pack_settings& rules = context.config.pack;
	const bot_session& session = context.session;
	const double caution = context.brain.knowledge().traits().caution;
	const bool packed = should_disengage(threat, session.hp(), rules, caution);
	if (episode_quiet(m_pack_quiet_ms, packed, context, now))
	{
		m_packed_since_ms.reset();   // quiet a while: the next pack is a new decision
		m_missed_closers = 0;
		m_missed_noted = false;
	}
	if (!packed) return false;
	// One decision a pack episode: a slip misses one closing monster for as long as the episode lasts (HH-0688)
	const wits wit = context.brain.mind();
	if (!m_packed_since_ms)
	{
		m_packed_since_ms = now;
		m_missed_closers = missed_closers(wit, context.random, threat);
	}
	if (!should_disengage(threat, session.hp(), rules, caution, m_missed_closers))
	{
		if (!m_missed_noted)
		{
			m_missed_noted = true;
			wit.note(session.account(), "pack", std::format("counts {} of {} closing monsters; fights on with {} attackers next to it",
				threat.closing - m_missed_closers, threat.closing, threat.adjacent));
		}
		return false;
	}
	m_packed_since_ms.reset();
	m_missed_closers = 0;
	m_missed_noted = false;
	const tile_pos at = session.navigation().position();
	think(thought_kind::fight, session.account(), std::format("pack: disengages at ({},{}) from {} attackers next to it and {} closing (best hits "
		"{} against {} HP); no new target for {} s", at.x, at.y, threat.adjacent, threat.closing, threat.damage(), session.hp(),
		rules.disengage_cooldown_ms / 1000), hb::logger::level::debug);
	break_off(context, pack, threat, now, "a pack aggroed");
	return true;
}

void hunt_task::break_off(task_context& context, const std::vector<pack_npc>& pack, const threat_count& threat, bot_time now, std::string_view why)
{
	const pack_settings& rules = context.config.pack;
	++m_disengage_count;
	drop_target(context, now, ignore_gave_up_ms, give_up::pack, why);
	m_wary_until_ms = now + rules.disengage_cooldown_ms;
	// Away from the pack and clear of the monsters outside it (it would only meet another); when no such tile is found, away at all
	std::vector<tile_pos> others;
	for (const pack_npc& npc : pack)
	{
		if (!npc.attacking && !npc.closing) others.push_back(npc.tile);
	}
	roam(context, now, threat.centre, rules.disengage_tiles, others, rules.disengage_clear_tiles);
	if (m_phase != phase::roam && !others.empty() && rules.disengage_clear_tiles > 0) roam(context, now, threat.centre, rules.disengage_tiles);
	if (m_phase == phase::roam) count_flight_if_walked(context.session.navigation());   // too many packs here: it leaves the spot
}

bool hunt_task::check_back_off(task_context& context, const std::vector<pack_npc>& pack, const threat_count& threat, bot_time now)
{
	if (m_defend) return false;
	const pack_settings& rules = context.config.pack;
	bot_session& session = context.session;
	const bool crowded = should_back_off(threat, session.hp(), rules, context.brain.knowledge().traits().caution);
	if (episode_quiet(m_crowd_quiet_ms, crowded, context, now)) m_crowded_since_ms.reset();   // thinned a while: the next is a new decision
	if (!crowded) return false;
	if (!reached(now, m_back_off_ready_ms) || m_caster.active()) return false;   // a cast out holds it still
	// One decision a crowd episode: a slip backs off late after it saw the crowd (HH-0688), half the cooldown for a bright bot, up to twice
	// it for a new player
	const wits wit = context.brain.mind();
	if (!m_crowded_since_ms)
	{
		m_crowded_since_ms = now;
		const double wait_size = wit.grow(rules.back_off_slip_mild, rules.back_off_slip_gross);
		m_back_off_wait_ms = wit.slips(context.random) ? static_cast<bot_time>(rules.back_off_cooldown_ms * wait_size) : 0;
		if (m_back_off_wait_ms > 0)
		{
			wit.note(session.account(), "back_off", std::format("waits {} ms with {} attackers next to it", m_back_off_wait_ms, threat.adjacent));
		}
	}
	if (m_back_off_wait_ms > 0 && !reached(now, *m_crowded_since_ms + m_back_off_wait_ms)) return false;
	m_back_off_ready_ms = now + rules.back_off_cooldown_ms;   // tried or not, not again before the cooldown
	m_crowded_since_ms.reset();

	navigator& nav = session.navigation();
	const map_grid* grid = context.world.maps.get(nav.map_name());
	if (!grid) return false;
	const tile_pos from = nav.position();
	const std::string map = nav.map_name();
	std::vector<tile_pos> crowd;
	for (const pack_npc& npc : pack)
	{
		if (npc.attacking || npc.closing || chebyshev(npc.tile, from) <= 1) crowd.push_back(npc.tile);   // engaged, or next to it
	}
	const auto usable = [&](tile_pos tile)
	{
		return !in_danger(m_zones, map, tile) && m_walk_bounds.keeps(from, tile) && standable(*grid, nav, from, tile)
			&& !nav.view().blocked(tile.x, tile.y, now);   // standable: no hazard tile
	};
	const auto open = [grid](tile_pos tile) { return grid->walkable(tile.x, tile.y); };
	const auto tile = back_off_tile(from, crowd, rules.back_off_min_tiles, rules.back_off_max_tiles, usable, open);
	const tile_filter avoid = [zones = m_zones, hazards = nav.hazards(), map](int x, int y) { return in_danger(zones, map, {x, y}) || in_hazard(hazards, {x, y}); };
	if (!tile || !nav.walk_to(map, tile->x, tile->y, travel_pace::flee, avoid))
	{
		hb::logger::debug<hb::log_channel::brain>("{}: pack: nowhere to back off to from {} attackers next to it at ({},{})", session.account(),
			threat.adjacent, from.x, from.y);
		return false;
	}
	++m_back_off_count;
	think(thought_kind::fight, session.account(), std::format("pack: backs off from {} attackers next to it ({} closing) at ({},{}) to ({},{}), {} "
		"open sides there{}", threat.adjacent, threat.closing, from.x, from.y, tile->x, tile->y, open_sides(*tile, open),
		m_back_off_wait_ms > 0 ? ", late" : ""), hb::logger::level::debug);
	m_hold_until_ms.reset();
	m_target_since_ms = now;   // the step back gets hold_ms (update_back_off)
	m_phase = phase::back_off;
	return true;
}

bool hunt_task::check_box_in(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	const pack_settings& rules = context.config.pack;
	const int free = nav.free_sides(now);
	// Open ground (the common case) builds no pack: the free sides alone clear it
	std::optional<threat_count> threat;
	if (free <= rules.box_in_free_sides) threat = count_threat(pack_of(context, now), nav.position());
	const bool boxed = threat && free == 0 && threat->adjacent > 0;
	// Once the ring has closed, any side that opens (its weakest attacker killed) is the way out, however few stand next to it now
	const bool opened = threat && m_box_closed && free > 0 && threat->adjacent > 0;
	const bool risk = threat && (box_in_risk(free, *threat, rules) || opened);
	if (episode_quiet(m_box_quiet_ms, boxed || risk, context, now))
	{
		m_box_since_ms.reset();
		m_box_closed = false;
		m_box_counted = false;
		m_ring_walk_stalled = false;
	}
	// While the walk-out is the navigator's task, whether it went nowhere: kept once another task replaces it (the fight's)
	if (m_ring_walk_since_ms && nav.task_serial() == m_ring_walk_serial)
	{
		// A walk-out that already ended with no step went nowhere, however soon it ended
		const bool ended_empty = nav.status() != task_status::running && nav.task_stats().steps_confirmed == 0;
		m_ring_walk_stalled = ended_empty
			|| ring_walk_released(now - *m_ring_walk_since_ms, nav.task_stats().steps_confirmed, rules.ring_walk_stall_ms, false);
	}
	if (boxed) m_box_closed = true;
	if (!boxed && !risk) return false;
	const bot_session& session = context.session;
	if (!m_box_since_ms)
	{
		// One decision an episode: a slip walks out late, as a late back-off waits (HH-0688; sizes pack.box_in_slip_mild and _gross)
		m_box_since_ms = now;
		const wits wit = context.brain.mind();
		const double wait_size = wit.grow(rules.box_in_slip_mild, rules.box_in_slip_gross);
		m_box_wait_ms = risk && wit.slips(context.random) ? static_cast<bot_time>(rules.back_off_cooldown_ms * wait_size) : 0;
		if (m_box_wait_ms > 0)
		{
			wit.note(session.account(), "box_in", std::format("waits {} ms with {} of 8 sides free and {} attackers next to it", m_box_wait_ms,
				free, threat->adjacent));
		}
		note_box_in(context, free, *threat);
	}
	// Ringed: no walk can start; the scan takes the attacker with the least HP left, whose death opens a side
	if (boxed || nav.busy() || m_caster.holding() || !reached(now, m_box_retry_ms) || !reached(now, *m_box_since_ms + m_box_wait_ms)) return false;
	// The last walk-out went nowhere (its hold released on the stall): it fights where it stands, and walks again once its target is gone
	if (!ring_leave_allowed(m_target != 0, m_ring_walk_stalled)) return false;
	m_box_retry_ms = now + context.config.escape.leg_retry_ms;
	if (m_target != 0) drop_target(context, now, ignore_gave_up_ms, give_up::pack, "a ring is closing round it");
	else if (nav.status() == task_status::running) nav.cancel();
	roam(context, now, threat->centre, rules.disengage_tiles);
	if (m_phase != phase::roam) return false;   // no tile to walk to: tried again leg_retry_ms later
	m_wary_until_ms = now + rules.disengage_cooldown_ms;
	m_ring_walk_since_ms = now;
	m_ring_walk_serial = nav.task_serial();
	m_ring_walk_stalled = false;
	const tile_pos at = nav.position();
	think(thought_kind::fight, session.account(), std::format("pack: walks out of a closing ring at ({},{}): {} of 8 sides free, {} attackers next "
		"to it, {} closing", at.x, at.y, free, threat->adjacent, threat->closing));
	if (!m_defend)
	{
		// Rings again and again: it leaves the spot. The episode's first try counts at once, so walk-outs that go nowhere still drive it off
		if (box_in_flight_counts(!m_box_counted, 0)) note_flight(context, now);
		else count_flight_if_walked(nav);
		m_box_counted = true;
	}
	return true;
}

bool hunt_task::walking_out_of_ring(const task_context& context, bot_time now, bool boxed) const
{
	const navigator& nav = context.session.navigation();
	const bool walking = m_ring_walk_since_ms && nav.status() == task_status::running && nav.task_serial() == m_ring_walk_serial;
	if (!walking) return false;
	const pack_settings& rules = context.config.pack;
	const bot_session& session = context.session;
	const bool at_retreat_line = should_retreat(session.hp(), session.character().max_hp, context.brain.knowledge().traits().caution,
		threat_round(session, context.data, now, context.config.escape.attacker_memory_ms));
	const bool released = ring_walk_released(now - *m_ring_walk_since_ms, nav.task_stats().steps_confirmed, rules.ring_walk_stall_ms, at_retreat_line);
	return ring_walk_holds(*m_ring_walk_since_ms + rules.ring_walk_hold_ms, walking, boxed, released, now);
}

bool hunt_task::check_boxed_recall(task_context& context, bot_time now)
{
	const int wait_s = context.config.pack.boxed_recall_seconds;
	if (context.session.navigation().free_sides(now) > 0)
	{
		m_boxed_since_ms.reset();
		m_boxed_recalled = false;
		return false;
	}
	if (!m_boxed_since_ms) m_boxed_since_ms = now;
	if (wait_s <= 0 || m_boxed_recalled || !reached(now, *m_boxed_since_ms + static_cast<bot_time>(wait_s) * 1000) || !reached(now, m_boxed_retry_ms))
		return false;
	bot_session& session = context.session;
	if (!context.brain.can_recall(session)) return false;
	m_boxed_retry_ms = now + context.config.escape.leg_retry_ms;
	if (!context.brain.survival().use_recall(session, context.data, now)) return false;
	m_boxed_recalled = true;   // one read an episode
	think(thought_kind::fight, session.account(), std::format("boxed in for {} s with no side opening: reads a recall scroll", wait_s));
	return true;
}

void hunt_task::note_box_in(task_context& context, int free, const threat_count& threat)
{
	const bot_session& session = context.session;
	const navigator& nav = session.navigation();
	think(thought_kind::fight, session.account(), std::format("pack: {} at {} ({},{}): {} of 8 sides free, {} attackers next to it, {} closing",
		free == 0 ? "boxed in; fights the weakest next to it to open a way out" : "nearly boxed in", nav.map_name(), nav.position().x,
		nav.position().y, free, threat.adjacent, threat.closing));
	// A spot that rings it is a bad one: the open visit ends badly, or (a defence, a visit closed) the last spot on this map pays
	if (m_visit_since_ms)
	{
		m_visit_boxed = true;
		context.brain.share_box_in(nav.map_name(), nav.position(), m_spot.key());
	}
	else
	{
		context.brain.note_box_in(nav.map_name(), nav.position());
	}
}

void hunt_task::log_pack_summary(const task_context& context, bot_time now, bool force)
{
	const bot_time interval_ms = static_cast<bot_time>(context.config.pack.summary_seconds) * 1000;
	if (m_next_summary_ms == 0) m_next_summary_ms = now + interval_ms;
	if (!force && !reached(now, m_next_summary_ms)) return;
	m_next_summary_ms = now + interval_ms;
	int samples = 0;
	for (const int count : m_adjacent_samples) samples += count;
	if (samples == 0 && m_back_off_count == 0 && m_disengage_count == 0 && m_pack_rejects == 0) return;
	const auto& s = m_adjacent_samples;
	hb::logger::debug<hb::log_channel::brain>("{}: pack summary: seconds fighting with 0/1/2/3/4+ attackers next to it {}/{}/{}/{}/{}, max {}; "
		"{} back-offs, {} disengages, {} scans passed over a pack", context.session.account(), s[0], s[1], s[2], s[3], s[4], m_summary_max_adjacent,
		m_back_off_count, m_disengage_count, m_pack_rejects);
	m_adjacent_samples = {};
	m_summary_max_adjacent = 0;
	m_back_off_count = 0;
	m_disengage_count = 0;
	m_pack_rejects = 0;
}

void hunt_task::close_fight_pack(const task_context& context)
{
	if (m_fight_max_adjacent >= 2)
	{
		hb::logger::debug<hb::log_channel::brain>("{}: pack: fight with {} ({}) over, at most {} attackers next to it", context.session.account(),
			npc_name(context.data, m_target_config), m_target, m_fight_max_adjacent);
	}
	m_fight_max_adjacent = 0;
}

bool hunt_task::in_reach(tile_pos from, tile_pos target) const
{
	return m_by_spell ? in_cast_reach(from, target, m_cast_distance) : chebyshev(from, target) <= 1;
}

bool hunt_task::follow_target_hits(task_context& context, const seen_entity& target, const engagement& seen, int dry_limit, bot_time now)
{
	bot_session& session = context.session;
	m_dry_limit = dry_limit;
	if (target.hits_taken > m_hits_seen)
	{
		const int landed = target.hits_taken - m_hits_seen;
		m_hits_seen = target.hits_taken;
		// Its weapon should wear now (a pending equip is checked against that), but only for a swing's hit that can be its own (HH-0664
		// review 1); a spell wears nothing
		const bool others_hitting = (seen.player_last_ms && now - *seen.player_last_ms < courtesy_ms)
			|| (m_extra_last_ms && now - *m_extra_last_ms < courtesy_ms);
		if (!m_by_spell && own_landed_hit(m_swings, m_swings_at_hit, others_hitting)) session.note_landed_hit();
		m_swings_at_hit = m_swings;
		m_dry_swings = 0;
		if (target.damage_taken > m_damage_seen)
		{
			m_damage_seen = target.damage_taken;
			m_zero_hits = 0;
		}
		else if ((m_zero_hits += landed) >= max_zero_damage_hits)
		{
			// Its hits land and do nothing (it absorbs them, or bare hands round down to 0): it will not die for this bot
			++m_damage_record[m_target_config].second;
			const tile_pos tile = target.tile;
			drop_target(context, now, unkillable_ignore_ms, give_up::dry_swings, std::format("{} hits in a row did no damage", m_zero_hits));
			roam(context, now, tile, retreat_distance);
			return false;
		}
	}
	else if (m_swings > 0 && ++m_dry_swings >= dry_limit)
	{
		drop_target(context, now, ignore_gave_up_ms, give_up::dry_swings, std::format("{} {} without damage", m_dry_swings, m_by_spell ? "casts" : "swings"));
		if (!m_by_spell) session.distrust_combat_mode();   // the swings may never have counted: toggle again and let the echo say
		return false;
	}
	return true;
}

/// <summary>Every monster in view but the target as an area cast sees it (HH-0748 step 3): contested when
/// a player's sign on it came within courtesy_ms or a player stands next to it (d-159, as player_engaged reads it; damage on it is not read,
/// the splash itself would cause that). A spell or an arrow from a player leaves no sign, so such a fight goes unseen: a known limit. Only
/// the pack's prey (fill_pack: HP left, best hit) is a target; a guard, a boss, a summon or a kind the data lacks is a veto.</summary>
std::vector<area_neighbour> area_neighbours(const task_context& context, const std::vector<pack_npc>& pack, int target_id, bot_time now)
{
	const std::vector<tile_pos> players = context.session.navigation().view().player_tiles();
	std::vector<area_neighbour> monsters;
	for (const seen_entity* npc : context.session.navigation().view().npcs())
	{
		if (npc->id == target_id) continue;
		const auto in_pack = std::find_if(pack.begin(), pack.end(), [&](const pack_npc& entry) { return entry.id == npc->id; });
		area_neighbour monster;
		monster.tile = npc->tile;
		monster.contested = (npc->player_last_ms && now - *npc->player_last_ms < courtesy_ms)
			|| std::any_of(players.begin(), players.end(), [&](tile_pos tile) { return chebyshev(tile, npc->tile) <= 1; });
		monster.prey = in_pack != pack.end();
		if (monster.prey)
		{
			monster.hp_left = in_pack->hp_left;
			monster.max_damage = in_pack->max_damage;
		}
		monsters.push_back(monster);
	}
	return monsters;
}

std::vector<tile_pos> area_veto_tiles(const navigator& nav, const std::vector<area_neighbour>& monsters)
{
	std::vector<tile_pos> tiles = nav.view().player_tiles();
	for (const area_neighbour& monster : monsters)
	{
		if (monster.contested || !monster.prey) tiles.push_back(monster.tile);
	}
	return tiles;
}

void hunt_task::fight_by_spell(task_context& context, const seen_entity& target, const engagement& seen, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	const magic_settings& magic = context.config.magic;
	if (m_caster.active())
	{
		if (m_caster.holding() && m_cast_at_target)
		{
			// The server snaps an id'd aim to the target's tile; an offset aim (id 0) follows the target by hand, kept when no tile is left
			// An offset cast puts the target in the ring (value_7..9), so it deals ring damage, not the spot damage
			if (m_offset_aim)
			{
				const std::vector<tile_pos> others = area_veto_tiles(nav, area_neighbours(context, pack_of(context, now), target.id, now));
				const auto moved = area_offset_tile(target.tile, m_offset_reach, magic.area_clearance_tiles, nav.position(), others);
				if (moved) m_offset_aim = moved;
				else if (!area_aim_safe(*m_offset_aim, m_offset_reach, magic.area_clearance_tiles, nav.position(), others))
				{
					m_offset_aim.reset();   // the old aim now covers the caster or someone else: never released there, the cast is dropped and re-planned
					abandon_cast(context);
					return;
				}
			}
			m_caster.aim(m_offset_aim.value_or(target.tile));
		}
		return;
	}
	if (nav.status() == task_status::running || nav.busy()) return;   // stepping back from what cuts its casts off
	if (!context.brain.casting(session, now))
	{
		// Out of MP (or backing off): the weapon from here, out of the bag now rather than at the next check (the brain's, HH-0687)
		turn_from_casting(context, target, 0, "out of casts", now);
		return;
	}
	// Casts cut off with its steps back spent (HH-0763: 54% of casts cut off in the overrun fights, 7% log-wide): no more casts into them
	if (casting_cut_off(m_precast_step_backs, magic.precast_step_back_max, m_cut_off_run, magic.cut_off_interrupts))
	{
		turn_from_casting(context, target, static_cast<bot_time>(magic.cut_off_weapon_seconds) * 1000, std::format("{} casts cut off in a row "
			"after {} steps back", m_cut_off_run, m_precast_step_backs), now);
		return;
	}
	const tile_pos from = nav.position();
	const int distance = chebyshev(from, target.tile);
	if (magic.kite_after_interrupts > 0 && m_interrupts_in_row >= magic.kite_after_interrupts && distance <= 1)
	{
		m_interrupts_in_row = 0;
		if (walk_away(context, target.tile, magic.kite_tiles, magic.kite_tiles + magic.kite_slack_tiles, travel_pace::flee))
		{
			hb::logger::debug<hb::log_channel::brain>("{}: steps back from {} ({}): its casts were cut off", session.account(),
				npc_name(context.data, m_target_config), m_target);
			return;
		}
	}
	if (!in_reach(from, target.tile))
	{
		m_target_since_ms = now;   // a fresh approach time: it moved off
		m_walk_target_tile.reset();
		m_phase = phase::approach;
		return;
	}
	if (session.character().combat_mode != true)
	{
		session.set_combat_mode(true);
		return;
	}
	if (!m_caster.free_hands(session, magic, context.data, now) || !nav.motion_ready(now)) return;
	// The server drops an attack spell cast from a no-attack tile without a word (HH-0739): off it first, or this target is given up
	const map_info* map = context.data.world().find_map(nav.map_name());
	if (attack_spell_refused_at(map, from))
	{
		if (++m_no_attack_exits > magic.no_attack_exit_max
			|| !walk_away(context, target.tile, 2, magic.no_attack_exit_tiles, travel_pace::approach, {}, 0, {}, map))
		{
			drop_target(context, now, ignore_gave_up_ms, give_up::no_cast_tile, "no tile to cast from outside a no-attack area");
		}
		return;
	}
	// A group round the target: a pit (HH-0748 step 5) instead of one cast at a time
	if (try_start_pit(context, target, now)) return;
	// A precast with a monster next to it, or closing in within the precast, is cut off by its first hit (HH-0739): step back first
	if (m_precast_step_backs < magic.precast_step_back_max)
	{
		const std::vector<pack_npc> others = pack_without_own_target(pack_of(context, now), target.id, from, m_cast_distance);
		if (const auto threat = precast_threat(magic, others, from, context.brain.cast_interrupt_share(), nav.cast_frames_ms()))
		{
			++m_precast_step_backs;
			if (walk_away(context, *threat, magic.kite_tiles, magic.kite_tiles + magic.kite_slack_tiles, travel_pace::flee, {}, 0, {}, map))
			{
				hb::logger::debug<hb::log_channel::brain>("{}: steps back from ({},{}) before casting at {} ({}): its hit would cut the cast off",
					session.account(), threat->x, threat->y, npc_name(context.data, m_target_config), m_target);
				return;
			}
		}
	}
	const bot_character& character = session.character();
	const npc_info* info = context.data.npc(target.config_id);
	if (!info) return;
	// The monsters in a spell's square are targets (HH-0748 step 3); a player, or a monster a player fights, vetoes it (d-159), so does a
	// splashed pack that would break the caster off (disengage_min_threat_share of its HP)
	const std::vector<area_neighbour> monsters = area_neighbours(context, pack_of(context, now), target.id, now);
	const std::vector<tile_pos> others = area_veto_tiles(nav, monsters);
	const std::vector<tile_pos> players = nav.view().player_tiles();
	const double threat_budget = context.config.pack.disengage_min_threat_share * std::max(character.max_hp, 1);
	const auto square_at = [&](tile_pos aim, int reach) { return scan_area(aim, reach, magic.area_clearance_tiles, players, monsters, threat_budget); };
	auto choice = choose_attack_spell(magic, context.data, character, *info, true);
	int in_area = 1;   // monsters the cast hits, the target included
	const int target_hp_left = std::max((info->hp_min + info->hp_max) / 2 - target.damage_taken, 1);   // as fill_pack reads it
	if (const auto group = choose_group_spell(magic, context.data, character, *info, target_hp_left,
		[&](int reach) -> std::optional<std::vector<int>>
		{
			const area_square square = square_at(target.tile, reach);
			if (square.vetoed) return std::nullopt;
			return square.hp_left;
		}))
	{
		choice = group->choice;
		in_area = group->targets;
	}
	if (choice)
	{
		// A defence shield only against hitters (HH-0748 step 4): the monsters attacking or closing in, over the casts left
		shield_threat threat;
		threat.max_hp = character.max_hp;
		threat.unconfirmed = m_shield_unconfirmed;
		for (const pack_npc& npc : pack_of(context, now))
		{
			if (npc.max_damage > 0 && (npc.attacking || npc.closing)) threat.damage += npc.max_damage;
		}
		const int casts_left = static_cast<int>(std::ceil(target_hp_left / std::max(choice->damage, 0.01)));
		threat.one_cast_kill = casts_left <= 1;
		const bot_time cast_cycle = landed_cast_cycle_ms(magic, cast_cycle_ms(magic, nav.cast_frames_ms()), context.brain.cast_interrupt_share());
		threat.fight_seconds = casts_left * cast_cycle / 1000.0;
		// The notice that the shield is up follows its release: a shield just released waits two release gaps before another is judged
		const bool just_cast = m_shield_cast_ms && now - *m_shield_cast_ms < 2 * release_gap(magic);
		if (!just_cast && cast_on_self(context, shield_to_cast(magic, context.data, character, threat), now))
		{
			m_shield_pending = true;
			return;
		}
	}
	const magic_info* spell = choice ? context.data.magic(choice->magic_id) : nullptr;
	std::optional<tile_pos> offset_aim;   // an area cast aimed off the target (id 0) from too close to step back
	if (const int reach = spell ? area_reach(*spell) : 0; reach > 0)
	{
		const int area_distance = area_cast_distance(magic, reach);
		const area_square direct = square_at(target.tile, reach);
		bool area_ok = !direct.vetoed;
		if (area_ok) in_area = 1 + static_cast<int>(direct.hp_left.size());
		const area_stance::type stance = area_stance_at(distance, reach, area_distance);
		if (area_ok && stance != area_stance::far_enough)
		{
			// Too close for the area: back off to the area distance first (HH-0748; it shares m_precast_step_backs with the threat step-back on
			// purpose: one budget of steps back per target), else, with the caster inside the area, aim at a tile that holds the target but not it
			if (m_precast_step_backs < magic.precast_step_back_max
				&& walk_away(context, target.tile, area_distance, area_distance + magic.kite_slack_tiles, travel_pace::flee, {}, 0, {}, map))
			{
				++m_precast_step_backs;
				m_cast_distance = std::clamp(std::max(m_cast_distance, area_distance + magic.kite_slack_tiles), 1, hb::shared::action::cast_range::rows_down);   // in reach from there
				hb::logger::debug<hb::log_channel::brain>("{}: steps back from {} ({}) to cast {} from {} tiles", session.account(),
					npc_name(context.data, m_target_config), m_target, spell->name, area_distance);
				return;
			}
			if (stance == area_stance::inside)   // outside the reach the area already spares the caster: cast at the target as before
			{
				offset_aim = area_offset_tile(target.tile, reach, magic.area_clearance_tiles, from, others);
				area_ok = false;
				if (offset_aim)
				{
					const area_square square = square_at(*offset_aim, reach);
					area_ok = !square.vetoed;
					in_area = 1 + static_cast<int>(square.hp_left.size());   // the target stands in the ring of the offset tile, not among them
				}
				m_offset_reach = reach;
			}
		}
		if (!area_ok)
		{
			choice = choose_attack_spell(magic, context.data, character, *info, false);
			in_area = 1;
		}
	}
	if (!choice) return;   // no MP for one: survival_guard drinks, or casting() turns to the weapon
	// A slip casts a weaker spell (HH-0688), rolled once a release while no run of them is on: one release for a bright bot, a run of up to
	// the casts its best spell needs to kill this kind for a new player (wits::count). The weaker one is never an area spell, so the area
	// rule above holds
	const wits wit = context.brain.mind();
	if (m_spell_roll_cast != m_casts)
	{
		m_spell_roll_cast = m_casts;
		if (m_weaker_casts > 0) --m_weaker_casts;
		if (m_weaker_casts == 0 && wit.slips(context.random)) m_weaker_casts = wit.count(context.random, choice->casts);
	}
	const std::optional<spell_choice> best_choice = choice;
	if (m_weaker_casts > 0)
	{
		if (const auto weaker = weaker_attack_spell(magic, context.data, character, *info, *choice)) choice = weaker;
	}
	const magic_info& chosen = *context.data.magic(choice->magic_id);
	// A fizzle or a resist leaves no damage entry: the give-up allows the misses its chances expect (HH-0668 review M1)
	const int dry_limit = dry_cast_limit(magic, cast_chance(character, chosen) * spell_hit_chance(magic, character, chosen, *info));
	if (!follow_target_hits(context, target, seen, dry_limit, now)) return;
	if (area_reach(chosen) <= 0) offset_aim.reset();   // a slip's weaker spell is aimed at the target
	const tile_pos aim = offset_aim.value_or(target.tile);
	if (!m_caster.begin(session, context.data, choice->magic_id, aim, offset_aim ? 0 : target.id, now)) return;
	m_offset_aim = offset_aim;
	m_cast_at_target = true;
	m_no_attack_exits = 0;
	if (choice->magic_id != best_choice->magic_id)
	{
		const magic_info* best_spell = context.data.magic(best_choice->magic_id);
		wit.note(session.account(), "spell", std::format("{} ({} casts to kill) instead of {} ({}) at {}", chosen.name, choice->casts,
			best_spell ? best_spell->name : "?", best_choice->casts, npc_name(context.data, m_target_config)));
	}
	hb::logger::debug<hb::log_channel::brain>("{}: casts {} at {} ({}) on ({},{}), {} tiles, {} MP{}", session.account(),
		chosen.name, npc_name(context.data, m_target_config), m_target, target.tile.x, target.tile.y, distance, character.mp,
		area_reach(chosen) > 0 ? std::format(", {} in area", in_area) : std::string());
}

bool hunt_task::cast_on_self(task_context& context, std::optional<int> magic_id, bot_time now)
{
	bot_session& session = context.session;
	if (!magic_id || m_caster.active() || !hands_free_for_casting(context.data, session.character())) return false;
	const navigator& nav = session.navigation();
	if (!m_caster.begin(session, context.data, *magic_id, nav.position(), nav.view().own_id(), now)) return false;
	m_cast_at_target = false;
	const magic_info* spell = context.data.magic(*magic_id);
	hb::logger::debug<hb::log_channel::brain>("{}: casts {} on itself at {}/{} HP, {} MP", session.account(), spell ? spell->name : "?", session.hp(),
		session.character().max_hp, session.character().mp);
	return true;
}

void hunt_task::on_cast(task_context& context, cast_outcome outcome, bot_time now)
{
	if (outcome == cast_outcome::none) return;
	const bool trace_release = outcome == cast_outcome::released && context.config.magic.trace_casts && traces_cast();   // before note_pit_cast clears the pit's area_cast
	if (m_pit.active && !m_shield_pending)
	{
		// A pit's tag or area cast: the kill credit runs from any release; the area cast's line is what a reviewer counts live
		if (note_pit_cast(m_pit.cast, outcome, now))
		{
			hb::logger::log<hb::log_channel::brain>("{}: pit: cast hit {} (cast {} of the pit)", context.session.account(), m_pit.aim_count,
				m_pit.cast.casts);
		}
	}
	if (outcome == cast_outcome::released)
	{
		m_cast_traced = trace_release;
		if (m_cast_traced)
		{
			cast_tracker& trace = context.brain.cast_trace();
			if (m_trace_owner == 0) m_trace_owner = trace.new_owner();
			trace.note_release(context.session.navigation().view(), snapshot_cast(context), context.config.magic, now, m_trace_owner);
		}
		if (m_shield_pending) m_shield_cast_ms = now;   // the anti-recast window runs from the release
		// A release at the target is a swing: kill credit and the courtesy count run from it
		if (m_cast_at_target && m_target != 0)
		{
			if (!m_first_swing_ms)
			{
				m_first_swing_ms = now;
				m_losses.clear();   // it reached a target: no pick-and-lose loop (HH-0700 review)
			}
			m_last_swing_ms = now;
			++m_swings;
			++m_casts;
		}
		return;
	}
	if (std::exchange(m_cast_traced, false) && (outcome == cast_outcome::landed || outcome == cast_outcome::fizzled || outcome == cast_outcome::unpaid))
	{
		context.brain.cast_trace().note_answer(outcome, context.session.character().mp);
	}
	if (m_shield_pending)
	{
		// A shield no mana fall confirmed counts against this target (shield_retry_max); a landed one clears the count
		m_shield_pending = false;
		m_shield_unconfirmed = outcome == cast_outcome::landed ? 0 : m_shield_unconfirmed + 1;
	}
	if (outcome == cast_outcome::interrupted)
	{
		++m_interrupts_in_row;
		++m_cut_off_run;
	}
	else if (outcome == cast_outcome::landed) m_interrupts_in_row = m_cut_off_run = 0;
	if (m_cast_at_target && m_target != 0) ++m_target_casts[static_cast<std::size_t>(outcome)];
	context.brain.note_cast(outcome, now);
	const magic_info* spell = context.data.magic(m_caster.magic_id());
	hb::logger::debug<hb::log_channel::brain>("{}: cast of {} {}", context.session.account(), spell ? spell->name : "?", cast_outcome_name(outcome));
}

bool hunt_task::traces_cast() const
{
	return traces_attack_cast(m_shield_pending, m_cast_at_target && m_target != 0, m_pit.active && m_pit.cast.area_cast);
}

cast_snapshot hunt_task::snapshot_cast(task_context& context) const
{
	const navigator& nav = context.session.navigation();
	const world_view& view = nav.view();
	const bot_character& character = context.session.character();
	const magic_info* spell = context.data.magic(m_caster.magic_id());
	cast_snapshot shot;
	shot.magic_id = m_caster.magic_id();
	shot.from = nav.position();
	shot.aim = m_caster.aim_tile();
	shot.target_tile = shot.aim;
	shot.mp_before = character.mp;
	shot.distance = chebyshev(shot.from, shot.aim);
	shot.out_of_range = !hb::shared::action::in_cast_range(shot.aim.x - shot.from.x, shot.aim.y - shot.from.y);
	const auto watch = [&shot](const seen_entity& entity)
	{
		if (shot.watched < shot.watch.size()) shot.watch[shot.watched++] = {entity.id, entity.life, entity.hits_taken, entity.damage_taken};
	};
	if (m_cast_at_target && m_target != 0)
	{
		shot.target_id = m_target;
		shot.has_target = true;
		shot.config_id = m_target_config;
		if (const seen_entity* target = view.find(m_target))
		{
			shot.target_tile = target->tile;
			shot.damage_before = target->damage_taken;
			shot.target_watched = true;
			watch(*target);
		}
		else shot.target_dead_before = view.death_of(m_target) != nullptr;   // out of view already: not watched (a reused id would read as it), the tracker marks it gone
		if (const npc_info* info = context.data.npc(m_target_config); info && spell)
		{
			shot.hp_max = info->hp_max;
			shot.hit_chance = cast_chance(character, *spell) * spell_hit_chance(context.config.magic, character, *spell, *info);
		}
	}
	if (spell && area_reach(*spell) > 0)
	{
		const int reach = area_reach(*spell);
		for (const seen_entity* npc : view.npcs())
		{
			if (npc->id != shot.target_id && chebyshev(npc->tile, shot.aim) <= reach) watch(*npc);
		}
	}
	shot.in_area = shot.watched;
	return shot;
}

void hunt_task::feed_cast_trace(task_context& context, bot_time now)
{
	const magic_settings& magic = context.config.magic;
	if (!magic.trace_casts) return;
	cast_tracker& trace = context.brain.cast_trace();
	if (trace.tracked() == 0 && trace.finished().empty()) return;
	if (m_trace_owner == 0) m_trace_owner = trace.new_owner();
	trace.update(context.session.navigation().view(), magic, now, m_trace_owner);
	const std::string& account = context.session.account();
	for (const traced_cast& cast : trace.finished())
	{
		// A landed, shared or fizzled cast is only counted (the summary): the feed carries the casts that cost mana and did nothing
		if (cast.cause == cast_cause::landed || cast.cause == cast_cause::shared || cast.cause == cast_cause::fizzled) continue;
		const magic_info* spell = context.data.magic(cast.shot.magic_id);
		think(thought_kind::fight, account, cast_report_line(cast, spell ? spell->name : "?", npc_name(context.data, cast.shot.config_id), magic),
			hb::logger::level::debug);
	}
	trace.clear_finished();
	if (const auto summary = trace.take_summary(magic.trace_summary_casts)) think(thought_kind::fight, account, cast_summary_line(*summary));
}

void hunt_task::abandon_cast(task_context& context)
{
	m_caster.abandon(context.session);
	if (!m_caster.active()) m_shield_pending = false;   // a shield dropped before its release has no answer to count; a released one keeps its answer pending
}

void hunt_task::on_target_died(task_context& context, const seen_death& death, bot_time now)
{
	abandon_cast(context);
	close_fight_pack(context);
	m_dawdle_ms = 0;   // a dawdle from a loot run cut short is not carried to this one
	m_fought_ms.erase(m_target);   // dead: its id may come back as another monster
	const std::string& account = context.session.account();
	const bool credited = m_swings > 0 && m_last_swing_ms && death.at_ms - *m_last_swing_ms <= kill_credit_ms;
	const std::string name = npc_name(context.data, m_target_config);
	if (!credited)
	{
		hb::logger::log<hb::log_channel::brain>("{}: {} ({}) died, not its kill (swings {}); its drops are not taken", account, name, m_target,
			m_swings);
		m_target = 0;
		pause(context, now);
		return;
	}
	m_kills.push_back({m_target, m_target_config, death.tile, death.at_ms});
	++m_kill_count;
	// Any cast at it (spells, then the weapon once the MP ran out) makes it a kill by spell: its swing count is not a weapon's
	context.brain.note_kill(m_target_config, m_swings, m_damage_taken, m_hits_taken, m_casts > 0);
	++m_damage_record[m_target_config].first;
	const std::string blows = m_casts == m_swings ? "casts" : m_casts > 0 ? std::format("swings and casts ({} casts)", m_casts) : "swings";
	think(thought_kind::target, account, std::format("killed {} ({}) at ({},{}) in {} {}, {:.1f} s, took {} damage in {} hits (kill {} this hunt)",
		name, m_target, death.tile.x, death.tile.y, m_swings, blows, (now - m_target_since_ms) / 1000.0, m_damage_taken, m_hits_taken, m_kill_count));
	m_target = 0;
	m_loot_tile.reset();
	m_idle_hp = context.session.hp();   // hits from the fight are not hits on the loot run
	m_hit_pending = false;
	m_phase = phase::loot;
	// A slow reaction (HH-0688): after the loot it stands a while before it looks for the next monster, one of its own idle pauses (1-5 s
	// at its pause_scale) from half one for a bright bot to two for a new player; a hit is answered at once all the same (on_hit_idle)
	const wits wit = context.brain.mind();
	if (wit.slips(context.random))
	{
		const double scale = context.brain.knowledge().traits().pause_scale;
		const hunt_settings& rules = context.config.hunt;
		const double size = wit.grow(rules.dawdle_slip_mild, rules.dawdle_slip_gross);
		m_dawdle_ms = static_cast<bot_time>(random_between(context.random, rules.dawdle_min_ms, rules.dawdle_max_ms) * scale * size);
		wit.note(account, "dawdle", std::format("stands {} ms after the kill before it looks for the next monster", m_dawdle_ms));
	}
}

std::optional<tile_pos> hunt_task::next_loot_tile(task_context& context, bot_time now)
{
	const navigator& nav = context.session.navigation();
	const tile_pos from = nav.position();
	std::optional<tile_pos> best;
	for (const own_kill& kill : m_kills)
	{
		if (std::find(m_loot_skipped.begin(), m_loot_skipped.end(), kill.tile) != m_loot_skipped.end()) continue;
		const std::vector<ground_item>* stack = nav.view().items_at(kill.tile);
		if (!stack) continue;
		const ground_item& top = stack->back();
		if (!own_drop(top.source_npc, top.dropped, top.seen_ms, m_kills, now)) continue;  // another's item on top: the tile is not its to empty
		if (recently_left(m_left_drops, kill.tile, top.item_id, now)) continue;   // judged a moment ago (HH-0734): not again, not logged again
		const loot_settings& rules = context.config.errands.loot;
		const item_judgement verdict = judge_item(context.data, context.session.character(), top.item_id, top.count,
			context.brain.knowledge().traits().greed, is_caster(context.data, context.session.character(), context.brain.build()),
			context.session.refused_equips(), rules);
		if (verdict.verdict == keep_verdict::leave)
		{
			hb::logger::log<hb::log_channel::brain>("{}: leaves {} x{} at ({},{}): {}", context.session.account(), item_name(context.data, top.item_id),
				top.count, kill.tile.x, kill.tile.y, verdict.reason);
			context.brain.note_items(0, 1);
			m_loot_skipped.push_back(kill.tile);
			remember_left(m_left_drops, kill.tile, top.item_id, now, static_cast<bot_time>(rules.left_memory_seconds) * 1000);
			continue;
		}
		if (nav.view().occupied(kill.tile.x, kill.tile.y) && kill.tile != from) continue;   // someone stands on it
		if (!best || chebyshev(from, kill.tile) < chebyshev(from, *best)) best = kill.tile;
	}
	return best ? best : free_gold_tile(context, now);
}

std::optional<tile_pos> hunt_task::free_gold_tile(task_context& context, bot_time now)
{
	const loot_settings& rules = context.config.errands.loot;
	if (rules.free_gold_detour_tiles <= 0 || m_defend || m_travel_answer || wrapping_up(now) || too_hurt(context) || context.brain.social_hold(now))
	{
		return std::nullopt;
	}
	const navigator& nav = context.session.navigation();
	const world_view& view = nav.view();
	const tile_pos from = nav.position();
	std::vector<gold_pile> piles;
	for (const tile_pos tile : view.item_tiles())
	{
		const ground_item& top = view.items_at(tile)->back();
		if (top.item_id != item_ids::ItemId::Gold || chebyshev(from, tile) > rules.free_gold_detour_tiles) continue;
		if (std::find(m_loot_skipped.begin(), m_loot_skipped.end(), tile) != m_loot_skipped.end() || recently_left(m_left_drops, tile, top.item_id, now)
			|| recently_left(m_gold_failed, tile, top.item_id, now))
		{
			continue;
		}
		if (view.occupied(tile.x, tile.y) && tile != from) continue;   // someone stands on it
		if (in_danger(m_zones, nav.map_name(), tile) || in_hazard(nav.hazards(), tile) || !m_walk_bounds.keeps(from, tile)) continue;
		piles.push_back({tile, top.seen_ms});
	}
	if (piles.empty()) return std::nullopt;
	std::vector<tile_pos> players;
	for (const seen_entity* player : view.players())
	{
		if (player_contests(player->active_ms, now, context.config.hunt.contest_active_ms)) players.push_back(player->tile);
	}
	const std::optional<tile_pos> tile = pick_free_gold(piles, from, players, now, rules);
	if (!tile) return std::nullopt;
	// The bag-room rules hold for free gold too (too heavy, bag full)
	const ground_item& top = view.items_at(*tile)->back();
	const item_judgement verdict = judge_item(context.data, context.session.character(), top.item_id, top.count,
		context.brain.knowledge().traits().greed, is_caster(context.data, context.session.character(), context.brain.build()),
		context.session.refused_equips(), rules);
	if (verdict.verdict == keep_verdict::keep) return tile;
	hb::logger::log<hb::log_channel::brain>("{}: leaves free gold x{} at ({},{}): {}", context.session.account(), top.count, tile->x, tile->y,
		verdict.reason);
	remember_left(m_left_drops, *tile, top.item_id, now, static_cast<bot_time>(rules.left_memory_seconds) * 1000);
	return std::nullopt;
}

bool hunt_task::go_for_free_gold(task_context& context, bot_time now)
{
	navigator& nav = context.session.navigation();
	const bool walking = nav.status() == task_status::running;
	if (nav.busy() || (walking && nav.pace() == travel_pace::flee)) return false;
	const std::optional<tile_pos> tile = free_gold_tile(context, now);
	if (!tile) return false;
	if (walking) nav.cancel();
	hb::logger::log<hb::log_channel::brain>("{}: goes for free gold x{} at ({},{}), {} tiles off", context.session.account(),
		nav.view().items_at(*tile)->back().count, tile->x, tile->y, chebyshev(nav.position(), *tile));
	m_loot_tile.reset();
	m_phase = phase::loot;
	return true;
}

void hunt_task::give_up_loot_tile(task_context& context, tile_pos tile, bot_time now)
{
	m_loot_skipped.push_back(tile);
	const std::vector<ground_item>* stack = context.session.navigation().view().items_at(tile);
	if (!stack) return;
	const ground_item& top = stack->back();
	const loot_settings& rules = context.config.errands.loot;
	// Free gold has no loot window to end the tries: its own memory, with a floor
	if (top.item_id == item_ids::ItemId::Gold && !own_drop(top.source_npc, top.dropped, top.seen_ms, m_kills, now))
	{
		remember_failed_gold(m_gold_failed, tile, top.item_id, now, rules);
		return;
	}
	remember_left(m_left_drops, tile, top.item_id, now, static_cast<bot_time>(rules.left_memory_seconds) * 1000);
}

void hunt_task::settle_pickups(task_context& context)
{
	if (!m_obtained_before) return;
	const int gained = context.session.character().items_obtained - *m_obtained_before;
	if (gained > 0)
	{
		m_item_count += gained;
		context.brain.note_items(gained, 0);
	}
	m_obtained_before.reset();
}

void hunt_task::update_loot(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	std::erase_if(m_kills, [now](const own_kill& kill) { return now - kill.at_ms > loot_window_ms; });
	if (nav.busy()) return;   // a pickup's ItemObtained and SetItem come before its confirm
	settle_pickups(context);
	if (take_hit(context))
	{
		on_hit_idle(context, now);   // something hits it while it loots: fight back or walk away, the loot can wait
		return;
	}
	if (too_hurt(context))
	{
		m_loot_tile.reset();
		pause(context, now);   // rest first; the loot is left
		return;
	}
	if (grace_over(now))
	{
		m_phase = phase::ending;   // the rest of the loot is left for the stop
		return;
	}

	if (session.character().cannot_carry > m_cannot_carry_before)
	{
		m_cannot_carry_before = session.character().cannot_carry;
		hb::logger::log<hb::log_channel::brain>("{}: cannot carry more; the loot is left", session.account());
		m_kills.clear();
		// Free gold too: the pile the server refused is not tried again (others are judged afresh by judge_item)
		if (m_loot_tile) give_up_loot_tile(context, *m_loot_tile, now);
	}

	const std::optional<tile_pos> tile = next_loot_tile(context, now);
	if (!tile)
	{
		// Drops come before the dying entry, so they are usually in already; a moment more for the rest
		const bool settled = m_kills.empty() || now - m_kills.back().at_ms > loot_settle_ms;
		if (!settled) return;
		m_loot_tile.reset();
		m_loot_skipped.clear();
		const bot_time dawdle = std::exchange(m_dawdle_ms, 0);
		m_next_scan_ms = now + dawdle;
		if (wrapping_up(now))
		{
			m_phase = phase::ending;
			return;
		}
		if (dawdle > 0)
		{
			pause(context, now);
			m_pause_until_ms = std::max(m_pause_until_ms, m_next_scan_ms);
		}
		else if (!scan(context, now))
		{
			pause(context, now);
		}
		return;
	}
	if (m_loot_tile != tile)
	{
		m_loot_tile = tile;
		m_loot_tile_since_ms = now;
	}
	else if (reached(now, m_loot_tile_since_ms + loot_tile_timeout_ms))
	{
		hb::logger::log<hb::log_channel::brain>("{}: could not loot ({},{}) in {} s; left", session.account(), tile->x, tile->y,
			loot_tile_timeout_ms / 1000);
		give_up_loot_tile(context, *tile, now);
		return;
	}

	if (nav.position() != *tile)
	{
		if (nav.status() == task_status::running || !reached(now, m_next_replan_ms)) return;
		m_next_replan_ms = now + replan_spacing_ms;
		// The way to the loot keeps out of the danger zones and hazards, as a roam does (HH-0768: free gold may lie past one)
		const tile_filter avoid = [zones = m_zones, hazards = nav.hazards(), map = std::string(nav.map_name())](int x, int y)
		{
			return in_danger(zones, map, {x, y}) || in_hazard(hazards, {x, y});
		};
		if (!nav.walk_to(nav.map_name(), tile->x, tile->y, travel_pace::approach, avoid, true))
		{
			hb::logger::debug<hb::log_channel::brain>("{}: no path to loot at ({},{}); left", session.account(), tile->x, tile->y);
			give_up_loot_tile(context, *tile, now);
		}
		return;
	}
	const ground_item& top = nav.view().items_at(*tile)->back();
	const int item_id = top.item_id;
	const int count = top.count;
	const bool free_gold = !own_drop(top.source_npc, top.dropped, top.seen_ms, m_kills, now);   // the only other item a loot run takes
	m_obtained_before = session.character().items_obtained;
	const bot_time interval = random_between(context.random, pickup_jitter_min_ms, pickup_jitter_max_ms) + 300;
	if (nav.pick_up(interval) != motion_result::sent)
	{
		m_obtained_before.reset();
		return;
	}
	hb::logger::log<hb::log_channel::brain>("{}: picks up {}{} x{} at ({},{})", session.account(), free_gold ? "free " : "", item_name(context.data, item_id),
		count, tile->x, tile->y);
}

task_result hunt_task::update_ending(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	abandon_cast(context);
	if (m_caster.active()) return task_result::running;   // a release out: its answer first
	if (!m_door_leave_from.empty() && door_before_ending(context, now)) return task_result::running;   // the exit door's run (HH-0791)
	if (nav.status() == task_status::running) nav.cancel();
	if (nav.busy()) return task_result::running;
	settle_pickups(context);
	close_visit(context, now, visit_end::normal);
	// A risk leave goes the planned way first (HH-0791): the door when it is the quicker, else the scroll; each the other's fallback
	if (m_risk_leave && m_exit_plan.way == exit_way::door && door_before_ending(context, now)) return task_result::running;
	if (recall_before_ending(context, now)) return task_result::running;
	if (door_before_ending(context, now)) return task_result::running;
	// Combat mode off again, as a player puts the weapon away (it also blocks party invites and trades); a toggle sent just before
	// is waited out, up to ending_timeout_ms
	if (!m_ending_since_ms) m_ending_since_ms = now;
	// An unknown mode gets one toggle, and the echo settles it
	if (session.character().combat_mode != false && !reached(now, *m_ending_since_ms + ending_timeout_ms))
	{
		session.set_combat_mode(false);
		return task_result::running;
	}
	log_pack_summary(context, now, true);
	const hunt_counters& counters = context.brain.counters();
	const int casts = counters.casts_landed + counters.casts_fizzled + counters.casts_unpaid + counters.casts_interrupted + counters.casts_refused;
	think(thought_kind::spot, session.account(), std::format("{} over at {} after {:.1f} min: {} kills, {} items picked up{}", name(), m_spot.map,
		(now - m_started_ms) / 60000.0, m_kill_count, m_item_count, casts == 0 ? std::string()
		: std::format("; casts this session: {} landed, {} fizzled, {} unpaid (refused), {} interrupted, {} precasts refused", counters.casts_landed,
			counters.casts_fizzled, counters.casts_unpaid, counters.casts_interrupted, counters.casts_refused)));
	return task_result::finished;
}

} // namespace hb::bot_host
