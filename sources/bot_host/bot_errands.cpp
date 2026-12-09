// bot_errands.cpp: town errands' pure decisions. Notes: bot_errands.h.

#include "bot_errands.h"
#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_magic.h"
#include "bot_planner.h"
#include "bot_spots.h"
#include "game/balance_constants.h"
#include "item/item_attributes.h"
#include "item/item_enums.h"
#include "shared_calculations.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <random>

namespace hb::bot_host
{

namespace calc = hb::shared::calc;
namespace item_ids = hb::shared::item;
using item_ids::EquipPos;
using item_ids::ItemEffectType;

/// <summary>The items row's place.</summary>
static EquipPos position_of(const item_info& info)
{
	return static_cast<EquipPos>(info.equip_pos);
}

/// <summary>Whether an items row is a weapon a bot swings: right hand or two hands, an attack effect, no bow.</summary>
static bool is_melee_weapon(const item_info& info)
{
	const EquipPos pos = position_of(info);
	return (pos == EquipPos::RightHand || pos == EquipPos::TwoHand) && info.weapon_class != item_ids::weapon_class::bow
		&& static_cast<ItemEffectType>(info.effect_type) == ItemEffectType::Attack;
}

/// <summary>Whether the item in a slot wears and is worn out.</summary>
static bool broken(const item_info& info, const item_slot& slot)
{
	return info.durability > 0 && slot.durability <= 0;
}

/// <summary>A value rounded to a whole count, never below 0.</summary>
static int whole(double value)
{
	return std::max(0, static_cast<int>(std::lround(value)));
}

std::vector<std::string> errand_buildings(std::string_view town, std::string_view kind)
{
	const std::string_view number = town == "aresden" ? "1" : town == "elvine" ? "2" : "";
	if (number.empty()) return {};
	return {std::format("{}_{}", kind, number), std::format("{}_{}f", kind, number)};
}

int buy_price(int sell_price, int charisma)
{
	const int cost = sell_price;
	const int ratio = (charisma - 10) / 4;   // C++ truncation, as the server's int division
	int discount = static_cast<int>(static_cast<double>(cost) * (static_cast<double>(ratio) / 100.0));
	if (discount >= cost / 2) discount = cost / 2 - 1;
	discount = std::max(discount, 0);
	return cost - discount;
}

int sale_price(const item_info& info, const item_slot& slot, bool traveller)
{
	if (info.id == item_ids::ItemId::Gold || info.sell_price <= 0 || broken(info, slot)) return 0;
	const bool wears = info.durability > 0;
	const double wear = wears ? static_cast<double>(slot.durability) / info.durability : 1.0;
	const std::int64_t unit = wears ? static_cast<std::int64_t>(wear * 0.5 * info.sell_price) : info.sell_price / 2;
	std::int64_t price = unit * static_cast<std::int64_t>(std::max<std::uint64_t>(slot.count, 1));
	if (traveller) price /= 2;
	return static_cast<int>(std::clamp<std::int64_t>(price, 1, 1000000));
}

int repair_price(const item_info& info, int durability)
{
	if (info.durability <= 0) return -1;
	if (durability <= 0) return info.sell_price / 2;
	const double left = static_cast<double>(durability) / info.durability * 0.5 * info.sell_price;
	return std::max(0, static_cast<int>(static_cast<double>(info.sell_price / 2) - left));
}

bool can_wear(const item_info& info, const bot_character& character)
{
	if (info.type != item_ids::item_type::equipment || info.level_requirement > character.level) return false;
	if (info.gender_requirement != 0 && info.gender_requirement != character.gender) return false;
	const int strength = (info.weight + hb::shared::balance::weight_units_per_stone - 1) / hb::shared::balance::weight_units_per_stone;
	if (strength > character.stats.str) return false;
	const EquipPos pos = position_of(info);
	if (pos != EquipPos::Body && pos != EquipPos::Boots && pos != EquipPos::Arms && pos != EquipPos::Head) return true;
	if (info.effect_values.size() < 5) return true;
	const int need = info.effect_values[4];
	switch (info.effect_values[3])
	{
	case 10: return character.stats.str >= need;
	case 11: return character.stats.dex >= need;
	case 12: return character.stats.vit >= need;
	case 13: return character.stats.intel >= need;
	case 14: return character.stats.mag >= need;
	case 15: return character.stats.chr >= need;
	default: return true;
	}
}

double weapon_rate(const item_info* info, int str)
{
	if (!info)
	{
		return fist_damage(str) * 1000.0 / calc::swing_time(0);
	}
	return average_effect(*info) * 1000.0 / calc::swing_time(calc::attack_delay(info->swing_speed, str, 0));
}

int supply_targets::of(item_use::type use) const
{
	switch (use)
	{
	case item_use::health:  return health;
	case item_use::mana:    return mana;
	case item_use::stamina:
	case item_use::cure:    return revitalizing;
	case item_use::food:    return food;
	case item_use::recall:  return recall;
	case item_use::manual:  return 0;
	}
	return 0;
}

int supply_targets::keep_of(item_use::type use) const
{
	return use == item_use::recall ? std::max(recall, recall_keep) : of(use);
}

supply_targets supply_targets_for(const errand_settings& settings, build_kind build, double caution, int level, bool road_potions, double hunt_danger,
	int danger_cap)
{
	const double c = std::clamp(caution, 0.0, 1.0);
	supply_targets targets;
	targets.health = whole(settings.health_base + settings.health_per_caution * c);
	targets.mana = build == build_kind::mage ? whole(settings.mana_base + settings.mana_per_caution * c) : 0;
	targets.revitalizing = whole(settings.revitalizing_base + settings.revitalizing_per_caution * c) + (road_potions ? settings.road_potion_extra : 0);
	targets.food = whole(settings.food_base + settings.food_per_caution * c);
	targets.recall = c >= settings.recall_min_caution || level >= settings.recall_min_level ? settings.recall_count : 0;
	if (hunt_danger >= settings.recall_danger_min && hunt_danger > 0.0)
	{
		const double danger = std::clamp(hunt_danger, 0.0, 1.0);
		const int wanted = settings.recall_danger_base + whole(settings.recall_per_danger * danger + settings.recall_per_caution * c)
			+ std::max(level, 0) / std::max(settings.recall_level_step, 1);
		const int uncapped = std::min(wanted, settings.recall_danger_max);
		const int by_danger = std::min(uncapped, danger_cap);
		targets.recall_keep = std::max(targets.recall, uncapped);
		if (by_danger > targets.recall)
		{
			targets.recall = by_danger;
			targets.recall_by_danger = true;
		}
	}
	targets.recall_keep = std::max(targets.recall_keep, targets.recall);
	return targets;
}

double hunt_recall_danger(const errand_settings& settings, const game_data& data, const hunting_spot& spot, double danger_share, double death_factor,
	double pooled_danger)
{
	double total = 0.0;
	double casting = 0.0;
	for (const mix_entry& entry : spot.mix)
	{
		const npc_info* npc = data.npc(entry.npc_config_id);
		if (!npc || entry.weight <= 0.0) continue;
		total += entry.weight;
		if (npc->magic_level > 0 || npc->attack_range >= settings.recall_ranged_range) casting += entry.weight;
	}
	const double caster_share = total > 0.0 ? casting / total : 0.0;
	const double deaths = 1.0 - std::clamp(death_factor, 0.0, 1.0) * std::clamp(pooled_danger, 0.0, 1.0);
	return std::clamp(std::max({caster_share, danger_share, deaths}), 0.0, 1.0);
}

/// <summary>The cheapest item of a use in the general shop's world.db stock at this CHR; nullptr when it sells none.</summary>
static const item_info* cheapest_supply(const game_data& data, const bot_character& character, item_use::type use)
{
	const item_info* cheapest = nullptr;
	for (const shop_entry& entry : data.shop_of_npc(errand_keeper::shop))
	{
		const item_info* info = data.item(entry.item_id);
		if (!info || entry.made_plus != 0 || !serves(*info, use)) continue;
		if (!cheapest || buy_price(info->sell_price, character.stats.chr) < buy_price(cheapest->sell_price, character.stats.chr)) cheapest = info;
	}
	return cheapest;
}

int cheapest_price(const game_data& data, const bot_character& character, item_use::type use)
{
	const item_info* info = cheapest_supply(data, character, use);
	return info ? buy_price(info->sell_price, character.stats.chr) : 0;
}

supply_targets errand_targets(const errand_settings& settings, const game_data& data, const bot_character& character, build_kind build,
	double caution, bool road_potions, double hunt_danger)
{
	// The scrolls it buys for danger cost at most recall_gold_share of its gold, carried and banked; with no price there are none (the
	// uncapped target still decides what it keeps)
	int danger_cap = std::numeric_limits<int>::max();
	if (hunt_danger >= settings.recall_danger_min)
	{
		const int price = cheapest_price(data, character, item_use::recall);
		const auto gold = static_cast<double>(character.gold() + bank_gold(character));
		danger_cap = price > 0 ? static_cast<int>(std::min(settings.recall_gold_share * gold / price, static_cast<double>(settings.recall_danger_max))) : 0;
	}
	supply_targets targets = supply_targets_for(settings, build, caution, character.level, road_potions, hunt_danger, danger_cap);
	const int deficit = character.hunger < 0 ? 0 : settings.food_hunger_target - character.hunger;
	const item_info* food = deficit > 0 ? cheapest_supply(data, character, item_use::food) : nullptr;
	const double effect = food ? average_effect(*food) : 0.0;
	if (effect > 0.0) targets.food += static_cast<int>(std::ceil(deficit / effect));
	return targets;
}

std::vector<purchase> plan_supplies(const game_data& data, const bot_character& character, const supply_targets& targets,
	const std::vector<int>& stock, const supply_limits& limits)
{
	std::vector<purchase> plan;
	std::int64_t spent = 0;
	int used = 0;
	const auto fill = [&](item_use::type use, int target, std::int64_t money, int room)
	{
		int planned = 0;
		for (const purchase& p : plan)
		{
			if (p.use == use) planned += p.quantity;
		}
		const int wanted = target - count_for(data, character, use) - planned;
		const std::int64_t budget = money - spent;
		const int slots = room - used;
		if (wanted <= 0 || slots <= 0 || budget <= 0) return;
		const item_info* cheapest = nullptr;
		const item_info* biggest = nullptr;
		for (const int id : stock)
		{
			const item_info* info = data.item(id);
			if (!info || !serves(*info, use)) continue;
			const int price = buy_price(info->sell_price, character.stats.chr);
			if (price <= 0 || price > budget) continue;
			if (!cheapest || price < buy_price(cheapest->sell_price, character.stats.chr)) cheapest = info;
			if (!biggest || average_effect(*info) > average_effect(*biggest)) biggest = info;
		}
		const item_info* pick = slots < wanted && biggest ? biggest : cheapest;
		if (!pick) return;
		const int price = buy_price(pick->sell_price, character.stats.chr);
		const int quantity = static_cast<int>(std::min<std::int64_t>({wanted, slots, budget / price}));
		if (quantity <= 0) return;
		const auto same = std::find_if(plan.begin(), plan.end(), [&](const purchase& p) { return p.item_id == pick->id; });
		if (same != plan.end()) same->quantity += quantity;
		else plan.push_back({pick->id, quantity, price, use});
		spent += static_cast<std::int64_t>(quantity) * price;
		used += quantity;
	};
	constexpr std::array<item_use::type, 5> order{item_use::health, item_use::food, item_use::stamina, item_use::mana, item_use::recall};
	// One of each kind it lacks first, with all it has (a poor or laden bot still eats), then each kind up to its target within the keeps
	for (const item_use::type use : order) fill(use, std::min(targets.of(use), 1), limits.budget, limits.free_slots);
	for (const item_use::type use : order) fill(use, targets.of(use), limits.budget - limits.keep_gold, limits.free_slots - limits.keep_slots);
	return plan;
}

std::vector<item_use::type> forget_supplies(std::vector<purchase>& plan, const wits& mind, std::mt19937& random)
{
	std::vector<item_use::type> kinds;
	for (const purchase& line : plan)
	{
		if (line.use && *line.use != item_use::food && *line.use != item_use::health && std::find(kinds.begin(), kinds.end(), *line.use) == kinds.end()) kinds.push_back(*line.use);
	}
	std::vector<item_use::type> forgotten;
	if (kinds.empty()) return forgotten;
	const int count = mind.count(random, static_cast<int>(kinds.size()));
	for (int i = 0; i < count && !kinds.empty(); ++i)
	{
		const auto at = kinds.begin() + static_cast<std::ptrdiff_t>(std::uniform_int_distribution<std::size_t>(0, kinds.size() - 1)(random));
		const item_use::type kind = *at;
		kinds.erase(at);
		std::erase_if(plan, [kind](const purchase& line) { return line.use == kind; });
		forgotten.push_back(kind);
	}
	return forgotten;
}

int short_health(std::vector<purchase>& plan, double share)
{
	const double cut = std::clamp(share, 0.0, 1.0);
	int dropped = 0;
	for (purchase& line : plan)
	{
		if (line.use != item_use::health || line.quantity <= 1) continue;
		const int fewer = std::min(static_cast<int>(line.quantity * cut), line.quantity - 1);
		line.quantity -= fewer;
		dropped += fewer;
	}
	return dropped;
}

bool worn_on(const game_data& data, const bot_character& character, EquipPos place)
{
	for (const item_slot& slot : character.bag)
	{
		if (slot.empty() || !slot.equipped) continue;
		const item_info* info = data.item(slot.item_id);
		if (!info) continue;
		const EquipPos pos = position_of(*info);
		if (pos == place) return true;
		if (pos == EquipPos::FullBody && (place == EquipPos::Body || place == EquipPos::Arms || place == EquipPos::Leggings)) return true;
		if (pos == EquipPos::TwoHand && (place == EquipPos::RightHand || place == EquipPos::LeftHand)) return true;
	}
	return false;
}

/// <summary>The best broken weapon's slot (by rate) when nothing is wielded; -1 otherwise.</summary>
static int broken_main_weapon(const game_data& data, const bot_character& character)
{
	if (equipped_weapon(data, character) != 0) return -1;
	int best = -1;
	double best_rate = 0.0;
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		const item_info* info = slot.empty() ? nullptr : data.item(slot.item_id);
		if (!info || !is_melee_weapon(*info) || !broken(*info, slot) || !knows_weapon_skill(character, *info)) continue;
		const double rate = weapon_rate(info, character.stats.str);
		if (best < 0 || rate > best_rate)
		{
			best = static_cast<int>(i);
			best_rate = rate;
		}
	}
	return best;
}

int repair_target(const game_data& data, const bot_character& character, double share)
{
	if (const int broken_slot = broken_main_weapon(data, character); broken_slot >= 0) return broken_slot;
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		const item_info* info = slot.empty() || !slot.equipped ? nullptr : data.item(slot.item_id);
		if (!info || !is_melee_weapon(*info) || info->durability <= 0) continue;
		if (static_cast<double>(slot.durability) < share * info->durability) return static_cast<int>(i);
	}
	return -1;
}

bool past_urgent_wear(const game_data& data, const item_slot& slot, const errand_settings& settings)
{
	const item_info* info = slot.empty() ? nullptr : data.item(slot.item_id);
	if (!info || info->durability <= 0) return false;
	return broken(*info, slot) || static_cast<double>(slot.durability) < settings.repair_urgent_share * info->durability;
}

bool can_afford_repair(std::int64_t gold, int price, std::int64_t supplies, bool keeps_supplies)
{
	return price >= 0 && gold - (keeps_supplies ? supplies : 0) >= price;
}

int spare_repair_target(const game_data& data, const bot_character& character, const std::vector<int>& skip)
{
	const int main = broken_main_weapon(data, character);
	const double wielded_rate = weapon_rate(data.item(equipped_weapon(data, character)), character.stats.str);
	int best = -1;
	double best_rate = wielded_rate;
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		const int index = static_cast<int>(i);
		const item_info* info = slot.empty() || slot.equipped ? nullptr : data.item(slot.item_id);
		if (!info || index == main || std::find(skip.begin(), skip.end(), index) != skip.end()) continue;
		if (!is_melee_weapon(*info) || !broken(*info, slot) || !knows_weapon_skill(character, *info) || !can_wear(*info, character)) continue;
		const double rate = weapon_rate(info, character.stats.str);
		if (rate > best_rate)
		{
			best = index;
			best_rate = rate;
		}
	}
	return best;
}

double current_weapon_rate(const game_data& data, const bot_character& character, const std::vector<int>& refused)
{
	const int str = character.stats.str;
	if (const item_info* wielded = data.item(equipped_weapon(data, character))) return weapon_rate(wielded, str);
	int slot = broken_main_weapon(data, character);
	if (slot < 0) slot = usable_weapon_slot(data, character, refused);
	if (slot >= 0) return weapon_rate(data.item(character.bag[static_cast<std::size_t>(slot)].item_id), str);
	return weapon_rate(nullptr, str);
}

bool is_special_item(const loot_settings& rules, const item_info& info)
{
	return std::find(rules.special_items.begin(), rules.special_items.end(), info.name) != rules.special_items.end();
}

/// <summary>One attribute's weight: the loot key, the server's multiplier for its value, whether only melee uses it, whether its value counts
/// (Agile has none: it counts as 1), and whether it is flat damage (Sharp, Ancient: counted as the share of the weapon's average damage it adds).</summary>
struct attribute_weight
{
	double loot_settings::* weight = nullptr;
	int multiplier = 0;
	bool melee = false;
	bool valueless = false;
	bool caster_only = false;
	bool flat_damage = false;
};

/// <summary>The Special prefix's multiplier (attribute_prefix_types): value x 3 percent of cast chance (magic_manager.cpp player_magic_cast_chance).</summary>
constexpr int special_cast_multiplier = 3;
/// <summary>Skills 0..2 are mining, fishing and farming (2.20 skill ids): a hand item of one of these, or of none, is a tool, not a weapon.</summary>
constexpr int tool_skill_limit = 3;

/// <summary>The secondary attributes by id (attribute_secondary_types; multipliers as seeded there and applied in item_manager.cpp).</summary>
static constexpr std::array<attribute_weight, 13> secondary_weights{{
	{},
	{&loot_settings::poison_resistance_weight, 7},
	{&loot_settings::hit_prob_weight, 7, true},
	{&loot_settings::defense_ratio_weight, 7},
	{&loot_settings::hp_recovery_weight, 7},
	{&loot_settings::sp_recovery_weight, 7},
	{&loot_settings::mp_recovery_weight, 7},
	{&loot_settings::magic_resistance_weight, 7},
	{&loot_settings::physical_absorb_weight, 3},
	{&loot_settings::magic_absorb_weight, 3},
	{&loot_settings::combo_damage_weight, 1, true},
	{&loot_settings::exp_bonus_weight, 10},
	{&loot_settings::gold_bonus_weight, 10},
}};

/// <summary>The prefix attributes by id (attribute_prefix_types). Righteous and the reserved id carry nothing a bot uses; Special counts
/// in cast_gear_worth, not here.</summary>
static constexpr std::array<attribute_weight, 13> prefix_weights{{
	{},
	{&loot_settings::critical_weight, 1, true},
	{&loot_settings::poisoning_weight, 5, true},
	{},
	{},
	{&loot_settings::agile_weight, 1, true, true},
	{&loot_settings::light_weight, 4},
	{&loot_settings::sharp_weight, 1, true, false, false, true},
	{&loot_settings::strong_weight, 7},
	{&loot_settings::ancient_weight, 1, true, false, false, true},
	{},
	{&loot_settings::mana_converting_weight, 1, false, false, true},
	{&loot_settings::crit_chance_weight, 1, true},
}};

double attribute_bonus(const item_slot& slot, const loot_settings& rules, bool caster, const item_info* info)
{
	const double base_damage = info ? average_effect(*info) : 0.0;
	const auto worth = [&](const std::array<attribute_weight, 13>& table, int type, int value)
	{
		if (type <= 0 || type >= static_cast<int>(table.size())) return 0.0;
		const attribute_weight& entry = table[static_cast<std::size_t>(type)];
		if (!entry.weight || (caster && entry.melee) || (!caster && entry.caster_only)) return 0.0;
		const double effect = entry.valueless ? 1.0 : static_cast<double>(std::max(value, 0) * entry.multiplier);
		if (entry.flat_damage) return base_damage > 0.0 ? rules.*entry.weight * effect / base_damage : 0.0;
		return rules.*entry.weight * effect;
	};
	return worth(prefix_weights, slot.prefix_type, slot.prefix_value) + worth(secondary_weights, slot.secondary_type, slot.secondary_value);
}

double cast_gear_worth(const item_info& info, const item_slot& slot, const loot_settings& rules)
{
	const double value = casting_value(info);
	if (value <= 0.0 || slot.prefix_type != static_cast<int>(item_ids::AttributePrefixType::Special)) return value;
	return value + rules.special_weight * std::max(slot.prefix_value, 0) * special_cast_multiplier;
}

bool keeps_rare(const loot_settings& rules, const item_info& info)
{
	const EquipPos pos = position_of(info);
	const bool hand = pos == EquipPos::RightHand || pos == EquipPos::TwoHand;
	if (hand && info.related_skill < tool_skill_limit) return false;   // a pick axe or a hoe
	const bool armour = static_cast<ItemEffectType>(info.effect_type) == ItemEffectType::Defense && pos != EquipPos::None;
	return info.sell_price >= (armour ? rules.keep_rare_armour_min_price : rules.keep_rare_min_price);
}

/// <summary>The wielded weapon's slot, null for bare hands.</summary>
static const item_slot* wielded_slot(const game_data& data, const bot_character& character)
{
	for (const item_slot& slot : character.bag)
	{
		if (slot.empty() || !slot.equipped) continue;
		const item_info* info = data.item(slot.item_id);
		if (info && (position_of(*info) == EquipPos::RightHand || position_of(*info) == EquipPos::TwoHand)) return &slot;
	}
	return nullptr;
}

/// <summary>The equipped items on a place: what they are and whether one is not armour (a wand or a staff in a hand).</summary>
struct worn_place
{
	double defence = 0.0;  // the best worth worn on the place itself: its defence times (1 + its attribute bonus)
	bool any = false;      // something is worn there
	bool not_armour = false;
	bool covered = false;  // a full-body robe covers it
};

static worn_place worn_at(const game_data& data, const bot_character& character, EquipPos place, const loot_settings& rules, bool caster)
{
	worn_place worn;
	for (const item_slot& slot : character.bag)
	{
		if (slot.empty() || !slot.equipped) continue;
		const item_info* info = data.item(slot.item_id);
		if (!info) continue;
		const EquipPos pos = position_of(*info);
		if (pos == EquipPos::FullBody && (place == EquipPos::Body || place == EquipPos::Arms || place == EquipPos::Leggings)) worn.covered = true;
		if (pos != place) continue;
		worn.any = true;
		if (static_cast<ItemEffectType>(info->effect_type) != ItemEffectType::Defense || info->effect_values.empty()) worn.not_armour = true;
		else worn.defence = std::max(worn.defence, info->effect_values[0] * (1.0 + attribute_bonus(slot, rules, caster, info)));
	}
	return worn;
}

bool is_gear_upgrade(const game_data& data, const bot_character& character, const item_info& info, const std::vector<int>& refused,
	const loot_settings& rules, bool caster, const item_slot* candidate)
{
	if (!rules.equip_upgrades || !can_wear(info, character)) return false;
	const double bonus = candidate ? attribute_bonus(*candidate, rules, caster, &info) : 0.0;
	for (const int slot : refused)
	{
		if (slot >= 0 && slot < static_cast<int>(character.bag.size()) && character.bag[static_cast<std::size_t>(slot)].item_id == info.id) return false;
	}
	const EquipPos pos = position_of(info);
	const worn_place shield = worn_at(data, character, EquipPos::LeftHand, rules, caster);
	if (is_melee_weapon(info))
	{
		if (caster || !knows_weapon_skill(character, info)) return false;
		if (pos == EquipPos::TwoHand && shield.any) return false;   // it would take the shield off
		const item_info* wielded = data.item(equipped_weapon(data, character));
		if (wielded)
		{
			const auto skill_of = [&character](const item_info& weapon)
			{
				return weapon.related_skill >= 0 && weapon.related_skill < static_cast<int>(character.skill_mastery.size())
					? static_cast<double>(character.skill_mastery[static_cast<std::size_t>(weapon.related_skill)]) : 0.0;
			};
			if (skill_of(info) < rules.upgrade_min_skill_share * skill_of(*wielded)) return false;
		}
		const item_slot* held = wielded_slot(data, character);
		// The fallback bag weapon current_weapon_rate may use when nothing is wielded has no attribute bonus counted (held is null then)
		const double held_worth = current_weapon_rate(data, character, {}) * (1.0 + (held ? attribute_bonus(*held, rules, false, data.item(held->item_id)) : 0.0));
		return weapon_rate(&info, character.stats.str) * (1.0 + bonus) > held_worth * rules.weapon_margin;
	}
	if (static_cast<ItemEffectType>(info.effect_type) != ItemEffectType::Defense || info.effect_values.empty() || info.effect_values[0] <= 0) return false;
	const bool place = pos == EquipPos::Body || pos == EquipPos::Leggings || pos == EquipPos::Boots || pos == EquipPos::Arms
		|| pos == EquipPos::Head || (pos == EquipPos::LeftHand && !caster);
	if (!place) return false;
	if (pos == EquipPos::LeftHand)
	{
		const item_info* wielded = data.item(equipped_weapon(data, character));
		if (wielded && position_of(*wielded) == EquipPos::TwoHand) return false;
	}
	const worn_place worn = worn_at(data, character, pos, rules, caster);
	if (worn.covered || worn.not_armour) return false;
	return !worn.any || info.effect_values[0] * (1.0 + bonus) > worn.defence * rules.armour_margin;
}

int gear_upgrade_slot(const game_data& data, const bot_character& character, const std::vector<int>& refused, const loot_settings& rules, bool caster)
{
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		if (slot.empty() || slot.equipped || std::find(refused.begin(), refused.end(), static_cast<int>(i)) != refused.end()) continue;
		const item_info* info = data.item(slot.item_id);
		if (!info || broken(*info, slot)) continue;
		if (is_gear_upgrade(data, character, *info, refused, rules, caster, &slot)) return static_cast<int>(i);
	}
	return -1;
}

std::vector<std::pair<int, int>> world_stock(const game_data& data, int npc_config_id)
{
	std::vector<std::pair<int, int>> stock;
	for (const shop_entry& entry : data.shop_of_npc(npc_config_id)) stock.emplace_back(entry.item_id, entry.made_plus);
	return stock;
}

/// <summary>Whether a broken item is worth its repair (half its price, HH-0770): a rare attributed one (keeps_rare), a weapon that would beat
/// the wielded one's rate (spare_repair_target's rule), armour it would wear (is_gear_upgrade, or a bare place it can wear it on). A repair
/// to sell nets nothing (it sells for half its price), so anything else is dropped.</summary>
static bool broken_worth_repair(const errand_settings& settings, const game_data& data, const bot_character& character, const item_info& info,
	const item_slot& slot, const std::vector<int>& refused, bool caster, double wielded_rate)
{
	if ((slot.prefix_type != 0 || slot.secondary_type != 0) && keeps_rare(settings.loot, info)) return true;
	if (is_melee_weapon(info))
	{
		const double worth = weapon_rate(&info, character.stats.str) * (1.0 + attribute_bonus(slot, settings.loot, caster, &info));
		return knows_weapon_skill(character, info) && can_wear(info, character) && worth > wielded_rate;
	}
	if (is_gear_upgrade(data, character, info, refused, settings.loot, caster, &slot)) return true;
	const EquipPos pos = position_of(info);
	return static_cast<ItemEffectType>(info.effect_type) == ItemEffectType::Defense && pos != EquipPos::None && can_wear(info, character)
		&& !worn_on(data, character, pos);
}

int gear_repair_target(const errand_settings& settings, const game_data& data, const bot_character& character, const std::vector<int>& refused,
	bool caster, const std::vector<int>& skip)
{
	const double wielded_rate = weapon_rate(data.item(equipped_weapon(data, character)), character.stats.str);
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		const item_info* info = slot.empty() || slot.equipped ? nullptr : data.item(slot.item_id);
		if (!info || !broken(*info, slot) || std::find(skip.begin(), skip.end(), static_cast<int>(i)) != skip.end()) continue;
		if (broken_worth_repair(settings, data, character, *info, slot, refused, caster, wielded_rate)) return static_cast<int>(i);
	}
	return -1;
}

std::int64_t gear_repair_cost(const errand_settings& settings, const game_data& data, const bot_character& character, const std::vector<int>& refused,
	bool caster)
{
	std::int64_t cost = 0;
	std::vector<int> counted;
	if (const int main_weapon = broken_main_weapon(data, character); main_weapon >= 0) counted.push_back(main_weapon);   // the plan's repair_cost
	for (int slot = gear_repair_target(settings, data, character, refused, caster, counted); slot >= 0;
		slot = gear_repair_target(settings, data, character, refused, caster, counted))
	{
		counted.push_back(slot);
		const item_slot& item = character.bag[static_cast<std::size_t>(slot)];
		if (const item_info* info = data.item(item.item_id)) cost += std::max(0, repair_price(*info, item.durability));
	}
	return cost;
}

std::vector<item_slot> drops_refused(const bot_character& character, const std::vector<std::pair<int, item_slot>>& dropped)
{
	std::vector<item_slot> refused;
	for (const auto& [slot, item] : dropped)
	{
		if (slot >= 0 && slot < static_cast<int>(character.bag.size()) && same_item(character.bag[static_cast<std::size_t>(slot)], item)) refused.push_back(item);
	}
	return refused;
}

int withdraw_room(const errand_settings& settings, const bot_character& character, int asked)
{
	const int free_slots = static_cast<int>(character.bag.size()) - character.bag_used();
	return std::max(0, std::min(settings.max_withdraw_items - asked, free_slots - settings.withdraw_free_slots));
}

std::vector<bag_entry> judge_bag(const errand_settings& settings, const game_data& data, const bot_character& character,
	const supply_targets& targets, const std::vector<int>& refused, bool caster)
{
	std::vector<bag_entry> verdicts;
	const item_info* wielded = data.item(equipped_weapon(data, character));
	const double wielded_rate = weapon_rate(wielded, character.stats.str);
	const int best_spare = usable_weapon_slot(data, character, refused);
	const int to_repair = broken_main_weapon(data, character);
	// A caster's best cast gear in the bag, when it beats what it holds (best_cast_gear prefers the worn one on a tie)
	const int gear = caster ? best_cast_gear(data, character, refused, &settings.loot) : -1;
	const int cast_gear = gear >= 0 && !character.bag[static_cast<std::size_t>(gear)].equipped ? gear : -1;
	std::array<int, item_use::manual + 1> supplies{};
	std::vector<int> upgrades_kept;
	const bool bank_room = can_bank(settings, character);
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		if (slot.empty() || slot.item_id == item_ids::ItemId::Gold) continue;
		const int index = static_cast<int>(i);
		const item_info* info = data.item(slot.item_id);
		const auto verdict = [&](bag_verdict v, std::string_view why) { verdicts.push_back({index, v, why}); };
		if (slot.equipped) { verdict(bag_verdict::keep, "worn"); continue; }
		if (!info) { verdict(bag_verdict::keep, "unknown item"); continue; }
		if (index == cast_gear) { verdict(bag_verdict::keep, "cast gear to hold"); continue; }
		if (index == to_repair) { verdict(bag_verdict::keep, "weapon to repair"); continue; }
		if (is_special_item(settings.loot, *info)) { verdict(bag_verdict::bank, "special item"); continue; }
		const bool gear = info->type == item_ids::item_type::equipment;
		if (gear && info->sell_price <= 0) { verdict(bag_verdict::keep, "cannot be sold"); continue; }
		// HH-0770: broken gear cannot be sold; it is repaired when worth it, else dropped (it stuck in the bag before), unless the server
		// already refused its drop
		if (gear && broken(*info, slot))
		{
			if (broken_worth_repair(settings, data, character, *info, slot, refused, caster, wielded_rate)) verdict(bag_verdict::keep, "broken: to repair");
			else if (remembered(character.undroppable, slot)) verdict(bag_verdict::keep, "broken: the server refused its drop");
			else verdict(bag_verdict::drop, "broken: not worth its repair");
			continue;
		}
		if (slot.prefix_type != 0 || slot.secondary_type != 0)
		{
			// HH-0764, d-202 (HH-0770): attributed gear that beats what it wears is kept; else the rare is banked (sold while the bank is full)
			// and the early one sold
			if (is_gear_upgrade(data, character, *info, refused, settings.loot, caster, &slot))
			{
				upgrades_kept.push_back(info->id);   // a plain copy of it is loot
				verdict(bag_verdict::keep, "attributed gear that beats what it wears");
			}
			else if (!keeps_rare(settings.loot, *info)) verdict(bag_verdict::sell, "early attributed (d-202)");
			else if (bank_room) verdict(bag_verdict::bank, "rare attributed (d-202)");
			else verdict(bag_verdict::sell, "rare attributed, the bank is full");
			continue;
		}

		std::optional<item_use::type> use;
		for (const item_use::type u : {item_use::health, item_use::mana, item_use::stamina, item_use::food, item_use::recall})
		{
			if (serves(*info, u)) use = u;
		}
		if (use)
		{
			supplies[*use] += static_cast<int>(std::max<std::uint64_t>(slot.count, 1));
			const int keep = std::max(1, whole(targets.keep_of(*use) * settings.keep_supplies_factor));
			verdict(supplies[*use] <= keep || info->sell_price <= 0 ? bag_verdict::keep : bag_verdict::sell,
				supplies[*use] <= keep ? "supplies" : "surplus supplies");
			continue;
		}
		if (serves(*info, item_use::manual))
		{
			// A weapon skill at 0 whose weapon it carries: read it on this errand
			const int skill = info->effect_values.empty() ? -1 : info->effect_values[0];
			const bool unread = skill >= 0 && skill < static_cast<int>(character.skill_mastery.size())
				&& character.skill_mastery[static_cast<std::size_t>(skill)] == 0;
			const bool has_weapon = unread && std::any_of(character.bag.begin(), character.bag.end(), [&](const item_slot& other)
			{
				const item_info* weapon = other.empty() ? nullptr : data.item(other.item_id);
				return weapon && is_melee_weapon(*weapon) && weapon->related_skill == skill;
			});
			verdict(has_weapon ? bag_verdict::keep : bag_verdict::sell, has_weapon ? "manual to read" : "manual it needs not");
			continue;
		}
		if (index == best_spare && weapon_rate(info, character.stats.str) > wielded_rate)
		{
			upgrades_kept.push_back(info->id);   // a second copy of it is loot
			verdict(bag_verdict::keep, "weapon to wield");
			continue;
		}
		if (info->sell_price <= 0) { verdict(bag_verdict::keep, "cannot be sold"); continue; }
		const EquipPos pos = position_of(*info);
		const bool armour = static_cast<ItemEffectType>(info->effect_type) == ItemEffectType::Defense && pos != EquipPos::None;
		if (armour && can_wear(*info, character) && !worn_on(data, character, pos)) { verdict(bag_verdict::keep, "armour to wear"); continue; }
		if (std::find(upgrades_kept.begin(), upgrades_kept.end(), info->id) == upgrades_kept.end()
			&& is_gear_upgrade(data, character, *info, refused, settings.loot, caster))
		{
			upgrades_kept.push_back(info->id);   // a second copy of it is loot
			verdict(bag_verdict::keep, "gear that beats what it wears");
			continue;
		}
		verdict(bag_verdict::sell, "loot");
	}
	return verdicts;
}

bool can_bank(const errand_settings& settings, const bot_character& character)
{
	return settings.max_bank_items > 0 && (character.max_bank_items <= 0 || character.bank_used() < character.max_bank_items);
}

int emptiable_slots(const errand_settings& settings, const bot_character& character, const std::vector<bag_entry>& verdicts)
{
	const bool bank = can_bank(settings, character);
	return static_cast<int>(std::count_if(verdicts.begin(), verdicts.end(), [bank](const bag_entry& e)
	{
		return e.verdict == bag_verdict::sell || e.verdict == bag_verdict::drop || (bank && e.verdict == bag_verdict::bank);
	}));
}

std::vector<bank_entry> judge_bank(const errand_settings& settings, const game_data& data, const bot_character& character,
	const std::vector<int>& refused, bool caster)
{
	const loot_settings& rules = settings.loot;
	std::vector<bank_entry> wear;
	std::vector<bank_entry> sell;
	const double held_cast = caster ? current_casting_value(data, character, refused, &rules) : 0.0;
	for (std::size_t i = 0; i < character.bank.size(); ++i)
	{
		const item_slot& slot = character.bank[i];
		if (slot.empty() || slot.item_id == item_ids::ItemId::Gold) continue;
		const item_info* info = data.item(slot.item_id);
		if (!info || broken(*info, slot) || is_special_item(rules, *info)) continue;
		const int index = static_cast<int>(i);
		// The same rules as judge_bag, so what comes out is never banked again: worn (or held to cast) when it beats what it wears, sold
		// when it is an early attributed item. Never to wear one the server refused to equip this session (it would be banked again)
		const bool wearable = !remembered(character.unequippable, slot);
		if (wearable && caster && allows_casting(*info) && can_wear(*info, character) && cast_gear_worth(*info, slot, rules) > held_cast)
		{
			wear.push_back({index, bank_verdict::wear, "cast gear that beats what it holds"});
			continue;
		}
		if (wearable && is_gear_upgrade(data, character, *info, refused, rules, caster, &slot))
		{
			wear.push_back({index, bank_verdict::wear, "gear that beats what it wears"});
			continue;
		}
		if ((slot.prefix_type != 0 || slot.secondary_type != 0) && info->sell_price > 0 && !keeps_rare(rules, *info))
		{
			sell.push_back({index, bank_verdict::sell, "early attributed (d-202)"});
		}
	}
	wear.insert(wear.end(), sell.begin(), sell.end());
	return wear;
}

std::optional<weapon_offer> choose_weapon(const errand_settings& settings, const game_data& data, const bot_character& character,
	const std::vector<std::pair<int, int>>& stock, std::int64_t budget, double current_rate)
{
	std::optional<weapon_offer> best;
	for (const auto& [id, plus] : stock)
	{
		const item_info* info = data.item(id);
		if (plus != 0 || !info || !is_melee_weapon(*info) || !can_wear(*info, character)) continue;
		weapon_offer offer{id, buy_price(info->sell_price, character.stats.chr), 0, 0, weapon_rate(info, character.stats.str)};
		if (offer.rate <= current_rate * settings.upgrade_margin) continue;   // at a margin of 1 the weapon it holds is no upgrade
		if (!knows_weapon_skill(character, *info))
		{
			// Its manual from the same counter, or not at all
			for (const auto& [manual_id, manual_plus] : stock)
			{
				const item_info* manual = data.item(manual_id);
				if (manual_plus == 0 && manual && serves(*manual, item_use::manual) && !manual->effect_values.empty()
					&& manual->effect_values[0] == info->related_skill)
				{
					offer.manual_id = manual_id;
					offer.manual_price = buy_price(manual->sell_price, character.stats.chr);
					break;
				}
			}
			if (offer.manual_id == 0) continue;
		}
		if (offer.total() > budget) continue;
		if (!best || offer.rate > best->rate || (offer.rate == best->rate && offer.total() < best->total())) best = offer;
	}
	return best;
}

std::vector<weapon_offer> cast_gear_offers(const game_data& data, const bot_character& character, const std::vector<std::pair<int, int>>& stock,
	std::int64_t budget, double current_value, const std::vector<int>& refused_items)
{
	const long long limit = static_cast<long long>(character.max_load) * hb::shared::balance::weight_units_per_stone;
	const long long carried = carried_weight(data, character);
	std::vector<weapon_offer> offers;
	for (const auto& [id, plus] : stock)
	{
		const item_info* info = data.item(id);
		if (plus != 0 || !info || !can_wear(*info, character)) continue;
		if (std::find(refused_items.begin(), refused_items.end(), id) != refused_items.end()) continue;   // the server would not equip it
		const double value = casting_value(*info);
		if (value <= current_value) continue;   // 0 for one that stops a cast
		if (limit > 0 && carried + info->weight > limit) continue;
		const weapon_offer offer{id, buy_price(info->sell_price, character.stats.chr), 0, 0, value};
		if (offer.total() <= budget) offers.push_back(offer);
	}
	std::sort(offers.begin(), offers.end(), [](const weapon_offer& a, const weapon_offer& b)
	{
		return a.rate != b.rate ? a.rate > b.rate : a.total() < b.total();
	});
	return offers;
}

std::optional<std::size_t> pick_cast_gear(const std::vector<weapon_offer>& offers, const wits& wit, std::mt19937& random)
{
	if (offers.empty()) return std::nullopt;
	if (offers.size() < 2) return 0;
	std::vector<double> values;
	values.reserve(offers.size());
	for (const weapon_offer& offer : offers) values.push_back(offer.rate);
	if (!wit.slips(random)) return 0;
	return wit.worse_pick(values, 0, random).value_or(0);
}

double current_casting_value(const game_data& data, const bot_character& character, const std::vector<int>& refused, const loot_settings* rules)
{
	const int slot = best_cast_gear(data, character, refused, rules);
	if (slot < 0) return 0.0;
	const item_slot& held = character.bag[static_cast<std::size_t>(slot)];
	const item_info* info = data.item(held.item_id);
	if (!info) return 0.0;
	return rules ? cast_gear_worth(*info, held, *rules) : casting_value(*info);
}

int choose_armour(const game_data& data, const bot_character& character, const std::vector<std::pair<int, int>>& stock, std::int64_t budget,
	bool two_handed)
{
	int best = 0;
	int best_defence = 0;
	int best_price = 0;
	for (const auto& [id, plus] : stock)
	{
		const item_info* info = data.item(id);
		if (plus != 0 || !info || static_cast<ItemEffectType>(info->effect_type) != ItemEffectType::Defense || info->effect_values.empty()) continue;
		const EquipPos pos = position_of(*info);
		const bool place = pos == EquipPos::Body || pos == EquipPos::Leggings || pos == EquipPos::Boots || pos == EquipPos::Arms
			|| pos == EquipPos::Head || (pos == EquipPos::LeftHand && !two_handed);
		if (!place || worn_on(data, character, pos) || !can_wear(*info, character)) continue;
		const int price = buy_price(info->sell_price, character.stats.chr);
		const int defence = info->effect_values[0];
		if (price > budget || defence <= 0) continue;
		if (best == 0 || defence > best_defence || (defence == best_defence && price < best_price))
		{
			best = id;
			best_defence = defence;
			best_price = price;
		}
	}
	return best;
}

std::int64_t weapon_budget(const errand_settings& settings, std::int64_t gold, std::int64_t supplies, double greed)
{
	const double share = std::max(0.0, settings.weapon_budget_share - settings.weapon_budget_greed_cut * std::clamp(greed, 0.0, 1.0));
	return static_cast<std::int64_t>(static_cast<double>(std::max<std::int64_t>(gold - supply_reserve(settings, supplies), 0)) * share);
}

std::int64_t supply_reserve(const errand_settings& settings, std::int64_t supplies)
{
	return supplies > 0 ? supplies + settings.supply_keep_gold : 0;
}

std::int64_t smith_budget(const errand_settings& settings, std::int64_t weapon_budget, std::int64_t carried, std::int64_t supplies, std::int64_t spell_cost)
{
	return std::min(weapon_budget, std::max<std::int64_t>(carried - supply_reserve(settings, supplies) - spell_cost, 0));
}

std::int64_t supply_estimate(const game_data& data, const bot_character& character, const supply_targets& targets, const supply_limits& limits)
{
	std::vector<int> stock;
	for (const shop_entry& entry : data.shop_of_npc(errand_keeper::shop))
	{
		if (entry.made_plus == 0) stock.push_back(entry.item_id);
	}
	std::int64_t cost = 0;
	for (const purchase& p : plan_supplies(data, character, targets, stock, limits)) cost += static_cast<std::int64_t>(p.quantity) * p.unit_price;
	return cost;
}

std::int64_t pocket_gold(const errand_settings& settings, int level)
{
	return settings.pocket_gold_base + static_cast<std::int64_t>(settings.pocket_gold_per_level) * std::max(level, 1);
}

std::int64_t deposit_amount(const errand_settings& settings, std::int64_t carried, int level, double greed)
{
	const std::int64_t surplus = carried - pocket_gold(settings, level);
	const double minimum = settings.deposit_min_base + settings.deposit_min_thrift * (1.0 - std::clamp(greed, 0.0, 1.0));
	return static_cast<double>(surplus) >= minimum && surplus > 0 ? surplus : 0;
}

std::uint64_t bank_gold(const bot_character& character)
{
	std::uint64_t total = 0;
	for (const item_slot& slot : character.bank)
	{
		if (slot.item_id == item_ids::ItemId::Gold) total += slot.count;
	}
	return total;
}

int bank_gold_slot(const bot_character& character, std::int64_t shortfall)
{
	int covering = -1;
	int largest = -1;
	for (std::size_t i = 0; i < character.bank.size(); ++i)
	{
		const item_slot& slot = character.bank[i];
		if (slot.item_id != item_ids::ItemId::Gold || slot.count == 0) continue;
		const int index = static_cast<int>(i);
		if (static_cast<std::int64_t>(slot.count) >= shortfall && (covering < 0 || slot.count < character.bank[static_cast<std::size_t>(covering)].count))
		{
			covering = index;
		}
		if (largest < 0 || slot.count > character.bank[static_cast<std::size_t>(largest)].count) largest = index;
	}
	return covering >= 0 ? covering : largest;
}

bool errand_left_without_potions(const game_data& data, const bot_character& character)
{
	return count_for(data, character, item_use::health) == 0;
}

errand_call errand_due(const errand_settings& settings, const errand_state& state)
{
	errand_call best;
	const auto consider = [&best](bool applies, double score, bool urgent, std::string_view reason, bool supplies = false)
	{
		if (applies && score > best.score) best = {score, urgent, reason, supplies};
	};
	const bool full = state.free_slots <= settings.bag_full_free_slots || state.weight_share >= settings.bag_full_weight_share || state.cannot_carry;
	consider(full && state.sellable >= settings.min_sellable_full, settings.score_bag_full, true, "bag full");
	consider(state.weapon_broken && !state.spare_weapon && state.gold >= state.fix_price, settings.score_weapon_broken, true, "weapon broken");
	consider(state.starving && state.food_price > 0 && state.gold >= state.food_price, settings.score_starving, !state.food_run_failed,
		"starving");
	consider(state.out_of_supplies && state.supply_price > 0 && state.gold >= state.supply_price, settings.score_out_of_supplies, false,
		"out of supplies", true);
	consider(state.no_potions && state.health_price > 0 && state.gold >= state.health_price, settings.score_no_potions, true, "no health potions");
	const bool near_breaking = state.weapon_wear < settings.repair_urgent_share;
	consider(!state.weapon_broken && state.weapon_wear < settings.repair_below_share
		&& can_afford_repair(state.gold, state.fix_price, state.supplies, !near_breaking), settings.score_weapon_worn, near_breaking, "weapon worn");
	consider(state.upgrade, settings.score_upgrade, false, "weapon upgrade affordable");
	consider(state.free_slots <= settings.bag_nearly_full_free_slots && state.sellable >= settings.min_sellable_nearly_full,
		settings.score_nearly_full, false, "bag nearly full");
	return best;
}

bool errand_may_start(const errand_settings& settings, const errand_call& call, bot_time now, std::optional<bot_time> last_errand_ms,
	std::optional<bot_time> last_failure_ms, int short_errands)
{
	if (call.score <= 0.0 || call.score < settings.min_score) return false;
	if (last_failure_ms && !reached(now, *last_failure_ms + static_cast<bot_time>(settings.failure_backoff_minutes) * 60000)) return false;
	const bool supplies_soon = call.supplies && short_errands < settings.supplies_short_limit;
	const int spacing = call.urgent ? settings.urgent_spacing_minutes : supplies_soon ? settings.supplies_spacing_minutes : settings.spacing_minutes;
	return !last_errand_ms || reached(now, *last_errand_ms + static_cast<bot_time>(spacing) * 60000);
}

errand_state errand_state_of(const errand_settings& settings, const game_data& data, const bot_character& character,
	const supply_targets& targets, const std::vector<int>& refused, bool upgrade, bool caster)
{
	errand_state state;
	state.free_slots = static_cast<int>(character.bag.size()) - character.bag_used();
	const long long limit = static_cast<long long>(character.max_load) * hb::shared::balance::weight_units_per_stone;
	state.weight_share = limit > 0 ? static_cast<double>(carried_weight(data, character)) / static_cast<double>(limit) : 0.0;
	state.sellable = emptiable_slots(settings, character, judge_bag(settings, data, character, targets, refused, caster));
	state.weapon_broken = !caster && broken_main_weapon(data, character) >= 0;
	state.spare_weapon = usable_weapon_slot(data, character, refused) >= 0;
	const int fix_slot = repair_target(data, character, 1.0);
	if (fix_slot >= 0)
	{
		const item_slot& slot = character.bag[static_cast<std::size_t>(fix_slot)];
		const item_info* info = data.item(slot.item_id);
		state.fix_price = info ? repair_price(*info, slot.durability) : -1;
		if (info && info->durability > 0 && slot.equipped) state.weapon_wear = static_cast<double>(slot.durability) / info->durability;
	}
	// Short of potions (HH-0727): fewer than restock_health_below health potions or restock_cure_below cures while its targets want some
	const bool no_health = targets.health > 0 && count_for(data, character, item_use::health) < std::max(settings.restock_health_below, 1);
	const bool no_cure = targets.revitalizing > 0 && count_for(data, character, item_use::cure) < settings.restock_cure_below;
	const bool no_food = targets.food > 0 && count_for(data, character, item_use::food) == 0;
	const bool no_recall = targets.recall > 0 && count_for(data, character, item_use::recall) == 0;
	state.out_of_supplies = no_health || no_food || no_cure || no_recall;
	state.no_potions = targets.health > 0 && count_for(data, character, item_use::health) == 0;
	state.starving = no_food && character.hunger >= 0 && character.hunger <= settings.starving_hunger;
	state.gold = static_cast<std::int64_t>(character.gold() + bank_gold(character));
	// The slots as the plan counts them (sold, or banked while the bank has room), so the check and the plan judge alike
	state.supplies = supply_estimate(data, character, targets, {state.gold, state.free_slots + state.sellable, settings.free_slots_after_buying,
		settings.supply_keep_gold});
	// The cheapest of what it is out of at the general shop: the least a supply run costs
	const auto price_of = [&](item_use::type use)
	{
		const item_info* info = cheapest_supply(data, character, use);
		return info ? buy_price(info->sell_price, character.stats.chr) : 0;
	};
	state.food_price = price_of(item_use::food);
	const int health_price = no_health ? price_of(item_use::health) : 0;
	const int food_price = no_food ? state.food_price : 0;
	const int cure_price = no_cure ? price_of(item_use::cure) : 0;
	const int recall_price = no_recall ? price_of(item_use::recall) : 0;
	state.health_price = state.no_potions ? price_of(item_use::health) : 0;
	state.supply_price = 0;
	for (const int price : {health_price, food_price, cure_price, recall_price})
	{
		if (price > 0 && (state.supply_price == 0 || price < state.supply_price)) state.supply_price = price;
	}
	state.upgrade = upgrade;
	return state;
}

} // namespace hb::bot_host
