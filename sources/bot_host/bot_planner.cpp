// bot_planner.cpp: the brain's pure decisions. Notes: bot_planner.h.

#include "bot_planner.h"
#include "bot_character.h"
#include "bot_game_data.h"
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

namespace hb::bot_host
{

namespace calc = hb::shared::calc;
namespace item_ids = hb::shared::item;

constexpr std::array<int, 4> boss_configs{34, 38, 39, 48};   // dragon, gargoyle, centaur, abaddon
constexpr int stone_golem_config = 13;
constexpr int stone_golem_safe_level = 6;
constexpr int giant_ant_config = 3;
constexpr int giant_ant_safe_level = 4;               // HH-0654: low-level bots died to them and their poison
constexpr double prior_hit_chance = 0.6;          // the bot's swings that land, before it has learnt a monster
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

bool is_prey(const npc_info& npc)
{
	return npc.exp_max > 0 && npc.hp_max > 0 && std::find(boss_configs.begin(), boss_configs.end(), npc.id) == boss_configs.end();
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
	weapon_arm arm;
	arm.item_id = equipped_weapon(data, character);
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
	const double exp_mid = (npc.exp_min + npc.exp_max) / 2.0 * exp_multiplier(me.level);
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

bool attacker_overrides(give_up::type why)
{
	return why == give_up::lost || why == give_up::retreat || why == give_up::ending;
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

item_judgement judge_item(const game_data& data, const bot_character& character, int item_id, int count, double greed)
{
	const item_info* info = data.item(item_id);
	if (!info) return {keep_verdict::leave, "unknown item"};
	const long long weight = static_cast<long long>(info->weight) * std::max(count, 1);
	const long long limit = static_cast<long long>(character.max_load) * hb::shared::balance::weight_units_per_stone;
	if (limit > 0 && carried_weight(data, character) + weight > limit) return {keep_verdict::leave, "too heavy"};

	std::uint64_t held = 0;
	for (const item_slot& slot : character.bag)
	{
		if (slot.item_id == item_id) held += std::max<std::uint64_t>(slot.count, 1);
	}
	const bool joins_stack = info->stackable && held > 0;
	const int free_slots = static_cast<int>(character.bag.size()) - character.bag_used();
	if (!joins_stack && free_slots <= 0) return {keep_verdict::leave, "bag full"};
	if (item_id == item_ids::ItemId::Gold) return {keep_verdict::keep, "gold"};

	const int reserve = 8 - static_cast<int>(std::lround(std::clamp(greed, 0.0, 1.0) * 6.0));
	if (!joins_stack && free_slots <= reserve) return {keep_verdict::leave, "keeping bag room"};
	if (info->type == consumable_item_type) return held < consumable_stack ? item_judgement{keep_verdict::keep, "consumable"} : item_judgement{keep_verdict::leave, "enough of it"};

	// Gold per stone, against a bar greed lowers: a greedy bot carries cheap junk too
	const double stones = std::max(static_cast<double>(info->weight) / hb::shared::balance::weight_units_per_stone, 0.1);
	const double per_stone = info->sell_price / stones;
	const double bar = (1.0 - std::clamp(greed, 0.0, 1.0)) * 20.0;
	if (info->sell_price <= 0 || per_stone < bar) return {keep_verdict::leave, "not worth its weight"};
	return {keep_verdict::keep, "worth selling"};
}

const std::vector<std::string>& starter_maps()
{
	static const std::vector<std::string> maps{"default", "arefarm", "elvfarm"};
	return maps;
}

/// <summary>Whether a map's level range lets a character of this level in (maps rows; a map world.db lacks is let in).</summary>
static bool map_admits(const game_data& data, const std::string& map, int level)
{
	const map_info* info = data.world().find_map(map);
	if (!info) return true;
	if (info->level_limit > 0 && level < info->level_limit) return false;
	return info->upper_level_limit <= 0 || level <= info->upper_level_limit;
}

/// <summary>Whether a monster is too strong to go near: two hits at its maximum kill the bot, or the stone golem and giant ant overrides.</summary>
static bool dangerous(const npc_info& npc, int level, int max_hp)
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
		if (!npc || !dangerous(*npc, level, max_hp)) continue;
		zones.push_back({spot.map, spot.x - danger_margin, spot.y - danger_margin, spot.x + spot.width - 1 + danger_margin,
			spot.y + spot.height - 1 + danger_margin, spot.npc_config_id});
	}
	return zones;
}

bool in_danger(const std::vector<danger_zone>& zones, std::string_view map, tile_pos tile)
{
	return std::any_of(zones.begin(), zones.end(), [&](const danger_zone& zone) { return zone.contains(map, tile); });
}

std::vector<hunting_spot> hunting_spots(const game_data& data, const std::vector<std::string>& maps, int level, int max_hp)
{
	const std::vector<danger_zone> zones = danger_zones(data, maps, level, max_hp);
	std::vector<hunting_spot> spots;
	for (const spot_generator& spot : data.spot_generators())
	{
		if (std::find(maps.begin(), maps.end(), spot.map) == maps.end() || !map_admits(data, spot.map, level)) continue;
		const npc_info* npc = data.npc(spot.npc_config_id);
		if (!npc || !is_prey(*npc) || dangerous(*npc, level, max_hp) || spot.width <= 0 || spot.height <= 0 || spot.max_mobs <= 0) continue;
		if (std::any_of(zones.begin(), zones.end(), [&spot](const danger_zone& zone) { return zone.overlaps(spot.map, spot.x, spot.y, spot.width, spot.height); }))
		{
			continue;
		}
		const double hp_mid = std::max((npc->hp_min + npc->hp_max) / 2.0, 1.0);
		const double exp_mid = (npc->exp_min + npc->exp_max) / 2.0;
		spots.push_back({spot.map, spot.x, spot.y, spot.width, spot.height, spot.npc_config_id, spot.max_mobs, spot.max_mobs * exp_mid / hp_mid});
	}
	return spots;
}

std::vector<std::optional<int>> spot_doors(const world_data& world, std::string_view from, const std::vector<hunting_spot>& spots, int level)
{
	std::vector<std::optional<int>> doors;
	doors.reserve(spots.size());
	for (const hunting_spot& spot : spots)
	{
		const auto route = find_map_route(world, from, spot.map, level);
		doors.push_back(route ? std::optional<int>(static_cast<int>(route->size())) : std::nullopt);
	}
	return doors;
}

std::optional<std::size_t> choose_spot(const std::vector<hunting_spot>& spots, const std::vector<std::optional<int>>& doors,
	std::string_view current_map, std::string_view home_farm, double curiosity, std::mt19937& random, const std::vector<double>& factors)
{
	constexpr double current_map_bonus = 1.5;   // a player hunts where they stand before travelling
	constexpr double home_farm_bonus = 1.25;
	const double spread = std::clamp(curiosity, 0.0, 1.0) / 2.0;
	std::uniform_real_distribution<double> stretch(1.0 - spread, 1.0 + spread);
	std::optional<std::size_t> best;
	double best_score = 0.0;
	for (std::size_t i = 0; i < spots.size() && i < doors.size(); ++i)
	{
		if (!doors[i]) continue;
		double score = spots[i].value / (1.0 + *doors[i] * 0.5);
		if (spots[i].map == current_map) score *= current_map_bonus;
		if (!home_farm.empty() && spots[i].map == home_farm) score *= home_farm_bonus;
		if (i < factors.size()) score *= factors[i];
		score *= stretch(random);
		if (!best || score > best_score)
		{
			best = i;
			best_score = score;
		}
	}
	return best;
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

std::vector<std::string> maps_for_side(const world_data& world, const std::vector<std::string>& maps, std::string_view location)
{
	std::string_view enemy;
	if (location.starts_with("are")) enemy = "elvine";
	else if (location.starts_with("elv")) enemy = "aresden";
	std::vector<std::string> allowed;
	for (const std::string& map : maps)
	{
		const map_info* row = world.find_map(map);
		if (enemy.empty() || !row || row->location != enemy) allowed.push_back(map);
	}
	return allowed;
}

} // namespace hb::bot_host
