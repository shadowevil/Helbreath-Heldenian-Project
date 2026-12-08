// bot_tasks_hunt_pit.cpp: the hunt's pit phase (HH-0748 step 5): the session side of bot_pit.h's decisions. Notes: bot_tasks_hunt.h.

#include "bot_brain.h"
#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_intelligence.h"
#include "bot_log_channels.h"
#include "bot_magic.h"
#include "bot_pit.h"
#include "bot_spots.h"
#include "bot_survival.h"
#include "bot_tasks_hunt.h"
#include "game/action/cast_range.h"
#include "log.h"
#include <algorithm>
#include <cstdlib>
#include <format>
#include <utility>

namespace hb::bot_host
{

bool hunt_task::try_start_pit(task_context& context, const seen_entity& target, bot_time now)
{
	const magic_settings& magic = context.config.magic;
	if (m_pit.active || m_defend || !magic.pit_tactic || wrapping_up(now) || !reached(now, m_pit_retry_ms)) return false;
	const bot_session& session = context.session;
	const navigator& nav = session.navigation();
	const bot_character& character = session.character();
	// Its own state first (cheap): hurt, short of health potions or poisoned, no group is scanned
	const survival_view state = context.brain.view_of(session, true);
	pit_entry entry;
	entry.hp = session.hp();
	entry.burst = state.burst_damage;
	entry.max_hp = character.max_hp;
	entry.health_potions = state.health_items;
	entry.poisoned = state.poisoned;
	entry.sp = character.sp;
	entry.max_sp = character.max_sp;
	if (pit_vitals_refusal(magic, entry) != pit_refusal::none) return false;
	const int gap = pit_gap(magic, nav.cast_frames_ms());
	const std::vector<tile_pos> players = nav.view().player_tiles();
	// The target's neighbourhood: prey a pit can hold (no caster, nothing that hits from the gap), not contested, not left alone; anything
	// else there is a blocker the group must keep clear of
	const int near_tiles = 2 * magic.pit_group_radius_tiles;   // derived: a member within the radius of a middle within the radius of the target
	std::vector<const seen_entity*> candidates;
	std::vector<tile_pos> prey;
	std::vector<tile_pos> blockers;
	for (const seen_entity* npc : nav.view().npcs())
	{
		if (chebyshev(npc->tile, target.tile) > near_tiles + magic.area_clearance_tiles) continue;
		const npc_info* info = context.data.npc(npc->config_id);
		const bool contested = (npc->player_last_ms && now - *npc->player_last_ms < courtesy_ms)
			|| std::any_of(players.begin(), players.end(), [&](tile_pos tile) { return chebyshev(tile, npc->tile) <= 1; });
		const auto left = m_ignored.find(npc->id);
		const bool held = left != m_ignored.end() && left->second.life == npc->life && !reached(now, left->second.until_ms);
		if (info && pit_prey(*info, gap) && !contested && !held && chebyshev(npc->tile, target.tile) <= near_tiles)
		{
			candidates.push_back(npc);
			prey.push_back(npc->tile);
		}
		else blockers.push_back(npc->tile);
	}
	const pit_group group = find_pit_group(magic, prey);
	if (group.count == 0 || chebyshev(group.centre, target.tile) > magic.pit_group_radius_tiles) return false;   // the target is no part of it
	const int crowd_tiles = context.config.hunt.crowd_radius_tiles;
	const int veto_tiles = magic.pit_group_radius_tiles + magic.area_clearance_tiles;
	const npc_info* kind = context.data.npc(target.config_id);
	if (!kind) return false;
	const std::optional<area_spell_pick> area = best_area_spell(magic, context.data, character, *kind);
	entry.group = group.count;
	entry.players_near = static_cast<int>(std::count_if(players.begin(), players.end(), [&](tile_pos tile) { return chebyshev(tile, group.centre) <= crowd_tiles; }));
	entry.vetoed = std::any_of(blockers.begin(), blockers.end(), [&](tile_pos tile) { return chebyshev(tile, group.centre) <= veto_tiles; });
	entry.adjacent = count_threat(pack_of(context, now), nav.position()).adjacent;
	entry.kind_hp = (kind->hp_min + kind->hp_max) / 2.0;
	const auto is_member = [&](const seen_entity* npc)
	{
		return chebyshev(npc->tile, group.centre) <= magic.pit_group_radius_tiles && std::find(candidates.begin(), candidates.end(), npc) != candidates.end();
	};
	// The bail's hitter from outside the pit, asked here first: such a pit would bail on its first tick. Stricter than the running pit on
	// purpose: prey hitting it from past the group's radius is not taken in as a member here (update_pit adds any monster that comes at it)
	const std::vector<const seen_entity*> npcs = nav.view().npcs();
	entry.outside_hitter = std::any_of(npcs.begin(), npcs.end(), [&](const seen_entity* npc) { return !is_member(npc) && hits_me(context, *npc, now); });
	// The members' best hits, and their HP for the spell the pit itself would cast (update_pit's choose_group_spell, here on the kind's average)
	std::vector<int> others_hp;
	for (const seen_entity* npc : candidates)
	{
		const npc_info* info = context.data.npc(npc->config_id);
		if (!info || !is_member(npc)) continue;
		entry.group_threat += std::max(info->max_damage, 0);
		if (npc->id != target.id) others_hp.push_back((info->hp_min + info->hp_max) / 2);
	}
	const auto pit_spell = choose_group_spell(magic, context.data, character, *kind, static_cast<int>(entry.kind_hp),
		[&](int) -> std::optional<std::vector<int>> { return others_hp; });
	entry.mp = character.mp;
	entry.potion_mp = mana_in_potions(context.data, character);
	entry.area_mana = pit_cast_mana(context.data, area, pit_spell);
	entry.area_damage = area ? area->damage : 0.0;
	if (const pit_refusal::type refusal = pit_refusal_of(magic, entry); refusal != pit_refusal::none)
	{
		// Once a target: a scan every tick would repeat it
		if (std::exchange(m_pit_refused_target, target.id) != target.id && entry.group >= magic.pit_min_group)
		{
			hb::logger::debug<hb::log_channel::brain>("{}: pit: none on {} ({}): {} ({} prey, HP {}/{}, {} health potions, {} MP)", session.account(),
				kind->name, target.id, pit_refusal_name(refusal), entry.group, entry.hp, entry.max_hp, entry.health_potions, entry.mp);
		}
		return false;
	}
	// Intelligence (HH-0748 step 8): one roll a pit; a skip passes the chance up until the retry time, so a new player pits less
	const wits wit = context.brain.mind();
	const pit_slips slips = roll_pit_slips(magic, wit, context.random);
	if (slips.skip)
	{
		m_pit_retry_ms = now + static_cast<bot_time>(magic.pit_retry_seconds) * 1000;
		wit.note(session.account(), "pit", std::format("passes up a pit on {} {} and {} more", kind->name, target.id, group.count - 1));
		return false;
	}
	if (slips.any()) wit.note(session.account(), "pit", slips.describe());

	m_pit = pit_run{};
	m_pit.active = true;
	m_pit.since_ms = now;
	m_pit.idle_since_ms = now;
	m_pit.slips = slips;
	m_pit.gap = pit_slip_gap(gap, slips);
	m_pit.kind_gap = gap;
	m_pit.max_pack = pit_max_pack(magic, context.brain.knowledge().traits().caution);
	for (const seen_entity* npc : candidates)
	{
		if (chebyshev(npc->tile, group.centre) <= magic.pit_group_radius_tiles) m_pit.members[npc->id] = pit_member{npc->life, npc->config_id, false};
	}
	m_phase = phase::pit;
	hb::logger::log<hb::log_channel::brain>("{}: pit: starts at ({},{}) on {} {} and {} more within {} tiles, gap {} tiles, pulls up to {}",
		session.account(), group.centre.x, group.centre.y, npc_name(context.data, target.config_id), target.id, group.count - 1,
		magic.pit_group_radius_tiles, m_pit.gap, m_pit.max_pack);
	return true;
}

void hunt_task::bail_pit(task_context& context, const std::vector<pack_npc>& pack, const threat_count& threat, bot_time now, std::string_view reason)
{
	hb::logger::log<hb::log_channel::brain>("{}: pit: bails ({}) after {:.1f} s: {} area casts, {} kills, HP {}/{}", context.session.account(), reason,
		(now - m_pit.since_ms) / 1000.0, m_pit.cast.casts, m_pit.kills, context.session.hp(), context.session.character().max_hp);
	// Each member is held off as a break-off's target is (HH-0736 leave_cooldown_pack_ms), one hitting it may still be answered
	const bot_time cooldown_ms = context.config.pack.leave_cooldown_pack_ms;
	for (const auto& [id, member] : m_pit.members)
	{
		m_ignored[id] = ignore_entry{now + cooldown_ms, attacker_overrides(give_up::pack), now + cooldown_ms, false, member.life};
	}
	// Out of phase pit first, so end_pit never turns to the loot beside the pack it flees (a failed roam stays in the pause drop_target sets);
	// the target is left by break_off's drop_target, with its leave hold
	m_phase = phase::pause;
	end_pit(context, now, std::format("bailed: {}", reason), true);
	break_off(context, pack, threat, now, "the pit bailed");
}

void hunt_task::settle_pit_deaths(task_context& context)
{
	const world_view& view = context.session.navigation().view();
	for (auto member = m_pit.members.begin(); member != m_pit.members.end();)
	{
		const seen_death* death = view.death_of(member->first);
		if (!death || death->at_ms < m_pit.since_ms)
		{
			++member;
			continue;
		}
		const bool credited = m_pit.cast.last_release_ms && std::abs(death->at_ms - *m_pit.cast.last_release_ms) <= kill_credit_ms;
		const std::string name = npc_name(context.data, member->second.config_id);
		if (credited)
		{
			m_kills.push_back({member->first, member->second.config_id, death->tile, death->at_ms});
			++m_kill_count;
			++m_pit.kills;
			hb::logger::log<hb::log_channel::brain>("{}: pit: killed {} ({}) at ({},{}) (kill {} this hunt)", context.session.account(), name,
				member->first, death->tile.x, death->tile.y, m_kill_count);
		}
		else
		{
			hb::logger::debug<hb::log_channel::brain>("{}: pit: {} ({}) died, not its kill", context.session.account(), name, member->first);
		}
		if (member->first == m_target) m_target = 0;
		member = m_pit.members.erase(member);
	}
}

void hunt_task::end_pit(task_context& context, bot_time now, std::string_view why, bool early)
{
	if (!m_pit.active) return;
	if (m_pit.cast.area_cast && m_caster.holding()) abandon_cast(context);
	const magic_settings& magic = context.config.magic;
	hb::logger::log<hb::log_channel::brain>("{}: pit: ends ({}) after {:.1f} s: {} area casts, {} kills, {} tags, {} cut off, {} walks back",
		context.session.account(), why, (now - m_pit.since_ms) / 1000.0, m_pit.cast.casts, m_pit.kills, m_pit.tags, m_pit.cast.interrupts, m_pit.walks);
	if (early) m_pit_retry_ms = now + static_cast<bot_time>(magic.pit_retry_seconds) * 1000;
	m_pit = pit_run{};
	if (m_phase != phase::pit) return;   // a retreat, a walk out or a drop has the phase already
	m_target = 0;
	m_next_scan_ms = now;
	if (m_kills.empty())
	{
		pause(context, now);
		return;
	}
	// As after a kill (on_target_died): the loot of the pit's kills, hits from the fight not counted as hits on the loot run
	m_loot_tile.reset();
	m_idle_hp = context.session.hp();
	m_hit_pending = false;
	m_phase = phase::loot;
}

void hunt_task::update_pit(task_context& context, bot_time now)
{
	bot_session& session = context.session;
	navigator& nav = session.navigation();
	const magic_settings& magic = context.config.magic;
	const bot_character& character = session.character();
	settle_pit_deaths(context);
	const std::vector<pack_npc>& pack = pack_of(context, now);
	const threat_count threat = threat_now(context, pack, now);
	const tile_pos self = nav.position();
	constexpr int cast_limit = hb::shared::action::cast_range::rows_down;

	// The members in view: any prey that comes at it joins the pit (one that casts or shoots ends it); the nearest member, coming or not
	// (closing_in lapses for one blocked in the bunch or while the bot runs), and the nearest group monster left to tag
	pit_view view;
	view.gap = m_pit.gap;
	view.max_pack = m_pit.max_pack;
	view.tags = m_pit.tags;
	view.sp = character.sp;
	const seen_entity* nearest = nullptr;
	const seen_entity* to_tag = nullptr;
	int tag_distance = 0;
	double hitters_damage = 0.0;
	std::vector<const pack_npc*> in_view;
	bool unfit_joiner = false;
	for (const pack_npc& npc : pack)
	{
		const seen_entity* seen = nav.view().find(npc.id);
		if (!seen) continue;
		auto member = m_pit.members.find(npc.id);
		if (member != m_pit.members.end() && member->second.life != seen->life)
		{
			m_pit.members.erase(member);   // its id came back as another monster
			member = m_pit.members.end();
		}
		const bool coming = npc.closing || npc.attacking;
		if (member == m_pit.members.end())
		{
			if (!coming) continue;
			const npc_info* info = context.data.npc(seen->config_id);
			if (!info || !pit_kind_ok(*info, m_pit.kind_gap)) unfit_joiner = true;
			member = m_pit.members.emplace(npc.id, pit_member{seen->life, seen->config_id, false}).first;
		}
		++view.members;
		in_view.push_back(&npc);
		hitters_damage += std::max(npc.max_damage, 0);
		const int distance = chebyshev(self, npc.tile);
		if (distance < view.nearest)
		{
			view.nearest = distance;
			nearest = seen;
		}
		if (coming)
		{
			++view.coming;
			view.nearest_coming = std::min(view.nearest_coming, distance);
		}
		else if (!member->second.tagged && in_cast_reach(self, npc.tile, cast_limit))
		{
			++view.untagged;
			if (!to_tag || distance < tag_distance)
			{
				to_tag = seen;
				tag_distance = distance;
			}
		}
	}
	if (view.coming > 0) m_pit.idle_since_ms = now;
	if (grace_over(now) || unfit_joiner)
	{
		end_pit(context, now, unfit_joiner ? "a monster that casts or shoots joined" : "the hunt is ending", true);
		return;
	}

	// The bail (HH-0748 step 6): HP, a ring, mana, cut-off casts, poison, no potion, or a hitter from outside the pit
	const survival_view state = context.brain.view_of(session, true);
	const npc_info* nearest_kind = nearest ? context.data.npc(nearest->config_id) : nullptr;
	const std::optional<area_spell_pick> best_area = nearest_kind ? best_area_spell(magic, context.data, character, *nearest_kind) : std::nullopt;
	pit_bail_view risk;
	risk.hp = session.hp();
	risk.burst = state.burst_damage;
	risk.max_hp = character.max_hp;
	risk.adjacent = threat.adjacent;
	risk.mp = character.mp;
	risk.area_mana = best_area ? best_area->mana : 0;
	risk.mana_potions = state.mana_items;
	risk.interrupts_in_row = m_pit.cast.interrupts_in_row;
	risk.poisoned = state.poisoned;
	risk.health_potions = state.health_items;
	const std::vector<const seen_entity*> npcs = nav.view().npcs();
	risk.late_share = m_pit.slips.bail_late;
	risk.outside_hitter = std::any_of(npcs.begin(), npcs.end(),
		[&](const seen_entity* npc) { return !m_pit.members.contains(npc->id) && hits_me(context, *npc, now); });
	if (const pit_bail::type bail = pit_bail_of(magic, risk); bail != pit_bail::none)
	{
		const std::string reason = bail == pit_bail::hp
			? std::format("hp {}%", 100 * std::max(risk.hp - std::max(risk.burst, 0), 0) / std::max(risk.max_hp, 1))
			: std::string(pit_bail_name(bail));
		bail_pit(context, pack, threat, now, reason);
		return;
	}

	// Low HP against what is coming walks away as any fight does (should_retreat, by caution), even above the bail's line
	if (nearest && nav.free_sides(now) > 0 && should_retreat_now(context, *nearest, now))
	{
		const tile_pos from = nearest->tile;
		end_pit(context, now, "low HP: retreats", true);
		retreat(context, now, from);
		return;
	}

	// The area spell: the held one, else step 3's group scoring over the members in view (the anchor's kind, the others' HP left)
	const bool holding = m_pit.cast.area_cast && m_caster.holding();
	view.walking = nav.status() == task_status::running || nav.busy();
	view.holding = holding;
	view.casting = m_caster.active() && !holding;
	const bool busy = !holding && (view.walking || view.casting);   // next_pit_step waits: no aim nor spell needed
	// The anchor is the nearest member
	std::optional<int> spell_id;
	const seen_entity* anchor = nearest;
	if (holding) spell_id = m_caster.magic_id();
	else if (const npc_info* info = anchor && !busy ? context.data.npc(anchor->config_id) : nullptr)
	{
		int anchor_hp = 1;
		std::vector<int> others;
		for (const pack_npc* npc : in_view)
		{
			if (npc->id == anchor->id) anchor_hp = npc->hp_left;
			else others.push_back(npc->hp_left);
		}
		const auto group = choose_group_spell(magic, context.data, character, *info, anchor_hp,
			[&](int) -> std::optional<std::vector<int>> { return others; });
		if (group) spell_id = group->choice.magic_id;
	}
	const magic_info* spell = spell_id ? context.data.magic(*spell_id) : nullptr;
	const int reach = spell ? area_reach(*spell) : 0;
	std::optional<pit_aim> aim;
	if (!busy)
	{
		const std::vector<tile_pos> players = nav.view().player_tiles();
		const std::vector<area_neighbour> neighbours = area_neighbours(context, pack, 0, now);
		// An id-aim slip aims at the nearest member's own tile under the same vetoes; the best tile when that one fails them
		if (m_pit.slips.id_aim && nearest) aim = pit_aim_at(self, reach, magic.area_clearance_tiles, players, neighbours, nearest->tile);
		if (!aim) aim = pit_best_aim(self, reach, magic.area_clearance_tiles, players, neighbours);
	}

	view.has_spell = reach > 0;
	view.best_count = aim ? aim->count : 0;
	view.stack_short = m_pit.slips.stack_short;
	const bot_time lead_ms = nav.cast_frames_ms() + std::max(magic.release_jitter_min_ms, magic.release_jitter_max_ms);
	view.held_ms = m_pit.cast.precast_ms ? std::max<bot_time>(now - *m_pit.cast.precast_ms - lead_ms, 0) : 0;
	view.idle_ms = now - m_pit.idle_since_ms;
	view.elapsed_ms = now - m_pit.since_ms;
	view.beyond_leash = beyond_leash(m_arrived, tiles_from_spot(m_spot, self), context.config.hunt.leash_tiles);
	const pit_step step = next_pit_step(magic, view);

	// A cast needs combat mode, free hands, a ready motion channel and a tile that allows attack spells; the pull's shield goes first
	if (step.action == pit_action::tag || step.action == pit_action::precast)
	{
		if (!character.combat_mode)
		{
			session.set_combat_mode(true);
			return;
		}
		if (!m_caster.free_hands(session, magic, context.data, now) || !nav.motion_ready(now)) return;
		if (attack_spell_refused_at(context.data.world().find_map(nav.map_name()), self))
		{
			end_pit(context, now, "on a no-attack tile", true);
			return;
		}
		if (!std::exchange(m_pit.shield_tried, true))
		{
			shield_threat pull;
			pull.pit_pull = true;
			pull.damage = hitters_damage;
			pull.max_hp = character.max_hp;
			pull.unconfirmed = m_shield_unconfirmed;
			pull.habit = m_pit.slips.habit_shield;
			if (cast_on_self(context, shield_to_cast(magic, context.data, character, pull), now))
			{
				m_shield_pending = true;
				return;
			}
		}
	}
	switch (step.action)
	{
	case pit_action::wait:      return;
	case pit_action::end:       end_pit(context, now, pit_end_name(step.why), pit_end_early(step.why, m_pit.cast.casts)); return;
	case pit_action::tag:       pit_tag(context, to_tag, tag_distance, now); return;
	case pit_action::walk_back: pit_walk_back(context, nearest->tile, step.run, view, now); return;
	case pit_action::precast:   pit_precast(context, *spell_id, *aim, lead_ms, view, now); return;
	case pit_action::hold:      pit_reaim(context, aim, false, reach, view, now); return;
	case pit_action::release:   pit_reaim(context, aim, true, reach, view, now); return;
	case pit_action::drop_cast: pit_drop_cast(context, view); return;
	}
}

void hunt_task::pit_tag(task_context& context, const seen_entity* to_tag, int distance, bot_time now)
{
	bot_session& session = context.session;
	const std::optional<int> tag_spell = cheapest_spot_spell(context.config.magic, context.data, session.character());
	if (!tag_spell || !to_tag)
	{
		m_pit.tags = context.config.magic.pit_tag_casts;   // nothing to tag with: the pull is what came
		return;
	}
	if (!m_caster.begin(session, context.data, *tag_spell, to_tag->tile, to_tag->id, now)) return;
	m_cast_at_target = false;
	clear_pit_cast(m_pit.cast);   // a tag is never the held area cast
	m_pit.members[to_tag->id].tagged = true;
	++m_pit.tags;
	m_pit.idle_since_ms = now;
	hb::logger::debug<hb::log_channel::brain>("{}: pit: tags {} ({}) at ({},{}), {} tiles", session.account(), npc_name(context.data, to_tag->config_id),
		to_tag->id, to_tag->tile.x, to_tag->tile.y, distance);
}

void hunt_task::pit_walk_back(task_context& context, tile_pos from, bool run, const pit_view& view, bot_time now)
{
	const magic_settings& magic = context.config.magic;
	const navigator& nav = context.session.navigation();
	const int tiles = m_pit.gap + magic.pit_walk_slack_tiles;
	const travel_pace pace = run ? travel_pace::flee : travel_pace::sneak;   // step 5b: a walk (sneak) costs no SP
	if (walk_away(context, from, tiles, tiles + magic.kite_slack_tiles, pace, {}, 0, {}, context.data.world().find_map(nav.map_name())))
	{
		++m_pit.walks;
		m_pit.walk_fails = 0;
		hb::logger::debug<hb::log_channel::brain>("{}: pit: {} back from ({},{}), {} tiles off, {} coming, SP {}", context.session.account(),
			run ? "runs" : "walks", from.x, from.y, view.nearest, view.coming, view.sp);
	}
	else if (++m_pit.walk_fails >= magic.pit_walk_fail_max) end_pit(context, now, "no tile to walk back to", true);
}

void hunt_task::pit_precast(task_context& context, int magic_id, const pit_aim& aim, bot_time lead_ms, const pit_view& view, bot_time now)
{
	bot_session& session = context.session;
	const magic_settings& magic = context.config.magic;
	if (!m_caster.begin(session, context.data, magic_id, aim.tile, 0, now)) return;
	m_caster.hold_until(now + lead_ms + magic.pit_hold_max_ms + magic.cast_answer_ms);   // a cap past the pit's own, so a hold never leaks
	m_cast_at_target = false;
	book_pit_precast(m_pit.cast, now);
	m_pit.aim_tile = aim.tile;
	m_pit.aim_count = aim.count;
	if (!std::exchange(m_pit.tag_logged, true))
	{
		hb::logger::log<hb::log_channel::brain>("{}: pit: tagged {} ({} tag casts, {} in the pit)", session.account(), view.coming, m_pit.tags, view.members);
	}
	const magic_info* spell = context.data.magic(magic_id);
	hb::logger::debug<hb::log_channel::brain>("{}: pit: precasts {} at ({},{}), {} in its square, nearest {} tiles", session.account(),
		spell ? spell->name : "?", aim.tile.x, aim.tile.y, aim.count, view.nearest);
}

void hunt_task::pit_reaim(task_context& context, const std::optional<pit_aim>& aim, bool release, int reach, const pit_view& view, bot_time now)
{
	const navigator& nav = context.session.navigation();
	const std::vector<tile_pos> vetoes = area_veto_tiles(nav, area_neighbours(context, pack_of(context, now), 0, now));
	const bool held_safe = area_aim_safe(m_pit.aim_tile, reach, context.config.magic.area_clearance_tiles, nav.position(), vetoes);
	switch (held_aim_move(aim.has_value(), m_pit.cast.released, held_safe))
	{
	case pit_aim_move::follow:
		m_pit.aim_tile = aim->tile;
		m_pit.aim_count = aim->count;
		m_caster.aim(aim->tile);
		break;
	case pit_aim_move::keep:
		break;
	case pit_aim_move::abandon:
		pit_drop_cast(context, view);
		return;
	}
	if (release && !std::exchange(m_pit.cast.released, true)) m_caster.release_hold();
}

void hunt_task::pit_drop_cast(task_context& context, const pit_view& view)
{
	abandon_cast(context);
	clear_pit_cast(m_pit.cast);
	hb::logger::debug<hb::log_channel::brain>("{}: pit: drops its cast: nobody in reach, nearest {} tiles", context.session.account(), view.nearest);
}

} // namespace hb::bot_host
