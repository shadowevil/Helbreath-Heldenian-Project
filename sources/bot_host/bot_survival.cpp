// bot_survival.cpp: survival thresholds, item choice, the survival guard and the death memory. Notes: bot_survival.h.

#include "bot_survival.h"
#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_knowledge.h"
#include "bot_log_channels.h"
#include "bot_pack.h"
#include "bot_planner.h"
#include "bot_session.h"
#include "bot_tasks.h"
#include "bot_tasks_pvp.h"
#include "bot_thoughts.h"
#include "item/item_enums.h"
#include "log.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>

namespace hb::bot_host
{

namespace item_ids = hb::shared::item;

constexpr int consumable_type = 1;    // items.item_type of potions, food and scrolls
constexpr int recall_effect_value = 1;   // the Magic effect's value1 the server teleports for (item_manager.cpp use_item_handler)

survival_thresholds survival_thresholds_for(double caution, const escape_settings& escape)
{
	const double c = std::clamp(caution, 0.0, 1.0);
	survival_thresholds limits;
	const auto line = [c](double base, double per_caution) { return std::min(base + per_caution * c, 1.0); };
	limits.potion_hp = line(escape.potion_hp_base, escape.potion_hp_per_caution);
	limits.flee_hp = line(escape.flee_hp_base, escape.flee_hp_per_caution);
	limits.rest_below_hp = line(escape.rest_below_hp_base, escape.rest_below_hp_per_caution);
	limits.rest_until_hp = line(escape.rest_until_hp_base, escape.rest_until_hp_per_caution);
	limits.logout_hp = line(escape.logout_hp_base, escape.logout_hp_per_caution);
	limits.mana = escape.mana_share;
	limits.stamina = escape.stamina_share;
	limits.eat_hunger = escape.eat_hunger_base + static_cast<int>(std::lround(escape.eat_hunger_per_caution * c));
	limits.fight_wound_threat_multiple = escape.fight_wound_threat_multiple;
	limits.scratch_potion_share = escape.scratch_potion_share;
	limits.drink_potions = escape.drink_potions;
	limits.drink_flee_share = escape.drink_flee_share;
	limits.drink_floor_share = escape.drink_floor_share;
	limits.drink_to_rest = escape.drink_to_rest;
	limits.cure_quick = escape.cure_quick;
	limits.resume_margin = escape.resume_margin;
	return limits;
}

std::string_view item_use_name(item_use::type use)
{
	switch (use)
	{
	case item_use::health:  return "health potion";
	case item_use::mana:    return "mana potion";
	case item_use::stamina: return "revitalizing potion";
	case item_use::cure:    return "cure (revitalizing potion)";
	case item_use::food:    return "food";
	case item_use::recall:  return "recall scroll";
	case item_use::manual:  return "manual";
	}
	return "item";
}

bool serves(const item_info& item, item_use::type use)
{
	if (item.type != consumable_type) return false;
	const auto effect = static_cast<item_ids::ItemEffectType>(item.effect_type);
	switch (use)
	{
	case item_use::health:  return effect == item_ids::ItemEffectType::HP;
	case item_use::mana:    return effect == item_ids::ItemEffectType::MP;
	case item_use::stamina:
	case item_use::cure:    return effect == item_ids::ItemEffectType::SP;
	case item_use::food:    return effect == item_ids::ItemEffectType::HPStock;
	case item_use::recall:  return effect == item_ids::ItemEffectType::Magic && !item.effect_values.empty() && item.effect_values[0] == recall_effect_value;
	case item_use::manual:  return effect == item_ids::ItemEffectType::StudySkill;
	}
	return false;
}

double average_effect(const item_info& item)
{
	const auto& v = item.effect_values;
	if (v.size() < 3 || v[0] <= 0 || v[1] <= 0) return 0.0;
	return v[0] * (v[1] + 1) / 2.0 + v[2];
}

int count_for(const game_data& data, const bot_character& character, item_use::type use)
{
	int count = 0;
	for (const item_slot& slot : character.bag)
	{
		if (slot.empty()) continue;
		const item_info* info = data.item(slot.item_id);
		if (info && serves(*info, use)) count += static_cast<int>(std::max<std::uint64_t>(slot.count, 1));
	}
	return count;
}

int pick_item(const game_data& data, const bot_character& character, item_use::type use, int need)
{
	const bool by_price = use == item_use::cure || use == item_use::recall;
	int best = -1;
	double best_gap = std::numeric_limits<double>::max();
	double best_size = 0.0;
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		if (slot.empty()) continue;
		const item_info* info = data.item(slot.item_id);
		if (!info || !serves(*info, use)) continue;
		// The cheapest for a cure or a scroll; else the nearest the need, the smaller on a tie
		const double size = by_price ? info->sell_price : average_effect(*info);
		const double gap = by_price ? size : std::abs(size - need);
		if (best < 0 || gap < best_gap || (gap == best_gap && size < best_size))
		{
			best = static_cast<int>(i);
			best_gap = gap;
			best_size = size;
		}
	}
	return best;
}

survival_view survival_view_of(const game_data& data, const bot_character& character, bool mage, bool fighting, int threat, int burst_damage,
	int burst_round)
{
	survival_view view;
	view.hp = character.hp;
	view.max_hp = std::max(character.max_hp, 1);
	view.mp = character.mp;
	view.max_mp = character.max_mp;
	view.sp = character.sp;
	view.max_sp = character.max_sp;
	view.hunger = character.hunger;
	view.poisoned = character.poisoned;
	view.mage = mage;
	view.fighting = fighting;
	view.threat = threat;
	view.burst_damage = std::max(burst_damage, 0);
	view.burst_round = std::max(burst_round, 0);
	// One pass over the bag (it runs every tick for every bot)
	for (const item_slot& slot : character.bag)
	{
		if (slot.empty()) continue;
		const item_info* info = data.item(slot.item_id);
		if (!info) continue;
		const int count = static_cast<int>(std::max<std::uint64_t>(slot.count, 1));
		if (serves(*info, item_use::health))
		{
			view.health_items += count;
			const double effect = average_effect(*info);
			if (view.smallest_health == 0.0 || effect < view.smallest_health) view.smallest_health = effect;
		}
		else if (serves(*info, item_use::mana)) view.mana_items += count;
		else if (serves(*info, item_use::stamina)) view.stamina_items += count;
		else if (serves(*info, item_use::food)) view.food_items += count;
		else if (serves(*info, item_use::recall)) view.recall_items += count;
	}
	return view;
}

std::optional<item_use::type> next_item_use(const survival_view& view, const survival_thresholds& limits, std::uint8_t blocked)
{
	const auto open = [blocked](item_use::type use) { return (blocked & use_bit(use)) == 0; };
	const bool wound = view.max_hp - view.hp >= view.smallest_health * limits.scratch_potion_share;   // no potion for a scratch
	const bool fight_wound = view.fighting && view.threat > 0 && view.hp < limits.fight_wound_threat_multiple * view.threat && wound;
	const bool burst_wound = view.burst_damage > 0 && foreseen_hp(view) < view.max_hp * limits.potion_hp && wound;
	// Hurt out of a fight: a potion, not a rest to regenerate (HH-0727)
	const bool rest_wound = !view.fighting && limits.drink_to_rest && view.hp < view.max_hp * limits.rest_below_hp && wound;
	const bool low_hp = view.hp < view.max_hp * limits.potion_hp || fight_wound || burst_wound || rest_wound;
	if (open(item_use::health) && view.health_items > 0 && view.hp < view.max_hp && low_hp) return item_use::health;
	if (open(item_use::cure) && view.poisoned && view.stamina_items > 0) return item_use::cure;
	if (open(item_use::stamina) && view.stamina_items > 0 && view.max_sp > 0
		&& ((view.fighting && view.sp < view.max_sp * limits.stamina) || (view.road_potion && !view.fighting)))
	{
		return item_use::stamina;
	}
	if (open(item_use::mana) && view.mage && view.mana_items > 0 && view.max_mp > 0 && view.mp < view.max_mp * limits.mana) return item_use::mana;
	if (open(item_use::food) && !view.fighting && view.food_items > 0 && view.hunger >= 0 && view.hunger <= limits.eat_hunger) return item_use::food;
	return std::nullopt;
}

bool road_potion_due(const travel_settings& settings, bool trait, bool walking, int steps_left, int sp, int max_sp, int stamina_items)
{
	return trait && walking && max_sp > 0 && steps_left > settings.road_potion_min_tiles && sp < max_sp * settings.road_potion_sp_share
		&& stamina_items > settings.road_potion_keep;
}

int potion_hold_hp(const survival_thresholds& limits, int max_hp, const wits& mind)
{
	return static_cast<int>(std::max(max_hp, 0) * mind.grow(limits.potion_hp, limits.flee_hp));
}

bool use_due(item_use::type wanted, bot_time now, const use_timing& timing, int hp, int threat)
{
	const bool lethal = wanted == item_use::health && hp <= threat;
	if (!reached(now, lethal ? timing.prompt_at_ms : timing.act_at_ms)) return false;
	return wanted != item_use::health || timing.hold_hp <= 0 || hp < timing.hold_hp || lethal;
}

bool should_escape(const survival_view& view, const survival_thresholds& limits, bool attacked)
{
	if (!attacked || view.hp <= 0) return false;
	const double flee_at = view.max_hp * limits.flee_hp;
	const int hp = foreseen_hp(view);
	if (hp >= flee_at) return false;
	if (view.health_items == 0) return true;
	// The floor: nearly dead with a hit at hand that outweighs the HP, a potion's reaction and cooldown come too late
	if (view.hp < flee_at * limits.drink_floor_share && view.threat > view.hp) return true;
	// Potions held: it drinks first, so what it would have after drinking counts (HH-0727)
	double after = hp;
	if (limits.drink_potions > 0 && view.smallest_health > 0.0)
	{
		const int drunk = std::min(limits.drink_potions, view.health_items);
		after = std::min<double>(view.hp + drunk * view.smallest_health, view.max_hp) - view.burst_damage;
	}
	return after < flee_at * limits.drink_flee_share;
}

/// <summary>The burst's size test alone: the rule on and the window's damage at least burst_min_share of the maximum.</summary>
static bool burst_sized(const burst_read& read, const escape_settings& settings)
{
	return settings.burst_lookahead_rounds > 0.0 && read.window_damage > 0
		&& read.window_damage >= settings.burst_min_share * std::max(read.max_hp, 1);
}

bool burst_armed(const burst_read& read, const escape_settings& settings)
{
	return burst_sized(read, settings) && (read.threat > 0 || read.closing_threat > 0 || read.attacked);
}

int burst_damage(const burst_read& read, const escape_settings& settings)
{
	if (!burst_armed(read, settings)) return 0;
	const double round_ms = std::max(settings.burst_round_ms, 1);
	const double rate = read.window_damage * round_ms / std::max<double>(settings.burst_window_ms, round_ms);
	const double prior = settings.burst_threat_weight * read.threat + settings.burst_closing_weight * read.closing_threat;
	const double per_round = read.window_hits >= settings.burst_min_hits ? rate : std::max(rate, prior);
	return static_cast<int>(std::lround(per_round * settings.burst_lookahead_rounds));
}

int burst_round_damage(int burst_damage, const escape_settings& settings)
{
	if (settings.burst_lookahead_rounds <= 0.0) return 0;
	return static_cast<int>(std::lround(std::max(burst_damage, 0) / settings.burst_lookahead_rounds));
}

int closing_threat(const bot_session& session, const game_data& data, bot_time now, bot_time memory_ms, const pack_settings& pack)
{
	const navigator& nav = session.navigation();
	const tile_pos self = nav.position();
	int total = 0;
	for (const seen_entity* npc : nav.view().npcs())
	{
		if (chebyshev(npc->tile, self) <= 1 || hit_me_lately(*npc, now, memory_ms) || !closing_in(*npc, self, now, pack)) continue;
		if (const npc_info* info = data.npc(npc->config_id); info && is_prey(*info)) total += info->max_damage;
	}
	return total;
}

burst_read burst_read_of(const bot_session& session, const game_data& data, bot_time now, int threat, const bot_config& config)
{
	const escape_settings& rules = config.escape;
	const bot_time since = now - std::max(rules.burst_window_ms, rules.burst_round_ms);
	burst_read read;
	read.window_damage = session.hp_drops().damage_since(since);
	read.window_hits = session.hp_drops().hits_since(since);
	read.threat = threat;
	read.max_hp = std::max(session.character().max_hp, 1);
	// The closing walk and the attackers are only read once a burst-sized fall came (scans of the view)
	if (burst_sized(read, rules))
	{
		read.closing_threat = closing_threat(session, data, now, rules.attacker_memory_ms, config.pack);
		read.attacked = under_attack(session, data, now, rules.attacker_memory_ms);
	}
	return read;
}

bool may_escape_again(bool task_is_escape, bool broke_contact, std::optional<bot_time> resting_since_ms, std::optional<bot_time> last_escape_ms,
	bot_time now, const escape_settings& escape)
{
	if (last_escape_ms && !reached(now, *last_escape_ms + escape.escape_cooldown_ms)) return false;
	if (!task_is_escape) return true;
	return broke_contact && resting_since_ms && reached(now, *resting_since_ms + escape.escape_min_rest_ms);
}

bool wants_rest(const survival_view& view, const survival_thresholds& limits)
{
	if (limits.drink_to_rest && view.health_items > 0) return false;   // it drinks (next_item_use) rather than wait to regenerate
	return !view.fighting && view.hunger != 0 && view.hp > 0 && view.hp < view.max_hp * limits.rest_below_hp;
}

heal_way heal_way_for(const survival_view& view, const survival_thresholds& limits, std::optional<int> shop_doors, int max_doors, bool can_buy)
{
	if (limits.drink_to_rest && view.health_items > 0) return heal_way::drink;
	if (can_buy && shop_doors && *shop_doors <= max_doors) return heal_way::shop;
	return heal_way::rest;
}

bool shop_door_within(const std::vector<tile_pos>& door_tiles, tile_pos from, int max_tiles)
{
	if (door_tiles.empty()) return true;
	return std::ranges::any_of(door_tiles, [&](tile_pos door) { return std::max(std::abs(door.x - from.x), std::abs(door.y - from.y)) <= max_tiles; });
}

bool rest_cap_applies(bool logout_rest, bool poisoned)
{
	return !logout_rest && !poisoned;
}

bool pause_blocks_rest(bool paused, bool trip_possible)
{
	return paused && trip_possible;
}

bool rest_capped(bot_time rest_started_ms, bot_time now, int max_seconds)
{
	return reached(now, rest_started_ms + static_cast<bot_time>(max_seconds) * 1000);
}

bool idle_long_enough(bot_time since_ms, bot_time now, int log_seconds)
{
	return now >= since_ms && now - since_ms >= static_cast<bot_time>(log_seconds) * 1000;
}

double resume_share(const survival_view& view, const survival_thresholds& limits)
{
	const bool drinks = limits.drink_to_rest && view.health_items > 0;
	return std::min(limits.rest_below_hp + (drinks ? 0.0 : limits.resume_margin), limits.rest_until_hp);
}

std::string rest_stall_cause(const survival_view& view)
{
	if (view.hunger == 0) return "hunger 0: regeneration stops until it eats";
	if (view.poisoned) return std::format("poisoned (hunger {}): the poison takes what regeneration gives{}", view.hunger,
		view.stamina_items > 0 ? ", with a cure potion held" : ", with no cure potion");
	if (view.hunger > 0 && view.hunger < 30) return std::format("hunger {} slows regeneration", view.hunger);
	return std::format("hunger {}, not poisoned: no cause the state shows (a hit from range, or regeneration too slow)", view.hunger);
}

std::string escape_death_cause(const survival_view& view, bool attacked)
{
	std::string cause = std::format("last seen at {}/{} HP", view.hp, view.max_hp);
	if (view.poisoned) cause += view.stamina_items > 0 ? ", poisoned with a cure potion held" : ", poisoned with no cure potion";
	if (view.hunger == 0) cause += ", hunger 0 (nothing regenerates)";
	else if (view.hunger > 0) cause += std::format(", hunger {}", view.hunger);
	cause += view.health_items > 0 ? std::format(", {} health potions undrunk", view.health_items) : ", no health potion";
	if (view.recall_items == 0) cause += ", no recall scroll";
	if (attacked) cause += ", an attacker still on it";
	return cause;
}

bool hurt_for_logout(const survival_view& view, const survival_thresholds& limits)
{
	return view.poisoned || view.hp < view.max_hp * limits.logout_hp;
}

bool hit_me_lately(const seen_entity& npc, bot_time now, bot_time memory_ms)
{
	return npc.hit_me_ms && now - *npc.hit_me_ms <= memory_ms;
}

int threat_share(const threat_source& npc, tile_pos self)
{
	// A monster next to it, or anything that hit it: a guard or a shopkeeper beside it that never swings at it is no threat
	return npc.hit_me || (npc.prey && chebyshev(npc.tile, self) <= 1) ? npc.max_damage : 0;
}

int threat_of(const std::vector<threat_source>& npcs, tile_pos self)
{
	int total = 0;
	for (const threat_source& npc : npcs) total += threat_share(npc, self);
	return total;
}

threat_source threat_source_of(const seen_entity& npc, const npc_info& info, bot_time now, bot_time memory_ms)
{
	return {npc.tile, info.max_damage, is_prey(info), hit_me_lately(npc, now, memory_ms)};
}

int threat_round(const bot_session& session, const game_data& data, bot_time now, bot_time memory_ms, std::uint16_t except)
{
	const navigator& nav = session.navigation();
	int total = 0;
	for (const seen_entity* npc : nav.view().npcs())
	{
		if (npc->id == except) continue;
		if (const npc_info* info = data.npc(npc->config_id)) total += threat_share(threat_source_of(*npc, *info, now, memory_ms), nav.position());
	}
	return total;
}

bool under_attack(const bot_session& session, const game_data& data, bot_time now, bot_time memory_ms)
{
	return monster_attacks_me(session, now, memory_ms) || last_attacker(session, data, now, memory_ms).has_value();
}

std::optional<tile_pos> last_attacker(const bot_session& session, const game_data& data, bot_time now, bot_time memory_ms)
{
	const seen_entity* last = nullptr;
	const auto consider = [&](const std::vector<const seen_entity*>& entities, bool players)
	{
		for (const seen_entity* entity : entities)
		{
			if (hit_me_lately(*entity, now, memory_ms) && (!last || *entity->hit_me_ms > *last->hit_me_ms)
				&& (!players || player_swing_counts(session, data, *entity, now)))
			{
				last = entity;
			}
		}
	};
	const world_view& view = session.navigation().view();
	consider(view.npcs(), false);
	consider(view.players(), true);   // HH-0672: a player's swing at the bot is an attack too, when it can land
	return last ? std::optional<tile_pos>(last->tile) : std::nullopt;
}

std::optional<tile_pos> flee_from(tile_pos self, std::optional<tile_pos> attacker, std::optional<tile_pos> nearest, bool hit_lately)
{
	if (attacker) return attacker;
	if (nearest) return nearest;
	return hit_lately ? std::optional<tile_pos>(self) : std::nullopt;
}

std::optional<tile_pos> escape_threat(std::optional<tile_pos> attacker, std::optional<tile_pos> escape_start)
{
	return attacker ? attacker : escape_start;
}

bool keeps_distance(tile_pos from, tile_pos tile, std::optional<tile_pos> threat)
{
	return !threat || chebyshev(*threat, tile) >= chebyshev(*threat, from);
}

leg_bounds flight_leg_bounds(int legs_started, std::optional<tile_pos> threat, std::optional<tile_pos> escape_start)
{
	if (legs_started <= 0) return {};
	return {threat, escape_start};
}

bool leg_clear(tile_pos from, tile_pos tile, const std::vector<leg_shun>& shun)
{
	const int steps = chebyshev(from, tile);
	for (int step = 1; step <= steps; ++step)
	{
		// The straight line's tile at this step, rounded to the nearest
		const tile_pos at{from.x + static_cast<int>(std::lround(static_cast<double>(tile.x - from.x) * step / steps)),
			from.y + static_cast<int>(std::lround(static_cast<double>(tile.y - from.y) * step / steps))};
		for (const leg_shun& monster : shun)
		{
			if (chebyshev(at, monster.tile) <= monster.radius) return false;
		}
	}
	return true;
}

std::vector<std::vector<tile_pos>> flight_leg_passes(tile_pos from, tile_pos away_from, int min_from, int reach,
	const std::function<bool(tile_pos)>& usable, const std::vector<leg_shun>& shun)
{
	// Each tile's usable answer once, across both passes (-1 not asked yet)
	const int side = 2 * reach + 1;
	std::vector<int> known(static_cast<std::size_t>(side * side), -1);
	const auto usable_once = [&](tile_pos tile)
	{
		const int dx = tile.x - from.x + reach;
		const int dy = tile.y - from.y + reach;
		if (dx < 0 || dy < 0 || dx >= side || dy >= side) return usable(tile);
		int& answer = known[static_cast<std::size_t>(dy * side + dx)];
		if (answer < 0) answer = usable(tile) ? 1 : 0;
		return answer == 1;
	};
	std::vector<std::vector<tile_pos>> passes;
	if (!shun.empty())
	{
		std::vector<tile_pos> clear;
		for (int dy = -reach; dy <= reach; ++dy)
		{
			for (int dx = -reach; dx <= reach; ++dx)
			{
				const tile_pos tile{from.x + dx, from.y + dy};
				if (chebyshev(from, tile) >= 2 && chebyshev(away_from, tile) >= min_from && usable_once(tile) && leg_clear(from, tile, shun))
				{
					clear.push_back(tile);
				}
			}
		}
		if (!clear.empty()) passes.push_back(std::move(clear));
	}
	if (auto any = walk_away_tiles(from, away_from, min_from, reach, usable_once); !any.empty()) passes.push_back(std::move(any));
	return passes;
}

tile_pos settle_away_from(std::optional<tile_pos> monster, tile_pos self)
{
	return monster.value_or(self);
}

bool runs_again(bool hit_lately, bool defending)
{
	return hit_lately && !defending;
}

bool breaks_out(bool hit_lately, bool defending, bool legs_spent, bool no_leg, bool too_hurt)
{
	return hit_lately && !defending && (legs_spent || (no_leg && too_hurt));
}

death_weighting death_weighting_for(const travel_settings& travel, int level)
{
	return {level, travel.death_level_band, travel.death_old_level_share, travel.death_map_kind_share, travel.death_map_share, travel.death_memory_seconds,
		travel.death_reach_tiles, travel.killer_kind_share, travel.danger_factor_base, travel.danger_factor_per_caution, travel.min_death_weight,
		travel.max_deaths_kept};
}

double death_weight(const death_record& death, double play_seconds, double memory_seconds)
{
	const double age = std::max(play_seconds - death.play_seconds, 0.0);
	return std::exp(-age / memory_seconds);
}

double leveled_death_weight(const death_record& death, double play_seconds, const death_weighting& rules)
{
	const double weight = death_weight(death, play_seconds, rules.memory_seconds);
	const bool weaker_then = rules.level_band > 0 && rules.level > 0 && death.level > 0 && death.level + rules.level_band <= rules.level;
	return weaker_then ? weight * rules.old_level_share : weight;
}

/// <summary>Whether a death on the area's map lies within reach tiles of the width x height area at (x, y).</summary>
static bool died_near(const death_record& death, int x, int y, int width, int height, int reach)
{
	return death.x >= x - reach && death.y >= y - reach && death.x <= x + width - 1 + reach && death.y <= y + height - 1 + reach;
}

double area_danger(const std::vector<death_record>& deaths, std::string_view map, int x, int y, int width, int height, double play_seconds,
	const death_weighting& rules)
{
	double danger = 0.0;
	for (const death_record& death : deaths)
	{
		if (death.map == map && died_near(death, x, y, width, height, rules.reach)) danger += leveled_death_weight(death, play_seconds, rules);
	}
	return danger;
}

double kind_danger(const std::vector<death_record>& deaths, int config_id, double play_seconds, const death_weighting& rules)
{
	if (config_id < 0) return 0.0;
	double danger = 0.0;
	for (const death_record& death : deaths)
	{
		if (death.killer_config == config_id) danger += leveled_death_weight(death, play_seconds, rules);
	}
	return danger * rules.kind_share;
}

double map_kind_danger(const std::vector<death_record>& deaths, const hunting_spot& spot, double play_seconds, const death_weighting& rules)
{
	if (rules.map_kind_share <= 0.0) return 0.0;
	double danger = 0.0;
	for (const death_record& death : deaths)
	{
		if (death.map != spot.map || death.killer_config < 0) continue;
		const bool about = std::any_of(spot.mix.begin(), spot.mix.end(), [&](const mix_entry& entry) { return entry.npc_config_id == death.killer_config; });
		if (about) danger += leveled_death_weight(death, play_seconds, rules);
	}
	return danger * rules.map_kind_share;
}

double map_danger(const std::vector<death_record>& deaths, const hunting_spot& spot, double play_seconds, const death_weighting& rules)
{
	if (rules.map_share <= 0.0) return 0.0;
	double danger = 0.0;
	for (const death_record& death : deaths)
	{
		if (death.map == spot.map && !died_near(death, spot.x, spot.y, spot.width, spot.height, rules.reach)) danger += leveled_death_weight(death, play_seconds, rules);
	}
	return danger * rules.map_share;
}

double danger_factor(double danger, double caution, const death_weighting& rules)
{
	return 1.0 / (1.0 + (rules.danger_base + rules.danger_per_caution * std::clamp(caution, 0.0, 1.0)) * std::max(danger, 0.0));
}

std::vector<double> spot_death_factors(const std::vector<hunting_spot>& spots, const std::vector<death_record>& deaths, double play_seconds,
	double caution, const death_weighting& rules)
{
	std::vector<double> factors;
	factors.reserve(spots.size());
	for (const hunting_spot& spot : spots)
	{
		const double danger = area_danger(deaths, spot.map, spot.x, spot.y, spot.width, spot.height, play_seconds, rules)
			+ std::max(kind_danger(deaths, spot.npc_config_id, play_seconds, rules), map_kind_danger(deaths, spot, play_seconds, rules))
			+ map_danger(deaths, spot, play_seconds, rules);
		factors.push_back(danger_factor(danger, caution, rules));
	}
	return factors;
}

void forget_old_deaths(std::vector<death_record>& deaths, double play_seconds, const death_weighting& rules)
{
	std::erase_if(deaths, [play_seconds, &rules](const death_record& death) { return death_weight(death, play_seconds, rules.memory_seconds) < rules.min_weight; });
	const auto kept = static_cast<std::size_t>(std::max(rules.max_kept, 0));
	if (deaths.size() > kept) deaths.erase(deaths.begin(), deaths.end() - static_cast<std::ptrdiff_t>(kept));
}

int killer_config(const game_data& data, std::string_view killer)
{
	constexpr std::string_view prefix = "npc.";
	constexpr std::string_view suffix = ".name";
	if (!killer.starts_with(prefix) || !killer.ends_with(suffix) || killer.size() <= prefix.size() + suffix.size()) return -1;
	const std::string_view name = killer.substr(prefix.size(), killer.size() - prefix.size() - suffix.size());
	for (const auto& [id, npc] : data.npcs())
	{
		if (npc.name == name) return id;
	}
	return -1;
}

void survival_guard::reset()
{
	m_pending.reset();
	m_wanted.reset();
	m_act_at_ms = 0;
	m_prompt_at_ms = 0;
	m_critical = false;
	m_hold_hp = 0;
	m_next_use_ms = 0;
	m_recall_lock_until_ms = 0;
	m_last_hp = -1;
	m_blocked_until = {};
	m_next_refusal_log_ms = 0;
	m_used = {};
}

std::uint8_t survival_guard::blocked(bot_time now) const
{
	std::uint8_t mask = 0;
	for (std::size_t use = 0; use < m_blocked_until.size(); ++use)
	{
		if (!reached(now, m_blocked_until[use])) mask |= use_bit(static_cast<item_use::type>(use));
	}
	return mask;
}

void survival_guard::update(bot_session& session, const game_data& data, const personality& traits, const escape_settings& escape, bool mage,
	bool fighting, int threat, int burst_damage, int burst_round, std::mt19937& random, bot_time now, const wits& mind, bool road_potion)
{
	if (session.dead() || session.current_state() != bot_session::state::in_game)
	{
		m_wanted.reset();
		m_pending.reset();   // a use out at a death: the restart's bag is no answer to it
		m_last_hp = -1;
		return;
	}
	const int hp_now = session.hp();
	if (hit_locks_recall(m_last_hp, hp_now, session.character().poisoned, session.character().poisoned && under_attack(session, data, now, escape.attacker_memory_ms)))
	{
		note_recall_lock(now, escape.recall_lock_ms);
	}
	m_last_hp = hp_now;
	if (m_pending)
	{
		follow(session, random, now, escape);
		return;
	}
	if (!reached(now, m_next_use_ms)) return;

	const bot_character& character = session.character();
	survival_view view = survival_view_of(data, character, mage, fighting, threat, burst_damage, burst_round);
	view.road_potion = road_potion;
	const survival_thresholds limits = survival_thresholds_for(traits.caution, escape);
	const auto wanted = next_item_use(view, limits, blocked(now));
	if (!wanted)
	{
		m_wanted.reset();
		return;
	}
	// A poisoned bot reaches for its cure at once (HH-0727), a hurt one for its potion as the critical need does
	const bool critical = foreseen_hp(view) < view.max_hp * limits.flee_hp;
	const bool hurry = critical || (*wanted == item_use::cure && limits.cure_quick);
	const auto quick_reaction = [&random, &escape]
	{
		return static_cast<bot_time>(std::uniform_int_distribution<int>(escape.quick_reaction_min_ms, escape.quick_reaction_max_ms)(random));
	};
	if (m_wanted == wanted && *wanted == item_use::health && view.burst_damage > 0 && critical && !m_critical)
	{
		// A potion wanted calm turned critical by a burst (HH-0702): the quick reaction from now, a slip's lateness kept. Only a burst does
		// this, so with the burst rule off the guard is the old one exactly
		m_critical = true;
		const bot_time quick = now + quick_reaction();
		if (quick < m_prompt_at_ms)
		{
			m_act_at_ms -= m_prompt_at_ms - quick;
			m_prompt_at_ms = quick;
			think(thought_kind::fight, session.account(), std::format("reaches for its potion sooner at HP {}/{}: a burst foreseen at {} leaves {}, "
				"under its flee line {:.0f}", view.hp, view.max_hp, view.burst_damage, foreseen_hp(view), view.max_hp * limits.flee_hp));
		}
	}
	if (m_wanted != wanted)
	{
		// A player sees the need, then reaches for the item: quicker when it is bad
		m_wanted = wanted;
		m_critical = critical;
		const double pause_scale = std::clamp(traits.pause_scale, escape.pause_scale_min, escape.pause_scale_max);
		const auto calm_reaction = [&random, &escape, pause_scale]
		{
			return static_cast<bot_time>(std::uniform_int_distribution<int>(escape.calm_reaction_min_ms, escape.calm_reaction_max_ms)(random) * pause_scale);
		};
		m_act_at_ms = now + (hurry ? quick_reaction() : calm_reaction());
		m_prompt_at_ms = m_act_at_ms;
		// A slip of mind (HH-0688): it notices the need late, one more ordinary reaction time later for a bright bot, up to three for a new
		// player (critical or not); a health potion it also holds back, fighting on until its HP falls to a lower line: its potion line for
		// a bright bot, its flee line for a new player
		m_hold_hp = 0;
		if (mind.slips(random))
		{
			const bot_time late = static_cast<bot_time>(calm_reaction() * mind.grow(escape.late_use_slip_mild, escape.late_use_slip_gross));
			m_act_at_ms += late;
			if (*wanted == item_use::health) m_hold_hp = potion_hold_hp(limits, view.max_hp, mind);
			mind.note(session.account(), "late_use", std::format("{} {} ms late at hp {}/{} mp {}/{}{}", item_use_name(*wanted), late, view.hp,
				view.max_hp, view.mp, view.max_mp, m_hold_hp > 0 ? std::format(", holds the potion to hp {}", m_hold_hp) : std::string()));
		}
	}
	if (!use_due(*wanted, now, {m_act_at_ms, m_prompt_at_ms, m_hold_hp}, view.hp, std::max(view.threat, view.burst_round))) return;

	int need = 0;
	switch (*wanted)
	{
	case item_use::health:  need = view.max_hp - view.hp; break;
	case item_use::mana:    need = view.max_mp - view.mp; break;
	case item_use::stamina: need = view.max_sp - view.sp; break;
	case item_use::food:    need = 100 - std::max(view.hunger, 0); break;
	case item_use::cure:
	case item_use::recall:
	case item_use::manual:  break;
	}
	const int slot = pick_item(data, character, *wanted, need);
	if (slot >= 0 && send(session, slot, *wanted, now))
	{
		const item_info* info = data.item(character.bag[static_cast<std::size_t>(slot)].item_id);
		hb::logger::log<hb::log_channel::brain>("{}: uses {} ({}, slot {}) at hp {}/{} mp {}/{} sp {}/{} hunger {}{}; {} of that kind left after it",
			session.account(), item_use_name(*wanted), info ? info->name : "?", slot, view.hp, view.max_hp, view.mp, view.max_mp, view.sp, view.max_sp,
			view.hunger, view.poisoned ? ", poisoned" : "", count_for(data, character, *wanted) - 1);
		if (*wanted == item_use::stamina && view.road_potion)
		{
			hb::logger::log<hb::log_channel::brain>("{}: road potion: drinks a revitalizing potion on its way at sp {}/{}", session.account(), view.sp, view.max_sp);
		}
		if (*wanted == item_use::health && view.burst_damage > 0)
		{
			// A potion only the burst called for (HH-0702), for tuning live
			survival_view plain = view;
			plain.burst_damage = 0;
			if (next_item_use(plain, limits) != item_use::health)
			{
				think(thought_kind::fight, session.account(), std::format("drinks early at HP {}/{}: a burst foreseen at {} over the next rounds "
					"leaves {}, under its potion line {:.0f}", view.hp, view.max_hp, view.burst_damage, foreseen_hp(view), view.max_hp * limits.potion_hp));
			}
		}
	}
	m_wanted.reset();
}

bool survival_guard::use_recall(bot_session& session, const game_data& data, bot_time now)
{
	if (m_pending || !reached(now, m_next_use_ms) || recall_locked(now)) return false;
	const int slot = pick_item(data, session.character(), item_use::recall, 0);
	return slot >= 0 && send(session, slot, item_use::recall, now);
}

bool survival_guard::use_manual(bot_session& session, int slot, bot_time now)
{
	return !busy(now) && send(session, slot, item_use::manual, now);
}

bool survival_guard::send(bot_session& session, int slot, item_use::type use, bot_time now)
{
	const bot_character& character = session.character();
	if (!session.use_item(slot)) return false;
	m_pending = pending_use{slot, character.bag[static_cast<std::size_t>(slot)].item_id, use, character.items_used, character.uses_refused, character.recalls_refused, now};
	return true;
}

void survival_guard::follow(const bot_session& session, std::mt19937& random, bot_time now, const escape_settings& escape)
{
	const bot_character& character = session.character();
	const pending_use& use = *m_pending;
	const bool spent = character.items_used > use.used_before || character.bag[static_cast<std::size_t>(use.slot)].item_id != use.item_id;
	const bool refused = use_was_refused(character.uses_refused, use.refused_before, character.recalls_refused, use.restricted_before);
	const bool timed_out = reached(now, use.sent_ms + escape.use_answer_timeout_ms);
	if (!spent && !refused && !timed_out) return;
	if (spent)
	{
		switch (use.use)
		{
		case item_use::food:   ++m_used.food; break;
		case item_use::cure:   ++m_used.cures; break;
		case item_use::recall: ++m_used.recalls; break;
		case item_use::manual: ++m_used.manuals; break;
		default:               ++m_used.potions; break;
		}
	}
	else
	{
		// Kept or unanswered: the same use would be kept again (a max HP it misjudges, say), so that kind waits
		++m_used.refused;
		if (refused && use.use == item_use::recall) note_recall_lock(now, escape.recall_lock_ms);   // the server's lock is up: not before it could run out
		const int backoff_s = std::uniform_int_distribution<int>(escape.refusal_backoff_min_s, escape.refusal_backoff_max_s)(random);
		block(use.use, now + static_cast<bot_time>(backoff_s) * 1000);
		const auto line = std::format("{}: {} in slot {} {}; no {} for {} s ({} refused this session)", session.account(), item_use_name(use.use),
			use.slot, refused ? "kept by the server (it would do nothing now)" : "unanswered", item_use_name(use.use), backoff_s, m_used.refused);
		if (reached(now, m_next_refusal_log_ms))
		{
			m_next_refusal_log_ms = now + refusal_log_ms;
			hb::logger::log<hb::log_channel::brain>("{}", line);
		}
		else
		{
			hb::logger::debug<hb::log_channel::brain>("{}", line);
		}
	}
	m_pending.reset();
	m_next_use_ms = now + after_answer_ms + std::uniform_int_distribution<bot_time>(escape.after_use_min_ms, escape.after_use_max_ms)(random);
}

} // namespace hb::bot_host
