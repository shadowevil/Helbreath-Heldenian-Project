// bot_magic.cpp: magic decisions and the cast. Notes: bot_magic.h.

#include "bot_magic.h"
#include "bot_character.h"
#include "bot_errands.h"
#include "bot_game_data.h"
#include "bot_pvp.h"
#include "bot_session.h"
#include "bot_survival.h"
#include "bot_tasks.h"
#include "game/action/cast_range.h"
#include "game/magic_types.h"
#include "item/item_enums.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <random>
#include <utility>

namespace hb::bot_host
{

namespace magic_type = hb::shared::magic;
namespace item_ids = hb::shared::item;

// fixed: the server's tables by magic circle 1..10 (magic_manager.cpp _tmp_iMCProb, _tmp_iMLevelPenalty)
constexpr std::array<int, 11> circle_base{0, 300, 250, 200, 150, 100, 80, 70, 60, 50, 40};
constexpr std::array<int, 11> circle_penalty{0, 5, 5, 8, 8, 10, 14, 28, 32, 36, 40};
constexpr int magic_skill = 4;            // fixed: skill_mastery[4] is Magic (magic_manager.cpp)
constexpr double mag_damage_divisor = 330.0;   // fixed: damage x (1 + MAG / 3.3 / 100) (combat_manager.cpp)
constexpr int server_release_gate_ms = 1000;   // fixed: magic_manager.cpp player_magic_gate
constexpr int release_gate_margin_ms = 100;    // fixed: a server tick of margin past that gate (its clock and ours differ)

std::string_view tower_of(std::string_view town)
{
	if (town == "aresden") return "wzdtwr_1";
	if (town == "elvine") return "wzdtwr_2";
	return {};
}

/// <summary>Whether a Protect kind is the defence shield (or the great one).</summary>
static bool is_defense_shield(int kind)
{
	return kind == protect_kind::defense_shield || kind == protect_kind::great_defense_shield;
}

spell_role::type role_of(const magic_info& spell)
{
	switch (spell.type)
	{
	case magic_type::DamageSpot:
	case magic_type::DamageArea:
	case magic_type::DamageAreaNoSpot: return spell_role::attack;
	case magic_type::HpUpSpot:         return spell_role::heal;
	case magic_type::SpUpSpot:
	case magic_type::SpUpArea:         return spell_role::stamina;
	case magic_type::Protect:          return is_defense_shield(spell.value(4)) ? spell_role::shield : spell_role::none;
	case magic_type::Teleport:         return spell.id == spell_id::recall ? spell_role::recall : spell_role::none;
	default:                           return spell_role::none;
	}
}

int area_reach(const magic_info& spell)
{
	if (spell.type != magic_type::DamageArea && spell.type != magic_type::DamageAreaNoSpot) return 0;
	return std::max(spell.value(2), spell.value(3));
}

/// <summary>The average of dice(count, sides) + bonus.</summary>
static double dice_average(int count, int sides, int bonus)
{
	return count * (sides + 1) / 2.0 + bonus;
}

double spell_damage(const magic_info& spell, int mag)
{
	double damage = 0.0;
	if (spell.type == magic_type::DamageSpot || spell.type == magic_type::DamageArea) damage += dice_average(spell.value(4), spell.value(5), spell.value(6));
	if (spell.type == magic_type::DamageArea || spell.type == magic_type::DamageAreaNoSpot) damage += dice_average(spell.value(7), spell.value(8), spell.value(9));
	return std::max(damage, 0.0) * (1.0 + std::max(mag, 0) / mag_damage_divisor);
}

/// <summary>A spell's magic circle, 1..10: its id / 10 + 1, as the server reckons it (magic_manager.cpp).</summary>
static int circle_of(const magic_info& spell)
{
	return std::clamp(spell.id / 10 + 1, 1, 10);
}

/// <summary>The server's circle adjustment for a caster's level (magic_manager.cpp, the same in the cast chance and the hit ratio).</summary>
static int level_adjust(int level, int circle)
{
	const int level_magic = level / 10;
	if (circle == level_magic) return 0;
	const int gap = std::abs(circle - level_magic);
	if (circle < level_magic) return 5 * gap;
	const double into = static_cast<double>(level - level_magic * 10);
	const double penalty = static_cast<double>(gap * circle_penalty[static_cast<std::size_t>(circle)]);
	const double scaled = into / (gap * 10.0) * penalty;
	return -std::abs(gap * circle_penalty[static_cast<std::size_t>(circle)] - static_cast<int>(scaled));
}

double cast_chance(const bot_character& character, const magic_info& spell)
{
	const int circle = circle_of(spell);
	const int skill = character.skill_mastery[magic_skill];
	const double skill_share = (skill == 0 ? 1.0 : static_cast<double>(skill)) / 100.0;
	int result = static_cast<int>(skill_share * circle_base[static_cast<std::size_t>(circle)]);
	if (character.stats.intel > 50) result += (character.stats.intel - 50) / 2;
	result += level_adjust(character.level, circle);
	if (result <= 0) result = 1;
	return std::min(result, 100) / 100.0;
}

double spell_hit_chance(const magic_settings& settings, const bot_character& character, const magic_info& spell, const npc_info& npc)
{
	int hit = character.skill_mastery[magic_skill];
	if (character.stats.mag > 50) hit += character.stats.mag - 50;
	hit += level_adjust(character.level, circle_of(spell));
	if (hit <= 0) hit = 1;
	const int resist = std::max(npc.resist_magic, 1);
	const int ratio = std::clamp(static_cast<int>(static_cast<double>(hit) / resist * 50.0), settings.server_min_hit_ratio, settings.server_max_hit_ratio);
	return ratio >= 100 ? 1.0 : ratio / 100.0;
}

bot_time release_gap(const magic_settings& settings)
{
	return std::max<bot_time>(settings.release_gap_ms, server_release_gate_ms + release_gate_margin_ms);
}

int dry_cast_limit(const magic_settings& settings, double landing_chance)
{
	return static_cast<int>(std::ceil(settings.dry_cast_hits / std::max(landing_chance, 0.05)));
}

bot_time cast_cycle_ms(const magic_settings& settings, bot_time cast_frames_ms)
{
	const bot_time jitter = (settings.release_jitter_min_ms + settings.release_jitter_max_ms) / 2;
	return std::max(cast_frames_ms + jitter, release_gap(settings));
}

double interrupt_share(const magic_settings& settings, int interrupted, int casts)
{
	const double prior_casts = std::max(settings.interrupt_prior_casts, 0);
	const double total = std::max(casts, 0) + prior_casts;
	if (total <= 0.0) return 0.0;
	return std::clamp((std::max(interrupted, 0) + settings.interrupt_prior_share * prior_casts) / total, 0.0, 1.0);
}

bot_time landed_cast_cycle_ms(const magic_settings& settings, bot_time cast_cycle, double share)
{
	const double uncut = std::max(1.0 - std::clamp(share, 0.0, 1.0), settings.min_landed_share);
	return static_cast<bot_time>(std::llround(static_cast<double>(cast_cycle) / uncut));
}

std::optional<tile_pos> precast_threat(const magic_settings& settings, const std::vector<pack_npc>& pack, tile_pos self, double share, bot_time precast_ms)
{
	const int walked = static_cast<int>(std::floor(static_cast<double>(precast_ms) / 1000.0 * settings.closing_tiles_per_second));
	const int extra = share >= settings.interrupt_back_off_share ? settings.interrupt_back_off_tiles : 0;
	std::optional<tile_pos> nearest;
	int nearest_distance = 0;
	for (const pack_npc& npc : pack)
	{
		const int distance = chebyshev(self, npc.tile);
		const int arrives_within = (npc.closing || npc.attacking ? walked : 0) + extra;
		if (distance - 1 > arrives_within || (nearest && distance >= nearest_distance)) continue;
		nearest = npc.tile;
		nearest_distance = distance;
	}
	return nearest;
}

std::vector<pack_npc> pack_without_own_target(const std::vector<pack_npc>& pack, std::uint16_t target_id, tile_pos self, int cast_distance)
{
	std::vector<pack_npc> others;
	others.reserve(pack.size());
	for (const pack_npc& npc : pack)
	{
		if (npc.id != target_id || chebyshev(self, npc.tile) < cast_distance) others.push_back(npc);
	}
	return others;
}

bool attack_spell_refused_at(const map_info* map, tile_pos tile)
{
	return map && in_no_attack(*map, tile);
}

bool knows_spell(const bot_character& character, int id)
{
	return id >= 0 && static_cast<std::size_t>(id) < character.magic_mastery.size() && character.magic_mastery[static_cast<std::size_t>(id)] != 0;
}

/// <summary>Whether the server would let it cast a spell it knows now: INT at the spell's limit and the cast chance at the setting.</summary>
static bool castable(const magic_settings& settings, const bot_character& character, const magic_info& spell)
{
	return knows_spell(character, spell.id) && spell.int_limit <= character.stats.intel && cast_chance(character, spell) >= settings.min_cast_chance;
}

bool is_caster(const game_data& data, const bot_character& character, build_kind build)
{
	if (build != build_kind::mage) return false;
	return std::any_of(data.magics().begin(), data.magics().end(),
		[&](const auto& entry) { return knows_spell(character, entry.first) && role_of(entry.second) == spell_role::attack; });
}

std::optional<int> next_spell_to_learn(const magic_settings& settings, const game_data& data, const bot_character& character, build_kind build)
{
	if (build != build_kind::mage) return std::nullopt;
	for (const int id : settings.learn_order)
	{
		const magic_info* spell = data.magic(id);
		if (!spell || knows_spell(character, id) || spell->gold_cost < 0) continue;
		const spell_role::type role = role_of(*spell);
		if (role == spell_role::none) continue;
		if (spell->int_limit > character.stats.intel) continue;
		if (cast_chance(character, *spell) < settings.min_cast_chance) continue;
		if (role == spell_role::shield && character.location == "NONE") continue;
		return id;
	}
	return std::nullopt;
}

bool can_afford_spell(const magic_settings& settings, const magic_info& spell, std::int64_t gold)
{
	return spell.gold_cost >= 0 && gold >= static_cast<std::int64_t>(spell.gold_cost) + settings.learn_gold_reserve;
}

/// <summary>Whether a candidate beats the best so far when both kill in as many casts (HH-0748): the one that hits harder while the MP
/// covers thrift_below_cover kills of it (mp / the mana of casts of the harder spell), else the one that costs less mana in all.</summary>
static bool wins_tie(const magic_settings& settings, int mp, const spell_choice& candidate, const spell_choice& best)
{
	const bool candidate_harder = candidate.damage > best.damage;
	const spell_choice& harder = candidate_harder ? candidate : best;
	const double cover = static_cast<double>(std::max(mp, 0)) / std::max(harder.casts * harder.mana, 1);
	if (cover >= settings.thrift_below_cover) return candidate_harder;
	return candidate.casts * candidate.mana < best.casts * best.mana;
}

/// <summary>choose_attack_spell's rule over every spell but skip_id (-1: none skipped).</summary>
static std::optional<spell_choice> best_attack_spell(const magic_settings& settings, const game_data& data, const bot_character& character,
	const npc_info& npc, bool area_ok, int skip_id)
{
	const double hp = std::max((npc.hp_min + npc.hp_max) / 2.0, 1.0);
	std::optional<spell_choice> best;
	for (const auto& [id, spell] : data.magics())
	{
		if (id == skip_id) continue;
		if (role_of(spell) != spell_role::attack || !castable(settings, character, spell) || spell.mana_cost > character.mp) continue;
		if (area_reach(spell) > 0 && !(area_ok && settings.area_spells)) continue;
		const double damage = spell_damage(spell, character.stats.mag) * cast_chance(character, spell) * spell_hit_chance(settings, character, spell, npc);
		if (damage <= 0.0) continue;
		const int casts = static_cast<int>(std::ceil(hp / damage));
		const spell_choice candidate{id, spell.mana_cost, damage, casts};
		if (!best || casts < best->casts || (casts == best->casts && wins_tie(settings, character.mp, candidate, *best))) best = candidate;
	}
	return best;
}

std::optional<spell_choice> choose_attack_spell(const magic_settings& settings, const game_data& data, const bot_character& character,
	const npc_info& npc, bool area_ok)
{
	return best_attack_spell(settings, data, character, npc, area_ok, -1);
}

std::optional<spell_choice> weaker_attack_spell(const magic_settings& settings, const game_data& data, const bot_character& character,
	const npc_info& npc, const spell_choice& best)
{
	return best_attack_spell(settings, data, character, npc, false, best.magic_id);
}

area_square scan_area(tile_pos aim, int reach, int clearance, const std::vector<tile_pos>& players, const std::vector<area_neighbour>& monsters,
	double threat_budget)
{
	area_square square;
	const auto near_aim = [&](tile_pos tile, int tiles) { return chebyshev(tile, aim) <= tiles; };
	if (std::any_of(players.begin(), players.end(), [&](tile_pos tile) { return near_aim(tile, reach + clearance); }))
	{
		square.vetoed = true;
		return square;
	}
	double threat = 0.0;
	for (const area_neighbour& monster : monsters)
	{
		const bool veto = monster.contested || !monster.prey;
		if (veto && near_aim(monster.tile, reach + clearance))
		{
			square.vetoed = true;
			return square;
		}
		if (veto || !near_aim(monster.tile, reach)) continue;
		square.hp_left.push_back(std::max(monster.hp_left, 1));
		threat += monster.max_damage;
	}
	square.vetoed = !square.hp_left.empty() && threat >= threat_budget;
	return square;
}

double group_damage(double own, double ring, double target_hp_left, const std::vector<int>& others_hp_left)
{
	double total = std::min(own, target_hp_left);
	for (const int left : others_hp_left) total += std::min(ring, static_cast<double>(left));
	return total;
}

std::optional<group_choice> choose_group_spell(const magic_settings& settings, const game_data& data, const bot_character& character,
	const npc_info& npc, int target_hp_left, const std::function<std::optional<std::vector<int>>(int reach)>& splash_at)
{
	if (!settings.area_spells) return std::nullopt;
	const double hp = std::max(target_hp_left, 1);
	std::optional<group_choice> best;
	double best_total = 0.0;
	for (const auto& [id, spell] : data.magics())
	{
		const int reach = area_reach(spell);
		if (reach <= 0 || role_of(spell) != spell_role::attack || !castable(settings, character, spell) || spell.mana_cost > character.mp) continue;
		const std::optional<std::vector<int>> others = splash_at(reach);
		if (!others || others->empty()) continue;
		const double landing = cast_chance(character, spell) * spell_hit_chance(settings, character, spell, npc);
		const double own = spell_damage(spell, character.stats.mag) * landing;
		if (own <= 0.0) continue;
		const double ring = dice_average(spell.value(7), spell.value(8), spell.value(9)) * (1.0 + std::max(character.stats.mag, 0) / mag_damage_divisor) * landing;
		const double total = group_damage(own, ring, hp, *others);
		if (total <= best_total) continue;
		best_total = total;
		best = group_choice{{id, spell.mana_cost, own, static_cast<int>(std::ceil(hp / own))}, 1 + static_cast<int>(others->size())};
	}
	if (!best) return std::nullopt;
	const std::optional<spell_choice> single = best_attack_spell(settings, data, character, npc, false, -1);
	const bool gain = !single || best_total > std::min(single->damage, hp) * settings.area_min_gain;
	return gain || best->targets >= settings.area_min_targets ? best : std::nullopt;
}

int cheapest_attack_mana(const magic_settings& settings, const game_data& data, const bot_character& character)
{
	int cheapest = 0;
	for (const auto& [id, spell] : data.magics())
	{
		if (role_of(spell) != spell_role::attack || !castable(settings, character, spell)) continue;
		if (cheapest == 0 || spell.mana_cost < cheapest) cheapest = spell.mana_cost;
	}
	return cheapest;
}

std::optional<int> known_spell(const magic_settings& settings, const game_data& data, const bot_character& character, spell_role::type role)
{
	std::optional<int> found;
	for (const auto& [id, spell] : data.magics())
	{
		if (role_of(spell) == role && castable(settings, character, spell)) found = id;   // the highest id: great heal before heal
	}
	return found;
}

double spell_target_factor(const magic_settings& settings, int mana_needed, int mp, int mana_potion_mp)
{
	if (mana_needed <= 0) return 1.0;
	const double cover = static_cast<double>(std::max(mp, 0) + std::max(mana_potion_mp, 0)) / mana_needed;
	return cover >= 1.0 ? 1.0 : std::pow(std::max(cover, 0.01), settings.mana_weight);
}

bool casting_mode(const magic_settings& settings, bool casting_now, int mp, int max_mp, int cheapest_mana, int mana_potions)
{
	if (cheapest_mana <= 0) return false;
	if (mana_potions > 0) return true;   // it drinks and casts on (survival_guard drinks below its mana share)
	if (casting_now) return mp >= std::max(settings.melee_below_casts, 1) * cheapest_mana;
	return mp >= cheapest_mana && mp >= max_mp * settings.resume_casting_mp_share;
}

bot_time melee_linger(const magic_settings& settings, const wits& wit, std::mt19937& random)
{
	if (settings.melee_linger_seconds <= 0 || !wit.slips(random)) return 0;
	return static_cast<bot_time>(settings.melee_linger_seconds * 1000 * wit.grow(settings.melee_linger_slip_mild, settings.melee_linger_slip_gross));
}

bool wants_heal_spell(const magic_settings& settings, int hp, int max_hp, int mp, int heal_mana, int cheapest_mana)
{
	if (heal_mana <= 0 || max_hp <= 0 || hp >= max_hp * settings.heal_below_hp_share) return false;
	return mp >= heal_mana + settings.heal_mp_reserve_casts * cheapest_mana;
}

bool wants_shield(const magic_settings& settings, bool traveller, int protection, int mp, int shield_mana, int cheapest_mana, const shield_threat& threat)
{
	// Any protection on (a shield already, or another kind): the server takes the mana and puts up no second (player_magic_protect)
	if (traveller || shield_mana <= 0 || protection != protect_kind::none) return false;
	if (mp < shield_mana + settings.protect_mp_reserve_casts * cheapest_mana || threat.unconfirmed >= settings.shield_retry_max) return false;
	if (threat.pit_pull) return threat.damage > 0.0 || threat.habit;
	if (threat.one_cast_kill || threat.damage <= 0.0) return false;
	constexpr double share_epsilon = 1e-9;   // a share times an HP is not exact in binary: the line itself shields
	return threat.damage >= settings.shield_threat_share * std::max(threat.max_hp, 1) - share_epsilon && threat.fight_seconds >= settings.shield_min_fight_seconds;
}

/// <summary>The mana of a known spell; 0 when it has no magic_configs row.</summary>
static int mana_of(const game_data& data, std::optional<int> id)
{
	const magic_info* spell = id ? data.magic(*id) : nullptr;
	return spell ? spell->mana_cost : 0;
}

std::optional<int> heal_to_cast(const magic_settings& settings, const game_data& data, const bot_character& character, int hp)
{
	const std::optional<int> heal = known_spell(settings, data, character, spell_role::heal);
	if (!heal || !wants_heal_spell(settings, hp, character.max_hp, character.mp, mana_of(data, heal), cheapest_attack_mana(settings, data, character)))
	{
		return std::nullopt;
	}
	return heal;
}

bool wants_stamina_cast(const magic_settings& settings, int sp, int max_sp, int mp, int max_mp, int stamina_mana, bool threatened)
{
	if (threatened || stamina_mana <= 0 || max_sp <= 0 || sp >= max_sp * settings.stamina_cast_sp_share) return false;
	return mp - stamina_mana >= max_mp * settings.stamina_cast_mana_floor;
}

std::optional<int> stamina_to_cast(const magic_settings& settings, const game_data& data, const bot_character& character, bool threatened)
{
	std::optional<int> found;
	for (const auto& [id, spell] : data.magics())
	{
		if (role_of(spell) != spell_role::stamina || !castable(settings, character, spell)) continue;
		if (wants_stamina_cast(settings, character.sp, character.max_sp, character.mp, character.max_mp, spell.mana_cost, threatened)) found = id;   // the highest id: the great one before the plain
	}
	return found;
}

std::optional<int> shield_to_cast(const magic_settings& settings, const game_data& data, const bot_character& character, const shield_threat& threat)
{
	const std::optional<int> shield = known_spell(settings, data, character, spell_role::shield);
	if (!shield || !wants_shield(settings, character.location == "NONE", character.protect_kind, character.mp, mana_of(data, shield),
		cheapest_attack_mana(settings, data, character), threat))
	{
		return std::nullopt;
	}
	return shield;
}

int mana_in_potions(const game_data& data, const bot_character& character)
{
	double total = 0.0;
	for (const item_slot& slot : character.bag)
	{
		const item_info* info = slot.empty() ? nullptr : data.item(slot.item_id);
		if (info && serves(*info, item_use::mana)) total += average_effect(*info) * static_cast<double>(std::max<std::uint64_t>(slot.count, 1));
	}
	return static_cast<int>(total);
}

bool in_cast_reach(tile_pos from, tile_pos target, int distance)
{
	return chebyshev(from, target) <= distance && hb::shared::action::in_cast_range(target.x - from.x, target.y - from.y);
}

bool area_others_clear(tile_pos aim, int reach, int clearance, const std::vector<tile_pos>& others)
{
	return std::none_of(others.begin(), others.end(), [&](tile_pos tile) { return chebyshev(tile, aim) <= reach + clearance; });
}

bool area_clear(tile_pos target, int reach, int clearance, tile_pos self, const std::vector<tile_pos>& others)
{
	if (chebyshev(self, target) <= reach) return false;
	return area_others_clear(target, reach, clearance, others);
}

bool area_aim_safe(tile_pos aim, int reach, int clearance, tile_pos self, const std::vector<tile_pos>& others)
{
	return area_clear(aim, reach, clearance, self, others);
}

int area_cast_distance(const magic_settings& settings, int reach)
{
	return std::min(std::max(settings.area_cast_distance_min, reach + 1), hb::shared::action::cast_range::rows_down);
}

area_stance::type area_stance_at(int distance, int reach, int area_distance)
{
	if (distance >= area_distance) return area_stance::far_enough;
	return distance <= reach ? area_stance::inside : area_stance::spared;
}

bool area_castable_at(const magic_settings& settings, const game_data& data, const bot_character& character, const npc_info& npc, int distance,
	const std::function<area_square(int reach)>& square_at)
{
	const auto choice = choose_attack_spell(settings, data, character, npc, true);
	const magic_info* spell = choice ? data.magic(choice->magic_id) : nullptr;
	const int reach = spell ? area_reach(*spell) : 0;
	if (reach <= 0) return true;
	if (square_at(reach).vetoed) return false;
	return area_stance_at(distance, reach, area_cast_distance(settings, reach)) != area_stance::inside;
}

std::optional<tile_pos> area_offset_tile(tile_pos target, int reach, int clearance, tile_pos self, const std::vector<tile_pos>& others)
{
	std::optional<tile_pos> best;
	int best_from_self = 0;
	int best_from_target = 0;
	for (int dy = -reach; dy <= reach; ++dy)
	{
		for (int dx = -reach; dx <= reach; ++dx)
		{
			const tile_pos aim{target.x + dx, target.y + dy};
			const int from_self = chebyshev(self, aim);
			if (from_self <= reach || !in_cast_reach(self, aim, from_self) || !area_others_clear(aim, reach, clearance, others)) continue;
			const int from_target = chebyshev(target, aim);
			if (!best || from_self > best_from_self || (from_self == best_from_self && from_target < best_from_target))
			{
				best = aim;
				best_from_self = from_self;
				best_from_target = from_target;
			}
		}
	}
	return best;
}

std::vector<int> slots_blocking_cast(const game_data& data, const bot_character& character)
{
	std::vector<int> slots;
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		if (slot.empty() || !slot.equipped) continue;
		const item_info* info = data.item(slot.item_id);
		if (!info) continue;
		const auto pos = static_cast<item_ids::EquipPos>(info->equip_pos);
		const bool blocks = pos == item_ids::EquipPos::LeftHand || pos == item_ids::EquipPos::TwoHand
			|| (pos == item_ids::EquipPos::RightHand && info->weapon_class != item_ids::weapon_class::wand);
		if (blocks) slots.push_back(static_cast<int>(i));
	}
	return slots;
}

bool hands_free_for_casting(const game_data& data, const bot_character& character)
{
	return slots_blocking_cast(data, character).empty();
}

bool allows_casting(const item_info& info)
{
	return static_cast<item_ids::EquipPos>(info.equip_pos) == item_ids::EquipPos::RightHand && info.weapon_class == item_ids::weapon_class::wand;
}

double casting_value(const item_info& info)
{
	if (!allows_casting(info)) return 0.0;
	const bool mana_save = static_cast<item_ids::ItemEffectType>(info.effect_type) == item_ids::ItemEffectType::AttackManaSave;
	return 1.0 + (mana_save && info.effect_values.size() >= 4 ? std::max(info.effect_values[3], 0) : 0);
}

int best_cast_gear(const game_data& data, const bot_character& character, const std::vector<int>& refused, const loot_settings* rules)
{
	int best = -1;
	double best_value = 0.0;
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		const item_info* info = slot.empty() ? nullptr : data.item(slot.item_id);
		if (!info || !allows_casting(*info) || (info->durability > 0 && slot.durability <= 0)) continue;
		if (!slot.equipped && (!can_wear(*info, character) || std::find(refused.begin(), refused.end(), static_cast<int>(i)) != refused.end())) continue;
		const double value = rules ? cast_gear_worth(*info, slot, *rules) : casting_value(*info);
		if (best < 0 || value > best_value || (value == best_value && slot.equipped))
		{
			best = static_cast<int>(i);
			best_value = value;
		}
	}
	return best;
}

/// <summary>The bag slot worn in the right hand or both hands; -1 for none.</summary>
static int wielded_slot(const game_data& data, const bot_character& character)
{
	for (std::size_t i = 0; i < character.bag.size(); ++i)
	{
		const item_slot& slot = character.bag[i];
		const item_info* info = slot.empty() || !slot.equipped ? nullptr : data.item(slot.item_id);
		const auto pos = info ? static_cast<item_ids::EquipPos>(info->equip_pos) : item_ids::EquipPos::None;
		if (pos == item_ids::EquipPos::RightHand || pos == item_ids::EquipPos::TwoHand) return static_cast<int>(i);
	}
	return -1;
}

hands_step caster_hands(const game_data& data, const bot_character& character, hands_mode mode, const std::vector<int>& refused,
	const loot_settings* rules)
{
	const int gear = best_cast_gear(data, character, refused, rules);
	hands_step step;
	if (mode == hands_mode::melee)
	{
		const int wielded = wielded_slot(data, character);
		const item_info* held = wielded >= 0 ? data.item(character.bag[static_cast<std::size_t>(wielded)].item_id) : nullptr;
		if (held && allows_casting(*held))
		{
			step.kind = hands_kind::cast_gear;   // it fights with the wand in hand: nothing to swap back afterwards
			return step;
		}
		if (gear >= 0)
		{
			step.kind = hands_kind::cast_gear;
			step.equip = gear;
			return step;
		}
		if (held)
		{
			step.kind = hands_kind::melee;
			return step;
		}
		step.equip = usable_weapon_slot(data, character, refused);
		step.kind = step.equip >= 0 ? hands_kind::melee : hands_kind::empty;
		return step;
	}
	step.kind = gear >= 0 ? hands_kind::cast_gear : hands_kind::empty;
	if (gear >= 0 && !character.bag[static_cast<std::size_t>(gear)].equipped)
	{
		step.equip = gear;   // the server takes whatever the right hand or both hands held off as it goes on
		return step;
	}
	const std::vector<int> blocking = slots_blocking_cast(data, character);
	if (blocking.empty()) return step;
	if (mode == hands_mode::waiting)
	{
		step.kind = hands_kind::melee;   // the weapon stays until it casts again: no swap per fight
		return step;
	}
	step.release = blocking.front();
	return step;
}

std::optional<spell_fight> spell_fighter(const magic_settings& settings, const game_data& data, const bot_character& character, const npc_info& npc,
	const fighter& base, bot_time cast_cycle, int potion_mp, bool area_ok)
{
	const auto choice = choose_attack_spell(settings, data, character, npc, area_ok);
	if (!choice) return std::nullopt;
	spell_fight fight;
	fight.me = base;
	fight.me.damage_per_swing = choice->damage / prior_hit_chance;
	fight.me.swing_ms = cast_cycle;
	const int needed = choice->casts * choice->mana;
	const int mana = std::max(character.mp, 0) + std::max(potion_mp, 0);
	fight.cover = needed > 0 ? std::min(1.0, static_cast<double>(mana) / needed) : 1.0;
	fight.mana_factor = spell_target_factor(settings, needed, character.mp, potion_mp);
	return fight;
}

std::string_view cast_outcome_name(cast_outcome outcome)
{
	switch (outcome)
	{
	case cast_outcome::none:        return "none";
	case cast_outcome::released:    return "released";
	case cast_outcome::landed:      return "landed";
	case cast_outcome::fizzled:     return "fizzled";
	case cast_outcome::unpaid:      return "unpaid (refused)";
	case cast_outcome::interrupted: return "interrupted";
	case cast_outcome::refused:     return "precast refused";
	case cast_outcome::abandoned:   return "abandoned";
	}
	return "?";
}

bool spell_caster::begin(bot_session& session, const game_data& data, int magic_id, tile_pos target, std::uint16_t target_id, bot_time now)
{
	if (active() || !hands_free_for_casting(data, session.character())) return false;
	if (session.navigation().precast(magic_id, target) != motion_result::sent) return false;
	m_phase = phase::precasting;
	m_hold_until_ms.reset();
	m_magic_id = magic_id;
	m_target = target;
	m_target_id = target_id;
	m_sent_ms = now;
	m_interrupts_before = session.character().spells_interrupted;
	return true;
}

cast_outcome spell_caster::finish(cast_outcome outcome)
{
	m_phase = phase::idle;
	m_hold_until_ms.reset();
	return outcome;
}

cast_outcome spell_caster::abandon(bot_session& session)
{
	if (!holding()) return cast_outcome::none;   // idle, or released: the answer still counts
	return drop_precast(session, cast_outcome::abandoned);
}

cast_outcome spell_caster::update(bot_session& session, const magic_settings& settings, std::mt19937& random, bot_time now)
{
	switch (m_phase)
	{
	case phase::idle:       return cast_outcome::none;
	case phase::precasting: return update_precasting(session, settings, random, now);
	case phase::ready:      return update_ready(session, settings, now);
	case phase::released:   return update_released(session, settings, now);
	}
	return cast_outcome::none;
}

cast_outcome spell_caster::drop_precast(bot_session& session, cast_outcome outcome)
{
	// Only a precast of this caster's spell (or one still pending from it): another caster's is never dropped
	navigator& nav = session.navigation();
	const auto& ready = nav.precast_ready();
	if (ready ? ready->magic_id == m_magic_id : m_phase == phase::precasting) nav.take_precast();
	return finish(outcome);
}

cast_outcome spell_caster::update_precasting(bot_session& session, const magic_settings& settings, std::mt19937& random, bot_time now)
{
	navigator& nav = session.navigation();
	if (session.character().spells_interrupted > m_interrupts_before) return drop_precast(session, cast_outcome::interrupted);
	const auto& ready = nav.precast_ready();
	if (ready && ready->magic_id == m_magic_id)   // only this caster precasts on the session
	{
		m_phase = phase::ready;
		const int low = std::min(settings.release_jitter_min_ms, settings.release_jitter_max_ms);
		const int high = std::max(settings.release_jitter_min_ms, settings.release_jitter_max_ms);
		m_release_at_ms = ready->sent_ms + nav.cast_frames_ms() + std::uniform_int_distribution<int>(low, high)(random);
		return cast_outcome::none;
	}
	if (!nav.precast_pending() || reached(now, m_sent_ms + settings.precast_answer_ms)) return finish(cast_outcome::refused);
	return cast_outcome::none;
}

cast_outcome spell_caster::update_ready(bot_session& session, const magic_settings& settings, bot_time now)
{
	navigator& nav = session.navigation();
	const bot_character& character = session.character();
	if (character.spells_interrupted > m_interrupts_before) return drop_precast(session, cast_outcome::interrupted);
	const auto& ready = nav.precast_ready();
	if (!ready || ready->magic_id != m_magic_id || ready->tile != nav.position() || ready->map != nav.map_name())
		return drop_precast(session, cast_outcome::abandoned);
	if (!reached(now, m_release_at_ms) || (m_hold_until_ms && !reached(now, *m_hold_until_ms))) return cast_outcome::none;
	if (const auto last = nav.last_attack_ms(); last && !reached(now, *last + release_gap(settings))) return cast_outcome::none;
	if (!session.cast_magic(m_target, m_magic_id, m_target_id)) return drop_precast(session, cast_outcome::abandoned);
	nav.take_precast();
	nav.note_release(now);
	m_mp_falls_before = character.mp_falls;
	m_fizzles_before = nav.view().own_fizzles();
	m_sent_ms = now;
	m_phase = phase::released;
	return cast_outcome::released;
}

cast_outcome spell_caster::update_released(bot_session& session, const magic_settings& settings, bot_time now)
{
	if (session.character().mp_falls > m_mp_falls_before) return finish(cast_outcome::landed);
	if (session.navigation().view().own_fizzles() > m_fizzles_before) return finish(cast_outcome::fizzled);
	if (reached(now, m_sent_ms + settings.cast_answer_ms)) return finish(cast_outcome::unpaid);
	return cast_outcome::none;
}

bool spell_caster::free_hands(bot_session& session, const magic_settings& settings, const game_data& data, bot_time now)
{
	const std::vector<int> blocking = slots_blocking_cast(data, session.character());
	if (blocking.empty())
	{
		m_release_slot = -1;
		return true;
	}
	if (m_release_slot >= 0 && std::find(blocking.begin(), blocking.end(), m_release_slot) != blocking.end())
	{
		if (!reached(now, m_release_sent_ms + settings.hands_answer_ms)) return false;
		session.drop_equip_mark(m_release_slot);   // no ItemReleased: the server did not have it worn there
		m_release_slot = -1;
		return false;
	}
	if (session.release_item(blocking.front()))
	{
		m_release_slot = blocking.front();
		m_release_sent_ms = now;
	}
	return false;
}

std::string_view cast_cause_name(cast_cause::type cause)
{
	switch (cause)
	{
	case cast_cause::landed:         return "landed";
	case cast_cause::shared:         return "shared";
	case cast_cause::fizzled:        return "fizzled";
	case cast_cause::refused:        return "refused";
	case cast_cause::already_dead:   return "already_dead";
	case cast_cause::out_of_range:   return "out_of_range";
	case cast_cause::target_moved:   return "target_moved";
	case cast_cause::absorbed:       return "absorbed";
	case cast_cause::mana_no_damage: return "mana_no_damage";
	case cast_cause::count:          break;
	}
	return "?";
}

cast_cause::type classify_cast(const cast_observation& seen)
{
	if (seen.damage_seen || seen.killed) return seen.shared ? cast_cause::shared : cast_cause::landed;
	if (seen.fizzled) return cast_cause::fizzled;
	if (seen.target_dead_before) return cast_cause::already_dead;
	if (seen.out_of_range) return cast_cause::out_of_range;
	if (!seen.paid) return cast_cause::refused;
	if (seen.hit_no_damage) return cast_cause::absorbed;
	if (seen.target_moved) return cast_cause::target_moved;
	return cast_cause::mana_no_damage;
}

/// <summary>How long after its release a cast is too old to read: the task that cast it was not ticking, and what the view saw since is not its.</summary>
static bot_time stale_after_ms(const magic_settings& settings)
{
	return 2 * (static_cast<bot_time>(settings.trace_window_ms) + static_cast<bot_time>(settings.cast_answer_ms));
}

void cast_tracker::note_release(const world_view& view, const cast_snapshot& shot, const magic_settings& settings, bot_time now, std::uint64_t owner)
{
	for (std::size_t i = 0; i < m_count; ++i)
	{
		if (!m_casts[i].open) continue;
		sample(view, m_casts[i], settings, now);
		m_casts[i].open = false;
	}
	const std::size_t capacity = std::min(m_casts.size(), static_cast<std::size_t>(std::max(settings.trace_tracked_casts, 1)));
	if (m_count >= capacity)
	{
		// Full: a stale oldest is dropped; else it is finished as it stands (answered or not) to make room
		if (now - m_casts.front().sent_ms <= stale_after_ms(settings)) finish(m_casts.front());
		std::move(m_casts.begin() + 1, m_casts.begin() + static_cast<std::ptrdiff_t>(m_count), m_casts.begin());
		--m_count;
	}
	traced_cast& cast = m_casts[m_count++];
	cast = traced_cast{};
	cast.shot = shot;
	cast.sent_ms = now;
	cast.owner = owner;
	if (shot.has_target && !shot.target_watched) cast.gone = true;   // out of view already at the release
}

void cast_tracker::note_answer(cast_outcome answer, int mp)
{
	for (std::size_t i = m_count; i-- > 0;)
	{
		traced_cast& cast = m_casts[i];
		if (cast.answer != cast_outcome::released) continue;
		cast.answer = answer;
		cast.mp_after = mp;
		return;
	}
}

void cast_tracker::sample(const world_view& view, traced_cast& cast, const magic_settings& settings, bot_time now) const
{
	const cast_snapshot& shot = cast.shot;
	int damage = 0;
	int hits = 0;
	for (std::size_t i = 0; i < shot.watched; ++i)
	{
		const cast_watch& watch = shot.watch[i];
		const seen_entity* entity = view.find(watch.id);
		if (entity && entity->life != watch.life) entity = nullptr;   // the id came back as another monster
		if (const seen_death* death = view.death_of(watch.id); death && death->at_ms >= cast.sent_ms) cast.killed = true;
		if (!entity)
		{
			if (i == 0 && shot.target_watched && !cast.killed && !cast.gone && now - cast.sent_ms <= static_cast<bot_time>(settings.trace_move_ms))
			{
				cast.gone = true;
				cast.moved_after_ms = now - cast.sent_ms;
			}
			continue;
		}
		damage += std::max(entity->damage_taken - watch.damage, 0);
		hits += std::max(entity->hits_taken - watch.hits, 0);
		if (entity->player_last_ms && *entity->player_last_ms >= cast.sent_ms) cast.shared = true;
		if (i == 0 && shot.target_watched && !cast.moved && entity->tile != shot.target_tile && now - cast.sent_ms <= static_cast<bot_time>(settings.trace_move_ms))
		{
			cast.moved = true;
			cast.moved_to = entity->tile;
			cast.moved_after_ms = now - cast.sent_ms;
		}
	}
	cast.damage = std::max(cast.damage, damage);
	cast.hits = std::max(cast.hits, hits);
}

void cast_tracker::finish(traced_cast& cast)
{
	cast_observation seen;
	seen.paid = cast.answer == cast_outcome::landed;
	seen.fizzled = cast.answer == cast_outcome::fizzled;
	seen.damage_seen = cast.damage > 0;
	seen.hit_no_damage = cast.hits > 0 && cast.damage == 0;
	seen.killed = cast.killed;
	seen.shared = cast.shared;
	seen.target_dead_before = cast.shot.target_dead_before;
	seen.out_of_range = cast.shot.out_of_range;
	seen.target_moved = cast.moved || cast.gone;
	cast.cause = classify_cast(seen);
	cast.open = false;
	if (cast.answer == cast_outcome::released) cast.answer = cast_outcome::unpaid;
	++m_summary.casts;
	++m_summary.by_cause[cast.cause];
	m_summary.hit_chance_sum += cast.shot.hit_chance;
	m_finished.push_back(cast);
}

void cast_tracker::update(const world_view& view, const magic_settings& settings, bot_time now, std::uint64_t owner)
{
	std::size_t kept = 0;
	for (std::size_t i = 0; i < m_count; ++i)
	{
		traced_cast& cast = m_casts[i];
		const bot_time age = now - cast.sent_ms;
		if (age > stale_after_ms(settings)) continue;
		if (cast.owner != owner && cast.answer == cast_outcome::released) continue;   // its task ended before the answer: not a refusal of this one's
		if (cast.open)
		{
			sample(view, cast, settings, now);
			if (age >= static_cast<bot_time>(settings.trace_window_ms)) cast.open = false;
		}
		const bool answered = cast.answer != cast_outcome::released;
		const bool seen_effect = cast.damage > 0 || cast.killed;
		const bool over = !cast.open || (seen_effect && answered);
		const bool timed_out = age >= static_cast<bot_time>(settings.trace_window_ms) + static_cast<bot_time>(settings.cast_answer_ms);
		if (over && (answered || timed_out))
		{
			finish(cast);
			continue;
		}
		if (kept != i) m_casts[kept] = std::move(cast);
		++kept;
	}
	m_count = kept;
}

std::optional<cast_summary> cast_tracker::take_summary(int every)
{
	if (m_summary.casts < std::max(every, 1)) return std::nullopt;
	const cast_summary taken = m_summary;
	m_summary = cast_summary{};
	return taken;
}

std::string cast_report_line(const traced_cast& cast, std::string_view spell, std::string_view monster, const magic_settings& settings)
{
	const cast_snapshot& shot = cast.shot;
	std::string why;
	switch (cast.cause)
	{
	case cast_cause::already_dead:   why = "target already dead"; break;
	case cast_cause::out_of_range:   why = "aim past the cast range (the server may clamp it)"; break;
	case cast_cause::refused:        why = "refused (no MP fall, no fizzle)"; break;
	case cast_cause::absorbed:       why = "hit seen with no damage (immune or absorbed)"; break;
	case cast_cause::mana_no_damage: why = "mana spent, no damage seen (resisted, or a silent server exit)"; break;
	case cast_cause::target_moved:
		why = cast.moved ? std::format("target moved ({},{} -> {},{}) {} ms after the release", shot.target_tile.x, shot.target_tile.y,
			cast.moved_to.x, cast.moved_to.y, cast.moved_after_ms)
			: std::format("target left view {} ms after the release", cast.moved_after_ms);
		break;
	default: why = std::string(cast_cause_name(cast.cause)); break;
	}
	const std::string target = shot.target_id != 0 ? std::format("{} ({})", monster, shot.target_id) : std::format("a tile ({},{})", shot.aim.x, shot.aim.y);
	return std::format("cast of {} at {} from {} tiles had no effect: {} [aim {},{}, hit chance {:.0f}%, MP {} -> {}, target had taken {} of {} HP, "
		"{} hits {} damage seen in {} ms{}]", spell, target, shot.distance, why, shot.aim.x, shot.aim.y, shot.hit_chance * 100.0, shot.mp_before,
		cast.mp_after, shot.damage_before, shot.hp_max, cast.hits, cast.damage, settings.trace_window_ms,
		shot.in_area > 1 ? std::format(", {} in the area", shot.in_area) : std::string());
}

std::string cast_summary_line(const cast_summary& summary)
{
	const int landed = summary.by_cause[cast_cause::landed] + summary.by_cause[cast_cause::shared];
	const int fizzled = summary.by_cause[cast_cause::fizzled];
	const int refused = summary.by_cause[cast_cause::refused];
	const int paid = summary.casts - fizzled - refused;
	int no_effect = 0;
	std::string causes;
	for (int cause = cast_cause::refused; cause < cast_cause::count; ++cause)
	{
		const int count = summary.by_cause[static_cast<std::size_t>(cause)];
		if (count == 0) continue;
		no_effect += count;
		if (!causes.empty()) causes += ", ";
		causes += std::format("{} {}", cast_cause_name(static_cast<cast_cause::type>(cause)), count);
	}
	const double expected = summary.casts > 0 ? summary.hit_chance_sum / summary.casts * 100.0 : 0.0;
	return std::format("cast trace: {} casts: {} landed ({} of them shared), {} fizzled, {} no effect{}{}; {} of {} paid casts landed, hit chance expected {:.0f}%",
		summary.casts, landed, summary.by_cause[cast_cause::shared], fizzled, no_effect, causes.empty() ? "" : " - ", causes, landed, std::max(paid, 0), expected);
}

} // namespace hb::bot_host
