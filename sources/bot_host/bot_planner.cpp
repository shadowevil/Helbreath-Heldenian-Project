// bot_planner.cpp: the brain's pure decisions. Notes: bot_planner.h.

#include "bot_planner.h"
#include "bot_character.h"
#include "bot_config.h"
#include "bot_errands.h"
#include "bot_game_data.h"
#include "bot_intelligence.h"
#include "bot_knowledge.h"
#include "bot_routes.h"
#include "bot_world_view.h"
#include "game/balance_constants.h"
#include "item/item_enums.h"
#include "shared_calculations.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>

namespace hb::bot_host
{

namespace calc = hb::shared::calc;
namespace item_ids = hb::shared::item;

constexpr std::array<int, 4> boss_configs{34, 38, 39, 48};   // dragon, gargoyle, centaur, abaddon
constexpr int stone_golem_config = 13;
constexpr int stone_golem_safe_level = 6;
constexpr int giant_ant_config = 3;
constexpr int giant_ant_safe_level = 4;               // HH-0654: low-level bots died to them and their poison
constexpr double monster_swing_seconds = 1.2;     // one monster swing per this long, landing half the time
constexpr double monster_hit_chance = 0.5;
constexpr double walk_seconds_per_tile = 0.56;
constexpr int learned_samples = 5;                // monster_stats replace the priors from this many kills
constexpr int consumable_item_type = 1;           // items.item_type of potions, food and scrolls
constexpr std::uint64_t consumable_stack = 10;
constexpr double low_level_multiplier_top = 80.0; // get_exp: 1.025 + 0.025 x (80 - level) up to level 80 (player_progression.cpp)

/// <summary>The server's kill-exp multiplier for a level (3.0 at 1, 1.0 from 80).</summary>
static double exp_multiplier(int level)
{
	return level < low_level_multiplier_top ? 1.025 + 0.025 * (low_level_multiplier_top - level) : 1.0;
}

double kill_exp(const npc_info& npc, int level)
{
	return (npc.exp_min + npc.exp_max) / 2.0 * exp_multiplier(level);
}

std::string hunting_spot::key() const
{
	return std::format("{} {},{}", map, x, y);
}

bool is_prey(const npc_info& npc)
{
	return npc.exp_max > 0 && npc.hp_max > 0 && std::find(boss_configs.begin(), boss_configs.end(), npc.id) == boss_configs.end();
}

bool is_training_dummy(const npc_info& npc)
{
	constexpr int training_dummy_type = 34;   // npc_configs.npc_type of dummy (6) and attack_dummy (7) only
	return npc.type == training_dummy_type;
}

int equipped_weapon(const game_data& data, const bot_character& character)
{
	for (const item_slot& slot : character.bag)
	{
		if (slot.empty() || !slot.equipped) continue;
		const item_info* info = data.item(slot.item_id);
		const auto pos = info ? static_cast<item_ids::EquipPos>(info->equip_pos) : item_ids::EquipPos::None;
		if (pos == item_ids::EquipPos::RightHand || pos == item_ids::EquipPos::TwoHand) return slot.item_id;
	}
	return 0;
}

bool knows_weapon_skill(const bot_character& character, const item_info& weapon)
{
	const int skill = weapon.related_skill;
	return skill < 0 || skill >= static_cast<int>(character.skill_mastery.size()) || character.skill_mastery[static_cast<std::size_t>(skill)] > 0;
}

int usable_weapon_slot(const game_data& data, const bot_character& character, const std::vector<int>& refused)
{
	int best = -1;
	double best_damage = 0.0;
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		if (slot.empty() || slot.equipped || slot.durability <= 0) continue;
		const item_info* info = data.item(slot.item_id);
		if (!info || info->weapon_class == item_ids::weapon_class::bow || info->gender_requirement != 0) continue;
		const auto pos = static_cast<item_ids::EquipPos>(info->equip_pos);
		if (pos != item_ids::EquipPos::RightHand && pos != item_ids::EquipPos::TwoHand) continue;
		const int str = character.stats.str;
		const int weight_str = (info->weight + hb::shared::balance::weight_units_per_stone - 1) / hb::shared::balance::weight_units_per_stone;
		if (info->level_requirement > character.level || weight_str > str) continue;
		if (!knows_weapon_skill(character, *info)) continue;   // a skill at 0 never trains (HH-0667): its hits would rarely land
		if (std::find(refused.begin(), refused.end(), static_cast<int>(i)) != refused.end()) continue;   // the server would not
		const auto& values = info->effect_values;
		const double damage = values.size() >= 3 ? values[0] * (values[1] + 1) / 2.0 + values[2] : 0.0;
		if (best < 0 || damage > best_damage)
		{
			best = static_cast<int>(i);
			best_damage = damage;
		}
	}
	return best;
}

double fist_damage(int str)
{
	const int sides = str / 12;   // combat_manager.cpp: dice(1, STR / 12), at least 1
	return sides > 1 ? (sides + 1) / 2.0 : 1.0;
}

weapon_arm weapon_of(const game_data& data, const bot_character& character)
{
	return arm_of(data, character, equipped_weapon(data, character));
}

weapon_arm arm_of(const game_data& data, const bot_character& character, int item_id)
{
	weapon_arm arm;
	arm.item_id = item_id;
	const item_info* info = arm.item_id != 0 ? data.item(arm.item_id) : nullptr;
	arm.damage = fist_damage(character.stats.str);
	int delay = info ? calc::attack_delay(info->swing_speed, character.stats.str, 0) : 0;
	if (info)
	{
		const auto& dice = info->effect_values;
		if (dice.size() >= 3 && dice[0] > 0 && dice[1] > 0) arm.damage = std::max(1.0, dice[0] * (dice[1] + 1) / 2.0 + dice[2]);
	}
	// The server's own delay when it named one for this weapon (it can differ from the computed one: buffs, its own rounding)
	if (character.attack_delay && character.attack_delay_weapon == arm.item_id) delay = *character.attack_delay;
	arm.swing_ms = calc::swing_time(delay);
	return arm;
}

target_score score_target(const npc_info& npc, const monster_stats* learned, const fighter& me, int distance)
{
	target_score score;
	if (!is_prey(npc))
	{
		score.why_not = "not prey";
		return score;
	}
	const int hp_now = std::max(me.hp, 1);
	if (npc.max_damage >= hp_now)
	{
		score.why_not = "one hit could kill";
		return score;
	}
	const bool gated = me.level >= me.gate_min_level && me.max_hp > 0;   // no stats yet (a login): no gate
	if (gated && me.max_hit_share > 0.0 && npc.max_damage > me.max_hit_share * std::max(me.max_hp, 1))
	{
		score.why_not = "hits too hard";
		return score;
	}
	if (!outpaces_regen(fighter_damage_per_second(me), npc, me.min_damage_over_regen))
	{
		score.why_not = "slower than its regen";
		return score;
	}

	const bool known = learned && learned->samples >= learned_samples;
	const double hp_mid = (npc.hp_min + npc.hp_max) / 2.0;
	// Learned swings came with whatever it held then: never fewer than its arm now needs if every swing hit (bare hands after a
	// dagger broke, HH-0664)
	const double floor_swings = std::max(1.0, hp_mid / std::max(me.damage_per_swing, 0.1));
	const double swings = known && learned->swings_to_kill > 0.0 ? std::max(learned->swings_to_kill, floor_swings)
		: std::max(1.0, hp_mid / std::max(me.damage_per_swing * prior_hit_chance, 0.1));
	score.seconds_to_kill = swings * static_cast<double>(me.swing_ms) / 1000.0;
	const double damage_per_hit = known && learned->damage_per_hit > 0.0 ? learned->damage_per_hit : (npc.min_damage + npc.max_damage) / 2.0;
	const double hits_taken = score.seconds_to_kill / monster_swing_seconds * monster_hit_chance;
	score.risk = hits_taken * damage_per_hit / hp_now;

	const double max_risk = 0.8 - 0.5 * std::clamp(me.caution, 0.0, 1.0);
	if (score.risk > max_risk)
	{
		score.why_not = "too risky";
		return score;
	}
	// The kill's cost as of full HP, so the verdict does not swing with the HP it has now (the travel judgement is at full HP too)
	if (gated && me.max_kill_risk > 0.0 && score.risk * hp_now / std::max(me.max_hp, 1) > me.max_kill_risk)
	{
		score.why_not = "costs too much HP a kill";
		return score;
	}
	const double exp_mid = kill_exp(npc, me.level);
	const double seconds = score.seconds_to_kill + std::max(distance - 1, 0) * walk_seconds_per_tile;
	score.value = exp_mid / std::max(seconds, 0.5) * (1.0 - std::min(score.risk, 1.0));
	score.eligible = true;
	return score;
}

static_assert(world_view::sign_run_gap_ms == courtesy_ms, "a run of player signs and the courtesy window must agree");

bool player_engaged(const engagement& seen, bot_time now)
{
	const bool signs_going = seen.player_last_ms && now - *seen.player_last_ms < courtesy_ms;
	if (!seen.own_first_swing_ms)
	{
		return signs_going || seen.player_adjacent || (seen.damaged_ms && now - *seen.damaged_ms < courtesy_ms);
	}
	if (!signs_going || !seen.player_since_ms) return false;
	const bot_time own_first = *seen.own_first_swing_ms;
	const bot_time player_first = *seen.player_since_ms;
	if (player_first + first_strike_tie_ms < own_first) return true;   // the player clearly struck first
	if (player_first > own_first + first_strike_tie_ms) return false;  // the player joined later
	return seen.player_id != 0 && seen.own_id != 0 && seen.player_id < seen.own_id;
}

bool should_retreat(int hp, int max_hp, double caution, int npc_max_damage)
{
	const double share = 0.15 + 0.25 * std::clamp(caution, 0.0, 1.0);
	return hp < max_hp * share || hp < 2 * npc_max_damage;
}

bool fight_overrun(bot_time fight_ms, double expected_seconds)
{
	const double bound_ms = std::max(static_cast<double>(fight_overrun_floor_ms), expected_seconds * 1000.0 * fight_overrun_factor);
	return static_cast<double>(fight_ms) > bound_ms;
}

/// <summary>The most one regeneration roll heals: the server's dice(1, (hp_max - hp_min) / 2 + 5) (entity_manager.cpp).</summary>
static int most_regen_roll(const npc_info& npc)
{
	return std::max(npc.hp_max - npc.hp_min, 0) / 2 + 5;
}

int unkillable_damage(const npc_info& npc, bot_time fight_ms, double share)
{
	const bot_time rolls = std::max<bot_time>(fight_ms, 0) / npc_regen_interval_ms + 1;
	return static_cast<int>(std::ceil(std::max(share, 0.0) * (npc.hp_max + static_cast<double>(rolls) * most_regen_roll(npc))));
}

double npc_regen_per_second(const npc_info& npc)
{
	return (most_regen_roll(npc) + 1) / 2.0 * 1000.0 / npc_regen_interval_ms;
}

double fighter_damage_per_second(const fighter& me)
{
	return me.damage_per_swing * prior_hit_chance * 1000.0 / static_cast<double>(std::max<bot_time>(me.swing_ms, 1));
}

bool outpaces_regen(double damage_per_second, const npc_info& npc, double margin)
{
	return margin <= 0.0 || damage_per_second > margin * npc_regen_per_second(npc);
}

bool fight_outpaced(int damage, bot_time fighting_ms, double expected_seconds, const npc_info& npc, double margin, int check_seconds)
{
	const double floor_ms = std::max(check_seconds * 1000.0, 2000.0 * expected_seconds);
	// No damage at all is the zero-damage rules' (dry swings, dry casts, HH-0755's unkillable report), not a slow fight
	if (margin <= 0.0 || damage <= 0 || fighting_ms <= 0 || static_cast<double>(fighting_ms) < floor_ms) return false;
	return !outpaces_regen(damage * 1000.0 / static_cast<double>(fighting_ms), npc, margin);
}

bool outpaced_leave_allowed(bool defending, bool free_side, bool hits_bot)
{
	return !defending && free_side && !hits_bot;
}

bool casting_cut_off(int step_backs, int step_back_max, int interrupts_in_row, int cut_off_interrupts)
{
	return cut_off_interrupts > 0 && step_backs >= step_back_max && interrupts_in_row >= cut_off_interrupts;
}

bool unkillable_finding(const overrun_fight& fight, int needed, int zero_damage_attacks)
{
	const int landed_attacks = fight.landed + fight.swings - fight.casts;   // swings counts the releases too
	return fight.damage >= needed || (zero_damage_attacks > 0 && fight.damage == 0 && landed_attacks >= zero_damage_attacks);
}

std::string overrun_fight_text(const overrun_fight& fight)
{
	return std::format("; fight since the pick: mode {}, {}, {} swings, {} casts ({} landed, {} fizzled, {} cut off, {} unanswered), {} hits "
		"for {} damage, {} dry of {}, {} steps back, {} no-attack exits, {} motions refused", fight.combat_mode,
		fight.by_spell ? "by spell" : fight.fists ? "bare-handed" : "by weapon", fight.swings, fight.casts, fight.landed, fight.fizzled,
		fight.interrupted, fight.unanswered, fight.hits, fight.damage, fight.dry, fight.dry_limit, fight.step_backs, fight.no_attack_exits,
		fight.refused);
}

bool attacker_overrides(give_up::type why)
{
	return why == give_up::lost || why == give_up::retreat || why == give_up::ending || why == give_up::pack;
}

leave_hold leave_entry_hold(bool boxed, bool override_allowed, bool cooling)
{
	if (boxed) return leave_hold::soft;
	if (!override_allowed) return leave_hold::hard;
	return cooling ? leave_hold::soft : leave_hold::none;
}

std::optional<std::pair<std::size_t, bool>> pick_with_holds(const std::vector<double>& values, const std::vector<bool>& held,
	const std::vector<bool>& adjacent)
{
	bool held_open = false;
	for (std::size_t i = 0; i < values.size(); ++i) held_open = held_open || (held[i] && values[i] >= 0.0);
	for (const bool held_pass : {false, true})
	{
		std::optional<std::size_t> best;
		for (std::size_t i = 0; i < values.size(); ++i)
		{
			if (held[i] != held_pass || values[i] < 0.0 || (!held_pass && held_open && !adjacent[i])) continue;
			if (!best || values[i] > values[*best]) best = i;
		}
		if (best) return std::pair{*best, held_pass};
	}
	return std::nullopt;
}

bool ring_walk_holds(std::optional<bot_time> hold_until_ms, bool walking, bool boxed, bool released, bot_time now)
{
	return walking && !boxed && !released && hold_until_ms && !reached(now, *hold_until_ms);
}

std::vector<double> break_out_without_left(std::vector<double> scores, const std::vector<bool>& left)
{
	bool fresh_open = false;
	for (std::size_t i = 0; i < scores.size(); ++i) fresh_open = fresh_open || (!left[i] && scores[i] >= 0.0);
	if (!fresh_open) return scores;
	for (std::size_t i = 0; i < scores.size(); ++i)
	{
		if (left[i]) scores[i] = -1.0;
	}
	return scores;
}

bool own_landed_hit(int swings, int swings_at_last_hit, bool others_hitting)
{
	return swings > swings_at_last_hit && !others_hitting;
}

bool equip_worn_in(bool equipped, int durability, int durability_at_equip)
{
	return (equipped || durability == 0) && durability != durability_at_equip;
}

std::vector<int> refused_slots(const bot_character& character, const std::vector<std::pair<int, int>>& refused)
{
	std::vector<int> slots;
	for (const auto& [slot, item_id] : refused)
	{
		if (slot >= 0 && slot < static_cast<int>(character.bag.size()) && character.bag[static_cast<std::size_t>(slot)].item_id == item_id)
		{
			slots.push_back(slot);
		}
	}
	return slots;
}

bool equip_displaces(int position, int worn)
{
	using item_ids::EquipPos;
	const auto pos = static_cast<EquipPos>(position);
	const auto other = static_cast<EquipPos>(worn);
	if (pos == other) return true;
	const auto armour_piece = [](EquipPos p)
	{
		return p == EquipPos::Head || p == EquipPos::Body || p == EquipPos::Arms || p == EquipPos::Leggings || p == EquipPos::Boots
			|| p == EquipPos::Back;
	};
	const auto hand = [](EquipPos p) { return p == EquipPos::LeftHand || p == EquipPos::RightHand; };
	if (pos == EquipPos::TwoHand) return hand(other);
	if (hand(pos)) return other == EquipPos::TwoHand;
	if (pos == EquipPos::FullBody) return armour_piece(other);
	return armour_piece(pos) && other == EquipPos::FullBody;
}

double damage_record_factor(int damaged, int undamaged)
{
	return (std::max(damaged, 0) + 1.0) / (std::max(damaged, 0) + std::max(undamaged, 0) + 1.0);
}

std::vector<tile_pos> walk_away_tiles(tile_pos from, tile_pos away_from, int min_from, int reach,
	const std::function<bool(tile_pos)>& usable)
{
	const auto steps = [](tile_pos a, tile_pos b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); };
	std::vector<tile_pos> tiles;
	for (int wanted = min_from; wanted >= 2 && tiles.empty(); --wanted)
	{
		for (int dy = -reach; dy <= reach; ++dy)
		{
			for (int dx = -reach; dx <= reach; ++dx)
			{
				const tile_pos tile{from.x + dx, from.y + dy};
				if (steps(from, tile) >= 2 && steps(away_from, tile) >= wanted && usable(tile)) tiles.push_back(tile);
			}
		}
	}
	return tiles;
}

std::vector<double> slip_target_scores(const std::vector<double>& values, const std::vector<bool>& attacking)
{
	const bool under_attack = std::find(attacking.begin(), attacking.end(), true) != attacking.end();
	std::vector<double> scores(values.size(), -1.0);
	for (std::size_t i = 0; i < values.size(); ++i)
	{
		const bool attacker = i < attacking.size() && attacking[i];
		if (values[i] > 0.0 && (attacker || !under_attack)) scores[i] = values[i];
	}
	return scores;
}

bool worth_detour(double value, double spot_value, double floor_share)
{
	return spot_value <= 0.0 || value >= floor_share * spot_value;
}

bool within_flee_reach(tile_pos from, tile_pos tile, int max_tiles)
{
	return std::max(std::abs(tile.x - from.x), std::abs(tile.y - from.y)) <= max_tiles;
}

bool chaser_answer_due(std::optional<bot_time> noticed_ms, bot_time late_ms, bot_time now)
{
	return noticed_ms && reached(now, *noticed_ms + late_ms);
}

bool note_unbeatable_hit(unbeatable_hits& episode, bot_time now, bot_time window_ms)
{
	const bool fresh = !episode.last_ms || now - *episode.last_ms >= window_ms;
	if (fresh)
	{
		episode.hits = 0;
		episode.slip_hits = 0;
	}
	++episode.hits;
	episode.last_ms = now;
	return fresh;
}

bool on_the_way(bool on_spot_map, int tiles_from_spot, int detour_tiles)
{
	return on_spot_map && tiles_from_spot > detour_tiles;
}

bool refuses_fight(const npc_info& npc, const monster_stats* learned, fighter me)
{
	if (!is_prey(npc)) return false;
	if (is_dangerous(npc, me.level, me.max_hp)) return true;
	me.max_hit_share = me.max_kill_risk = me.min_damage_over_regen = 0.0;
	return !score_target(npc, learned, me, 1).eligible;
}

bool near_shunned(tile_pos tile, const std::vector<shun_mark>& marks, int tiles, std::uint16_t self_id)
{
	return std::any_of(marks.begin(), marks.end(), [&](const shun_mark& mark)
	{
		return mark.id != self_id && std::max(std::abs(mark.tile.x - tile.x), std::abs(mark.tile.y - tile.y)) < tiles;
	});
}

bool prey_waits(int held_back, int lost_skipped)
{
	return held_back > 0 || lost_skipped > 0;
}

bool near_view_edge(tile_pos self, tile_pos tile, int edge_tiles)
{
	return std::abs(tile.x - self.x) > world_view::interest_x - edge_tiles || std::abs(tile.y - self.y) > world_view::interest_y - edge_tiles;
}

bool near_lost_place(std::vector<lost_place>& places, tile_pos tile, int radius, bot_time now)
{
	std::erase_if(places, [now](const lost_place& place) { return reached(now, place.until_ms); });
	return std::any_of(places.begin(), places.end(), [tile, radius](const lost_place& place)
	{
		return std::max(std::abs(tile.x - place.tile.x), std::abs(tile.y - place.tile.y)) <= radius;
	});
}

bool loss_loop(std::vector<bot_time>& times, bot_time now, bot_time window_ms, int count)
{
	std::erase_if(times, [now, window_ms](bot_time at) { return now - at > window_ms; });
	return static_cast<int>(times.size()) >= count;
}

/// <summary>The tile distance (the larger of the two axes) between two tiles.</summary>
static int tile_distance(tile_pos a, tile_pos b)
{
	return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

bool player_contests(std::optional<bot_time> active_ms, bot_time now, bot_time active_window_ms)
{
	if (active_window_ms <= 0) return true;
	return active_ms && now - *active_ms < active_window_ms;
}

bool contested_by_player(const std::vector<player_spot>& players, tile_pos monster, tile_pos self, std::uint16_t own_id, int contest_tiles)
{
	if (contest_tiles <= 0) return false;
	const int mine = tile_distance(self, monster);
	return std::any_of(players.begin(), players.end(), [&](const player_spot& player)
	{
		const int theirs = tile_distance(player.tile, monster);
		return theirs <= contest_tiles && (theirs < mine || (theirs == mine && player.id < own_id));
	});
}

int players_near(const std::vector<tile_pos>& players, tile_pos tile, int radius)
{
	return static_cast<int>(std::count_if(players.begin(), players.end(), [&](tile_pos player) { return tile_distance(player, tile) <= radius; }));
}

double crowd_factor(double players, double age_seconds, int free_players, double penalty, int memory_seconds)
{
	if (penalty <= 0.0 || free_players <= 0 || memory_seconds <= 0) return 1.0;
	const double share = std::clamp((players - free_players) / free_players, 0.0, 1.0);
	const double fade = std::clamp(1.0 - std::max(age_seconds, 0.0) / memory_seconds, 0.0, 1.0);
	return 1.0 / (1.0 + penalty * share * fade);
}

prey_check check_prey(const npc_info& npc, const monster_stats* learned, const fighter& me, int distance, int others_max_damage)
{
	prey_check check;
	if (!is_prey(npc))
	{
		check.score.why_not = "not prey";
		return check;
	}
	if (should_retreat(me.hp, me.max_hp, me.caution, npc.max_damage + others_max_damage))
	{
		check.held_back_by_hp = true;
		check.score.why_not = "too hurt";
		return check;
	}
	check.score = score_target(npc, learned, me, distance);
	return check;
}

bool own_drop(int source_npc, bool dropped, bot_time seen_ms, const std::vector<own_kill>& kills, bot_time now)
{
	if (!dropped || source_npc == 0) return false;
	return std::any_of(kills.begin(), kills.end(), [&](const own_kill& kill)
	{
		const bot_time apart = seen_ms > kill.at_ms ? seen_ms - kill.at_ms : kill.at_ms - seen_ms;
		return kill.npc_id == source_npc && now - kill.at_ms <= loot_window_ms && apart <= world_view::drop_match_ms;
	});
}

std::optional<tile_pos> pick_free_gold(const std::vector<gold_pile>& piles, tile_pos from, const std::vector<tile_pos>& active_players, bot_time now,
	const loot_settings& rules)
{
	if (rules.free_gold_detour_tiles <= 0) return std::nullopt;
	const bot_time grace_ms = static_cast<bot_time>(rules.free_gold_grace_seconds) * 1000;
	std::optional<tile_pos> best;
	for (const gold_pile& pile : piles)
	{
		const int detour = tile_distance(from, pile.tile);
		if (detour > rules.free_gold_detour_tiles) continue;
		const bool lain = now - pile.seen_ms >= grace_ms;
		if (!lain && players_near(active_players, pile.tile, rules.free_gold_player_radius) > 0) continue;
		if (!best || detour < tile_distance(from, *best)) best = pile.tile;
	}
	return best;
}

long long carried_weight(const game_data& data, const bot_character& character)
{
	long long total = 0;
	for (const item_slot& slot : character.bag)
	{
		if (slot.empty()) continue;
		const item_info* info = data.item(slot.item_id);
		if (info) total += static_cast<long long>(info->weight) * static_cast<long long>(std::max<std::uint64_t>(slot.count, 1));
	}
	return total;
}

void remember_left(std::vector<left_drop>& memory, tile_pos tile, int item_id, bot_time now, bot_time memory_ms)
{
	if (memory_ms <= 0) return;
	const auto same = std::find_if(memory.begin(), memory.end(), [&](const left_drop& drop) { return drop.tile == tile && drop.item_id == item_id; });
	if (same != memory.end()) same->until_ms = now + memory_ms;
	else memory.push_back({tile, item_id, now + memory_ms});
}

void remember_failed_gold(std::vector<left_drop>& memory, tile_pos tile, int item_id, bot_time now, const loot_settings& rules)
{
	remember_left(memory, tile, item_id, now, static_cast<bot_time>(std::max(rules.free_gold_retry_seconds, 30)) * 1000);
}

bool recently_left(std::vector<left_drop>& memory, tile_pos tile, int item_id, bot_time now)
{
	std::erase_if(memory, [now](const left_drop& drop) { return reached(now, drop.until_ms); });
	return std::any_of(memory.begin(), memory.end(), [&](const left_drop& drop) { return drop.tile == tile && drop.item_id == item_id; });
}

item_judgement judge_item(const game_data& data, const bot_character& character, int item_id, int count, double greed, bool caster,
	const std::vector<int>& refused, const loot_settings& rules)
{
	const item_info* info = data.item(item_id);
	if (!info) return {keep_verdict::leave, "unknown item"};
	const long long weight = static_cast<long long>(info->weight) * std::max(count, 1);
	const long long limit = static_cast<long long>(character.max_load) * hb::shared::balance::weight_units_per_stone;
	const long long load_after = carried_weight(data, character) + weight;
	if (limit > 0 && load_after > limit) return {keep_verdict::leave, "too heavy"};

	std::uint64_t held = 0;
	std::uint64_t special_held = 0;
	bool carried_copy = false;
	for (const item_slot& slot : character.bag)
	{
		if (slot.empty()) continue;
		const std::uint64_t units = std::max<std::uint64_t>(slot.count, 1);
		const item_info* other = data.item(slot.item_id);
		if (other && is_special_item(rules, *other)) special_held += units;
		if (slot.item_id != item_id) continue;
		held += units;
		carried_copy = carried_copy || !slot.equipped;
	}
	const bool joins_stack = info->stackable && held > 0;
	const int free_slots = static_cast<int>(character.bag.size()) - character.bag_used();
	if (!joins_stack && free_slots <= 0) return {keep_verdict::leave, "bag full"};
	if (item_id == item_ids::ItemId::Gold) return {keep_verdict::keep, "gold"};
	if (is_special_item(rules, *info))
	{
		return special_held < static_cast<std::uint64_t>(rules.special_max_carried) ? item_judgement{keep_verdict::keep, "special item"}
			: item_judgement{keep_verdict::leave, "enough of it"};
	}
	if (!carried_copy && is_gear_upgrade(data, character, *info, refused, rules, caster)) return {keep_verdict::keep, "gear that beats what it wears"};

	const int reserve = rules.reserve_base - static_cast<int>(std::lround(std::clamp(greed, 0.0, 1.0) * rules.reserve_span));
	if (!joins_stack && free_slots <= reserve) return {keep_verdict::leave, "keeping bag room"};
	if (info->type == consumable_item_type) return held < consumable_stack ? item_judgement{keep_verdict::keep, "consumable"} : item_judgement{keep_verdict::leave, "enough of it"};
	if (info->sell_price <= 0) return {keep_verdict::leave, "not worth its weight"};

	// Gold per stone, against a bar greed lowers: a greedy bot carries cheap junk too
	const double stones = std::max(static_cast<double>(info->weight) / hb::shared::balance::weight_units_per_stone, 0.1);
	const double per_stone = info->sell_price / stones;
	const double bar = (1.0 - std::clamp(greed, 0.0, 1.0)) * rules.sell_bar_per_stone;
	if (per_stone >= bar) return {keep_verdict::keep, "worth selling"};
	// A light load carries anything a shop pays something for to the next errand: the weight costs it nothing yet
	const bool light = limit > 0 && static_cast<double>(load_after) <= rules.light_load_share * static_cast<double>(limit);
	if (light && info->sell_price / 2 >= rules.min_sale_gold) return {keep_verdict::keep, "light load, sells"};
	return {keep_verdict::leave, "not worth its weight"};
}

bool map_admits_level(const world_data& world, std::string_view map, int level, int margin)
{
	const map_info* info = world.find_map(map);
	if (!info) return true;
	if (info->level_limit > 0 && level < info->level_limit) return false;
	return info->upper_level_limit <= 0 || level + std::max(margin, 0) <= info->upper_level_limit;
}

bool is_dangerous(const npc_info& npc, int level, int max_hp)
{
	if (npc.id == stone_golem_config && level < stone_golem_safe_level) return true;
	if (npc.id == giant_ant_config && level < giant_ant_safe_level) return true;
	return npc.max_damage * 2 >= std::max(max_hp, 1);
}

std::vector<danger_zone> danger_zones(const game_data& data, const std::vector<std::string>& maps, int level, int max_hp)
{
	std::vector<danger_zone> zones;
	for (const spot_generator& spot : data.spot_generators())
	{
		if (std::find(maps.begin(), maps.end(), spot.map) == maps.end()) continue;
		const npc_info* npc = data.npc(spot.npc_config_id);
		if (!npc || !is_dangerous(*npc, level, max_hp)) continue;
		zones.push_back({spot.map, spot.x - danger_margin, spot.y - danger_margin, spot.x + spot.width - 1 + danger_margin,
			spot.y + spot.height - 1 + danger_margin, spot.npc_config_id});
	}
	return zones;
}

bool in_danger(const std::vector<danger_zone>& zones, std::string_view map, tile_pos tile)
{
	return std::any_of(zones.begin(), zones.end(), [&](const danger_zone& zone) { return zone.contains(map, tile); });
}

int side_number(std::string_view side)
{
	if (side == "aresden") return 1;
	if (side == "elvine") return 2;
	return 0;
}

bool hostile_unit(const npc_info& npc, int own_side, bool criminal)
{
	if (npc.side >= 10 || npc.max_damage <= 0 || npc.target_search_range <= 0 || is_prey(npc)) return false;
	if (own_side == 0) return criminal;
	if (npc.side == 0) return false;
	return criminal || npc.side != own_side;
}

int hazard_reach(const npc_info& npc, int margin_tiles, bool keep_out_of_notice)
{
	const int reach = keep_out_of_notice ? std::max(npc.attack_range, npc.target_search_range) : npc.attack_range;
	return std::max(reach, 1) + std::max(margin_tiles, 0);
}

bool in_hazard(const std::vector<hazard_zone>& zones, tile_pos tile, int slack)
{
	return std::any_of(zones.begin(), zones.end(), [&](const hazard_zone& zone) { return zone.contains(tile, slack); });
}

bool shuns_hazards(const std::vector<hazard_zone>& zones, tile_pos start, const std::vector<tile_pos>& goals)
{
	return !zones.empty() && !in_hazard(zones, start)
		&& std::any_of(goals.begin(), goals.end(), [&zones](tile_pos goal) { return !in_hazard(zones, goal); });
}

const hazard_zone* pressing_hazard(const std::vector<hazard_zone>& zones, tile_pos self, int closing_buffer)
{
	const hazard_zone* deepest = nullptr;
	int deepest_edge = 0;
	for (const hazard_zone& zone : zones)
	{
		if (!zone.contains(self) && !(zone.closing && zone.contains(self, std::max(closing_buffer, 0)))) continue;
		const int edge = std::max(std::abs(self.x - zone.centre.x), std::abs(self.y - zone.centre.y)) - zone.radius;
		if (!deepest || edge < deepest_edge)
		{
			deepest = &zone;
			deepest_edge = edge;
		}
	}
	return deepest;
}

std::optional<hazard_flight> plan_hazard_flight(const std::vector<hazard_zone>& zones, tile_pos self, int flee_slack, int closing_buffer,
	bool on_spot)
{
	const hazard_zone* pressing = pressing_hazard(zones, self, closing_buffer);
	if (!pressing) return std::nullopt;
	const int min_from = pressing->radius + std::max({flee_slack, std::max(closing_buffer, 0) + 1, 1});
	return hazard_flight{*pressing, min_from, on_spot};
}

void drop_hazard_goals(std::vector<tile_pos>& goals, const std::vector<hazard_zone>& zones)
{
	std::erase_if(goals, [&zones](tile_pos goal) { return in_hazard(zones, goal); });
}

bool refuses_after_step_aside(const std::vector<hazard_zone>& zones, tile_pos self, const std::vector<tile_pos>& ahead, bool planned_round)
{
	if (planned_round) return false;
	const auto inside = [&zones](tile_pos tile) { return in_hazard(zones, tile); };
	// From inside a zone the first steps are the way out: only a zone the path enters again once out counts
	const auto out = in_hazard(zones, self) ? std::find_if_not(ahead.begin(), ahead.end(), inside) : ahead.begin();
	return std::any_of(out, ahead.end(), inside);
}

int judged_radius(int radius, int floor, const wits& mind, std::mt19937& random, double mild)
{
	if (radius <= floor || !mind.slips(random)) return radius;
	return std::max(radius - static_cast<int>(std::lround(mind.grow(mild, static_cast<double>(radius - floor)))), floor);
}

std::string home_farm_of(std::string_view town)
{
	if (town == "aresden") return "arefarm";
	if (town == "elvine") return "elvfarm";
	return {};
}

std::string cityhall_of(std::string_view town)
{
	if (town == "aresden") return "cityhall_1";
	if (town == "elvine") return "cityhall_2";
	return {};
}

bool wants_citizenship(int level, std::string_view location)
{
	return level >= citizenship_level && location == "NONE";
}

std::string_view citizenship_refusal(int level, std::string_view location, std::string_view map, const map_info* map_row,
	std::string_view home_town)
{
	if (level < citizenship_level) return "below level 5";
	if (location != "NONE") return "not a traveller";
	const std::string hall = cityhall_of(home_town);
	if (hall.empty()) return "no home town";
	if (map != hall) return "not in the home town's city hall";
	if (!map_row || map_row->location != home_town) return "the city hall's maps row is not of the home town";
	return {};
}

} // namespace hb::bot_host
