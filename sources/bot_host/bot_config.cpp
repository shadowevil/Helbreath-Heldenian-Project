// bot_config.cpp: bots.json defaults, generation and parsing (d-151, d-006 pattern).

#include "bot_config.h"
#include "bot_map.h"
#include "game/action/cast_range.h"
#include "log.h"
#include "json.hpp"
#include "net/bot_handshake.h"
#include <algorithm>
#include <cstdint>
#include <format>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace hb::bot_host
{

using ordered_json = nlohmann::ordered_json;

constexpr std::string_view config_file_name = "bots.json";

/// <summary>The behaviour types bots.json starts with; the hoster edits weights, maps and levels.</summary>
/// <tags>bots.json, behaviours, defaults</tags>
static std::vector<behaviour_settings> default_behaviours()
{
	return {
		{"hunter", 35, {"huntzone1", "huntzone2", "huntzone3", "huntzone4", "aresdend1", "elvined1", "middleland"}, 1, 180},
		{"party_hunter", 15, {"middleland", "dglv2", "dglv3"}, 30, 180},
		{"trader", 10, {"aresden", "elvine"}, 1, 180},
		{"shopper", 10, {"aresden", "elvine"}, 1, 180},
		{"banker", 10, {"aresden", "elvine"}, 1, 180},
		{"crusader", 10, {"middleland", "btfield"}, 20, 180},
		{"idler", 10, {"aresden", "elvine"}, 1, 180},
	};
}

/// <summary>The buildings a bot of each town logs out in, the town's farm buildings included (research: no indoor flag, so a curated
/// list; HH-0654, user 2026-12-06: "Farm buildings are ok too, to log out and barracks is not").</summary>
/// <tags>bots.json, logout, buildings, defaults</tags>
static std::map<std::string, std::vector<std::string>> default_town_buildings()
{
	return {
		{"aresden", {"cityhall_1", "cath_1", "wrhus_1", "gshop_1", "bsmith_1", "bsmith_1f", "gshop_1f", "wrhus_1f"}},
		{"elvine", {"cityhall_2", "cath_2", "wrhus_2", "gshop_2", "bsmith_2", "bsmith_2f", "gshop_2f", "wrhus_2f"}},
	};
}

/// <summary>The settings bots.json starts with, and what a key it lacks falls back to.</summary>
/// <tags>bots.json, defaults</tags>
static bot_config default_config()
{
	bot_config config;
	config.behaviours = default_behaviours();
	config.logout.town_buildings = default_town_buildings();
	return config;
}

/// <summary>A range (trait_range, count_range) as bots.json writes it: [min, max].</summary>
template <typename range_type>
static ordered_json range_json(const range_type& range)
{
	return ordered_json::array({range.min, range.max});
}

/// <summary>The personality ranges, trait by trait, in one place for writing and reading.</summary>
/// <tags>bots.json, brain, personality</tags>
template <typename ranges_type, typename visitor>
static void for_each_trait(ranges_type& ranges, visitor&& visit)
{
	visit("caution", ranges.caution);
	visit("sociability", ranges.sociability);
	visit("chattiness", ranges.chattiness);
	visit("greed", ranges.greed);
	visit("curiosity", ranges.curiosity);
	visit("session_minutes", ranges.session_minutes);
	visit("pause_scale", ranges.pause_scale);
	visit("intelligence", ranges.intelligence);
	visit("aggression", ranges.aggression);
}

/// <summary>The wander keys that are range-checked (HH-0688: a wrong turn's shape), in one place for writing, reading and checking:
/// visit(name, field, low, high).</summary>
/// <tags>bots.json, wander, intelligence</tags>
template <typename settings_type, typename visitor>
static void for_each_wander_detour_key(settings_type& s, visitor&& visit)
{
	visit("detour_min_degrees", s.detour_min_degrees, 0, 180);
	visit("detour_max_degrees", s.detour_max_degrees, 0, 180);
	visit("detour_left_chance", s.detour_left_chance, 0.0, 1.0);
	visit("detour_tries", s.detour_tries, 1, 100);
	visit("wrong_turn_slip_mild", s.wrong_turn_slip_mild, 0.0, 5.0);
	visit("wrong_turn_slip_gross", s.wrong_turn_slip_gross, 0.0, 5.0);
}

/// <summary>The intelligence curve keys with their ranges (d-167, HH-0688), in one place for writing, reading and checking: visit(name,
/// field, low, high).</summary>
/// <tags>bots.json, brain, intelligence</tags>
template <typename settings_type, typename visitor>
static void for_each_intelligence_key(settings_type& s, visitor&& visit)
{
	visit("peak_mistake_chance", s.peak_mistake_chance, 0.0, 1.0);
	visit("curve_exponent", s.curve_exponent, 0.1, 10.0);
	visit("size_exponent", s.size_exponent, 0.1, 10.0);
}

/// <summary>The population back-off keys with their ranges (d-167, HH-0758): visit(name, field, low, high).</summary>
/// <tags>bots.json, population, back-off</tags>
template <typename visitor>
static void for_each_backoff_key(population_settings& s, visitor&& visit)
{
	visit("failure_cooldown_ms", s.failure_cooldown_ms, 0, 3600000);
	visit("max_cooldown_steps", s.max_cooldown_steps, 1, 1000);
	visit("task_retry_ms", s.task_retry_ms, 0, 600000);
	visit("task_retry_max_ms", s.task_retry_max_ms, 0, 3600000);
	visit("max_task_failures", s.max_task_failures, 1, 1000);
}

/// <summary>The errand keys with their ranges (d-167), in one place for writing, reading and checking: visit(name, field, low, high).</summary>
/// <tags>bots.json, errands</tags>
template <typename settings_type, typename visitor>
static void for_each_errand_key(settings_type& s, visitor&& visit)
{
	visit("bag_full_free_slots", s.bag_full_free_slots, 0, 50);
	visit("bag_full_weight_share", s.bag_full_weight_share, 0.1, 1.0);
	visit("bag_nearly_full_free_slots", s.bag_nearly_full_free_slots, 0, 50);
	visit("min_sellable_full", s.min_sellable_full, 1, 50);
	visit("min_sellable_nearly_full", s.min_sellable_nearly_full, 1, 50);
	visit("repair_below_share", s.repair_below_share, 0.0, 1.0);
	visit("repair_urgent_share", s.repair_urgent_share, 0.0, 1.0);
	visit("repair_opportunistic_share", s.repair_opportunistic_share, 0.0, 1.0);
	visit("score_bag_full", s.score_bag_full, 0.0, 1.0);
	visit("score_weapon_broken", s.score_weapon_broken, 0.0, 1.0);
	visit("score_out_of_supplies", s.score_out_of_supplies, 0.0, 1.0);
	visit("score_weapon_worn", s.score_weapon_worn, 0.0, 1.0);
	visit("score_upgrade", s.score_upgrade, 0.0, 1.0);
	visit("score_nearly_full", s.score_nearly_full, 0.0, 1.0);
	visit("min_score", s.min_score, 0.0, 1.0);
	visit("spacing_minutes", s.spacing_minutes, 0, 1440);
	visit("urgent_spacing_minutes", s.urgent_spacing_minutes, 0, 1440);
	visit("failure_backoff_minutes", s.failure_backoff_minutes, 0, 1440);
	visit("supplies_spacing_minutes", s.supplies_spacing_minutes, 0, 1440);
	visit("supplies_short_limit", s.supplies_short_limit, 0, 10);
	visit("urgent_check_seconds", s.urgent_check_seconds, 1, 600);
	visit("health_base", s.health_base, 0, 40);
	visit("health_per_caution", s.health_per_caution, 0.0, 40.0);
	visit("mana_base", s.mana_base, 0, 40);
	visit("mana_per_caution", s.mana_per_caution, 0.0, 40.0);
	visit("revitalizing_base", s.revitalizing_base, 0, 40);
	visit("revitalizing_per_caution", s.revitalizing_per_caution, 0.0, 40.0);
	visit("road_potion_extra", s.road_potion_extra, 0, 20);
	visit("restock_health_below", s.restock_health_below, 0, 40);
	visit("restock_cure_below", s.restock_cure_below, 0, 40);
	visit("heal_shop_max_doors", s.heal_shop_max_doors, 0, 20);
	visit("food_base", s.food_base, 0, 40);
	visit("food_per_caution", s.food_per_caution, 0.0, 40.0);
	visit("recall_min_caution", s.recall_min_caution, 0.0, 1.0);
	visit("recall_min_level", s.recall_min_level, 1, 1000);
	visit("recall_count", s.recall_count, 0, 10);
	visit("recall_danger_min", s.recall_danger_min, 0.0, 1.0);
	visit("recall_danger_base", s.recall_danger_base, 0, 10);
	visit("recall_per_danger", s.recall_per_danger, 0.0, 10.0);
	visit("recall_per_caution", s.recall_per_caution, 0.0, 10.0);
	visit("recall_level_step", s.recall_level_step, 1, 1000);
	visit("recall_danger_max", s.recall_danger_max, 0, 10);
	visit("recall_gold_share", s.recall_gold_share, 0.0, 1.0);
	visit("recall_ranged_range", s.recall_ranged_range, 1, 30);
	visit("score_no_potions", s.score_no_potions, 0.0, 1.0);
	visit("keep_supplies_factor", s.keep_supplies_factor, 1.0, 10.0);
	visit("free_slots_after_buying", s.free_slots_after_buying, 0, 50);
	visit("weapon_budget_share", s.weapon_budget_share, 0.0, 1.0);
	visit("weapon_budget_greed_cut", s.weapon_budget_greed_cut, 0.0, 1.0);
	visit("armour_budget_share", s.armour_budget_share, 0.0, 1.0);
	visit("upgrade_margin", s.upgrade_margin, 1.0, 10.0);
	visit("pocket_gold_base", s.pocket_gold_base, 0, 1000000);
	visit("pocket_gold_per_level", s.pocket_gold_per_level, 0, 100000);
	visit("deposit_min_base", s.deposit_min_base, 0, 1000000);
	visit("deposit_min_thrift", s.deposit_min_thrift, 0, 1000000);
	visit("max_sell_batches", s.max_sell_batches, 1, 10);
	visit("max_bank_items", s.max_bank_items, 0, 50);
	visit("max_withdraw_items", s.max_withdraw_items, 0, 20);
	visit("withdraw_free_slots", s.withdraw_free_slots, 0, 50);
	visit("browse_min_ms", s.browse_min_ms, 0, 60000);
	visit("browse_max_ms", s.browse_max_ms, 0, 60000);
	visit("action_min_ms", s.action_min_ms, 0, 60000);
	visit("action_max_ms", s.action_max_ms, 0, 60000);
	visit("answer_timeout_ms", s.answer_timeout_ms, 1000, 60000);
	visit("keeper_search_tries", s.keeper_search_tries, 0, 10);
	visit("keeper_wait_ms", s.keeper_wait_ms, 500, 30000);
	visit("walk_in_min_tiles", s.walk_in_min_tiles, 1, 15);
	visit("walk_in_max_tiles", s.walk_in_max_tiles, 1, 15);
	visit("approach_min_tiles", s.approach_min_tiles, 1, 8);
	visit("approach_max_tiles", s.approach_max_tiles, 1, 8);
	visit("task_timeout_minutes", s.task_timeout_minutes, 1, 240);
	visit("starving_hunger", s.starving_hunger, 0, 100);
	visit("score_starving", s.score_starving, 0.0, 1.0);
	visit("food_hunger_target", s.food_hunger_target, 0, 100);
	visit("supply_keep_gold", s.supply_keep_gold, 0, 1000000);
	visit("restock_slip_mild", s.restock_slip_mild, 0.0, 1.0);
	visit("restock_slip_gross", s.restock_slip_gross, 0.0, 1.0);
}

/// <summary>The loot keys with their ranges (d-167, HH-0734), in one place for writing, reading and checking: visit(name, field, low,
/// high). special_items, a list, is read on its own.</summary>
/// <tags>bots.json, loot</tags>
template <typename settings_type, typename visitor>
static void for_each_loot_key(settings_type& s, visitor&& visit)
{
	visit("sell_bar_per_stone", s.sell_bar_per_stone, 0.0, 1000.0);
	visit("reserve_base", s.reserve_base, 0, 50);
	visit("reserve_span", s.reserve_span, 0, 50);
	visit("light_load_share", s.light_load_share, 0.0, 1.0);
	visit("min_sale_gold", s.min_sale_gold, 0, 1000000);
	visit("equip_upgrades", s.equip_upgrades, false, true);
	visit("weapon_margin", s.weapon_margin, 1.0, 10.0);
	visit("armour_margin", s.armour_margin, 1.0, 10.0);
	visit("upgrade_min_skill_share", s.upgrade_min_skill_share, 0.0, 1.0);
	visit("exp_bonus_weight", s.exp_bonus_weight, 0.0, 1.0);
	visit("gold_bonus_weight", s.gold_bonus_weight, 0.0, 1.0);
	visit("hit_prob_weight", s.hit_prob_weight, 0.0, 1.0);
	visit("defense_ratio_weight", s.defense_ratio_weight, 0.0, 1.0);
	visit("poison_resistance_weight", s.poison_resistance_weight, 0.0, 1.0);
	visit("magic_resistance_weight", s.magic_resistance_weight, 0.0, 1.0);
	visit("physical_absorb_weight", s.physical_absorb_weight, 0.0, 1.0);
	visit("magic_absorb_weight", s.magic_absorb_weight, 0.0, 1.0);
	visit("hp_recovery_weight", s.hp_recovery_weight, 0.0, 1.0);
	visit("sp_recovery_weight", s.sp_recovery_weight, 0.0, 1.0);
	visit("mp_recovery_weight", s.mp_recovery_weight, 0.0, 1.0);
	visit("combo_damage_weight", s.combo_damage_weight, 0.0, 1.0);
	visit("sharp_weight", s.sharp_weight, 0.0, 3.0);
	visit("ancient_weight", s.ancient_weight, 0.0, 3.0);
	visit("special_weight", s.special_weight, 0.0, 10.0);
	visit("keep_rare_min_price", s.keep_rare_min_price, 0, 1000000);
	visit("keep_rare_armour_min_price", s.keep_rare_armour_min_price, 0, 1000000);
	visit("critical_weight", s.critical_weight, 0.0, 1.0);
	visit("poisoning_weight", s.poisoning_weight, 0.0, 1.0);
	visit("agile_weight", s.agile_weight, 0.0, 1.0);
	visit("strong_weight", s.strong_weight, 0.0, 1.0);
	visit("light_weight", s.light_weight, 0.0, 1.0);
	visit("mana_converting_weight", s.mana_converting_weight, 0.0, 1.0);
	visit("crit_chance_weight", s.crit_chance_weight, 0.0, 1.0);
	visit("special_max_carried", s.special_max_carried, 0, 50);
	visit("left_memory_seconds", s.left_memory_seconds, 0, 3600);
	visit("free_gold_detour_tiles", s.free_gold_detour_tiles, 0, 12);
	visit("free_gold_player_radius", s.free_gold_player_radius, 0, 12);
	visit("free_gold_grace_seconds", s.free_gold_grace_seconds, 0, 3600);
	visit("free_gold_retry_seconds", s.free_gold_retry_seconds, 30, 3600);
}

/// <summary>The magic keys with their ranges (d-167, HH-0668), in one place for writing, reading and checking: visit(name, field, low,
/// high). learn_order, a list, is read on its own.</summary>
/// <tags>bots.json, magic</tags>
template <typename settings_type, typename visitor>
static void for_each_magic_key(settings_type& s, visitor&& visit)
{
	visit("min_cast_chance", s.min_cast_chance, 0.0, 1.0);
	visit("learn_gold_reserve", s.learn_gold_reserve, 0, 1000000);
	visit("score_learn_spell", s.score_learn_spell, 0.0, 1.0);
	visit("study_backoff_minutes", s.study_backoff_minutes, 0, 1440);
	// fixed: the cast range's rows down (its shortest side), the farthest a cast reaches in every direction
	constexpr int cast_distance_limit = hb::shared::action::cast_range::rows_down;
	visit("cast_distance_min", s.cast_distance_min, 1, cast_distance_limit);
	visit("cast_distance_max", s.cast_distance_max, 1, cast_distance_limit);
	visit("release_jitter_min_ms", s.release_jitter_min_ms, 0, 5000);
	visit("release_jitter_max_ms", s.release_jitter_max_ms, 0, 5000);
	visit("release_gap_ms", s.release_gap_ms, 1100, 10000);
	visit("dry_cast_hits", s.dry_cast_hits, 1, 50);
	visit("kite_slack_tiles", s.kite_slack_tiles, 0, 5);
	visit("max_failed_casts", s.max_failed_casts, 1, 100);
	visit("cast_backoff_seconds", s.cast_backoff_seconds, 0, 3600);
	visit("kite_after_interrupts", s.kite_after_interrupts, 0, 20);
	visit("kite_tiles", s.kite_tiles, 1, 8);
	visit("interrupt_window_casts", s.interrupt_window_casts, 1, 100);
	visit("interrupt_prior_share", s.interrupt_prior_share, 0.0, 1.0);
	visit("interrupt_prior_casts", s.interrupt_prior_casts, 0, 100);
	visit("interrupt_back_off_share", s.interrupt_back_off_share, 0.0, 1.0);
	visit("interrupt_back_off_tiles", s.interrupt_back_off_tiles, 0, 5);
	visit("closing_tiles_per_second", s.closing_tiles_per_second, 0.0, 10.0);
	visit("precast_step_back_max", s.precast_step_back_max, 0, 20);
	visit("cut_off_interrupts", s.cut_off_interrupts, 0, 20);
	visit("cut_off_weapon_seconds", s.cut_off_weapon_seconds, 1, 300);
	visit("no_attack_exit_tiles", s.no_attack_exit_tiles, 2, 20);
	visit("no_attack_exit_max", s.no_attack_exit_max, 1, 10);
	visit("min_landed_share", s.min_landed_share, 0.05, 1.0);
	visit("area_spells", s.area_spells, false, true);
	visit("area_clearance_tiles", s.area_clearance_tiles, 0, 5);
	visit("area_min_gain", s.area_min_gain, 1.0, 10.0);
	visit("area_min_targets", s.area_min_targets, 2, 50);
	visit("area_cast_distance_min", s.area_cast_distance_min, 1, cast_distance_limit);
	visit("resume_casting_mp_share", s.resume_casting_mp_share, 0.0, 1.0);
	visit("melee_below_casts", s.melee_below_casts, 0, 20);
	visit("wait_for_mana", s.wait_for_mana, false, true);
	visit("mana_wait_max_seconds", s.mana_wait_max_seconds, 0, 1800);
	visit("loadout_check_ms", s.loadout_check_ms, 500, 60000);
	visit("melee_linger_seconds", s.melee_linger_seconds, 0, 600);
	visit("spot_mana_cover", s.spot_mana_cover, 0.0, 1.0);
	visit("server_min_hit_ratio", s.server_min_hit_ratio, 0, 100);
	visit("server_max_hit_ratio", s.server_max_hit_ratio, 0, 100);
	visit("precast_answer_ms", s.precast_answer_ms, 500, 30000);
	visit("cast_answer_ms", s.cast_answer_ms, 300, 10000);
	visit("hands_answer_ms", s.hands_answer_ms, 300, 10000);
	visit("trace_casts", s.trace_casts, false, true);
	visit("trace_window_ms", s.trace_window_ms, 300, 20000);
	visit("trace_move_ms", s.trace_move_ms, 50, 5000);
	visit("trace_tracked_casts", s.trace_tracked_casts, 1, 8);
	visit("trace_summary_casts", s.trace_summary_casts, 2, 1000);
	visit("heal_below_hp_share", s.heal_below_hp_share, 0.0, 1.0);
	visit("heal_mp_reserve_casts", s.heal_mp_reserve_casts, 0, 20);
	visit("stamina_cast_sp_share", s.stamina_cast_sp_share, 0.0, 1.0);
	visit("stamina_cast_mana_floor", s.stamina_cast_mana_floor, 0.0, 1.0);
	visit("stamina_retry_seconds", s.stamina_retry_seconds, 0, 600);
	visit("shield_threat_share", s.shield_threat_share, 0.0, 5.0);
	visit("shield_min_fight_seconds", s.shield_min_fight_seconds, 0, 600);
	visit("shield_retry_max", s.shield_retry_max, 0, 20);
	visit("protect_mp_reserve_casts", s.protect_mp_reserve_casts, 0, 20);
	visit("recall_spell", s.recall_spell, false, true);
	visit("recall_jitter_max_ms", s.recall_jitter_max_ms, 0, 10000);
	visit("mana_weight", s.mana_weight, 0.0, 10.0);
	visit("thrift_below_cover", s.thrift_below_cover, 0.0, 100.0);
	visit("pit_tactic", s.pit_tactic, false, true);
	visit("pit_min_group", s.pit_min_group, 2, 20);
	visit("pit_group_radius_tiles", s.pit_group_radius_tiles, 1, 10);
	visit("pit_max_pack_base", s.pit_max_pack_base, 1, 20);
	visit("pit_max_pack_per_caution", s.pit_max_pack_per_caution, 0.0, 20.0);
	visit("pit_max_pack_min", s.pit_max_pack_min, 1, 20);
	visit("pit_tag_casts", s.pit_tag_casts, 0, 10);
	visit("pit_gap_tiles", s.pit_gap_tiles, 2, 10);
	visit("pit_closing_tiles_per_second", s.pit_closing_tiles_per_second, 0.1, 10.0);
	visit("pit_release_tiles", s.pit_release_tiles, 1, 8);
	visit("pit_hold_max_ms", s.pit_hold_max_ms, 0, 10000);
	visit("pit_walk_slack_tiles", s.pit_walk_slack_tiles, 0, 6);
	visit("pit_walk_fail_max", s.pit_walk_fail_max, 1, 10);
	visit("pit_min_sp", s.pit_min_sp, 0, 500);
	visit("pit_run_inside_tiles", s.pit_run_inside_tiles, 0, 10);
	visit("pit_enter_sp_share", s.pit_enter_sp_share, 0.0, 1.0);
	visit("pit_idle_end_ms", s.pit_idle_end_ms, 500, 60000);
	visit("pit_max_seconds", s.pit_max_seconds, 10, 1800);
	visit("pit_retry_seconds", s.pit_retry_seconds, 0, 3600);
	visit("pit_enter_hp_share", s.pit_enter_hp_share, 0.0, 1.0);
	visit("pit_enter_potions", s.pit_enter_potions, 0, 50);
	visit("pit_min_area_casts", s.pit_min_area_casts, 0, 50);
	visit("pit_kill_share", s.pit_kill_share, 0.0, 2.0);
	visit("pit_max_threat_share", s.pit_max_threat_share, 0.0, 5.0);
	visit("pit_bail_hp_share", s.pit_bail_hp_share, 0.0, 1.0);
	visit("pit_bail_adjacent", s.pit_bail_adjacent, 1, 8);
	visit("pit_bail_interrupts", s.pit_bail_interrupts, 1, 20);
	visit("pit_bail_floor_share", s.pit_bail_floor_share, 0.0, 1.0);
	visit("pit_slip_stack_max", s.pit_slip_stack_max, 1, 10);
	visit("pit_slip_gap_tiles_max", s.pit_slip_gap_tiles_max, 1, 5);
	visit("pit_slip_bail_mild", s.pit_slip_bail_mild, 0.0, 1.0);
	visit("pit_slip_bail_gross", s.pit_slip_bail_gross, 0.0, 1.0);
	visit("melee_linger_slip_mild", s.melee_linger_slip_mild, 0.0, 10.0);
	visit("melee_linger_slip_gross", s.melee_linger_slip_gross, 0.0, 10.0);
}

/// <summary>The travel keys with their ranges (d-167, HH-0669), in one place for writing, reading and checking: visit(name, field, low,
/// high). avoid_maps, a list, is read on its own.</summary>
/// <tags>bots.json, travel</tags>
template <typename settings_type, typename visitor>
static void for_each_travel_key(settings_type& s, visitor&& visit)
{
	visit("cell_tiles", s.cell_tiles, 20, 200);
	visit("min_cell_walkable_share", s.min_cell_walkable_share, 0.0, 1.0);
	visit("spot_reach_tiles", s.spot_reach_tiles, 0, 100);
	visit("search_seconds", s.search_seconds, 1.0, 600.0);
	visit("min_search_seconds", s.min_search_seconds, 0.5, 600.0);
	visit("max_search_seconds", s.max_search_seconds, 0.5, 3600.0);
	visit("prior_weight_seconds", s.prior_weight_seconds, 1, 86400);
	visit("learn_window_seconds", s.learn_window_seconds, 600, 864000);
	visit("curiosity_weight", s.curiosity_weight, 0.0, 10.0);
	visit("door_penalty", s.door_penalty, 0.0, 5.0);
	visit("current_map_bonus", s.current_map_bonus, 1.0, 10.0);
	visit("home_farm_bonus", s.home_farm_bonus, 1.0, 10.0);
	visit("last_spot_bonus", s.last_spot_bonus, 1.0, 10.0);
	visit("stay_bonus_fade_level", s.stay_bonus_fade_level, 2, 1000);
	visit("stay_bonus_floor_share", s.stay_bonus_floor_share, 0.0, 1.0);
	visit("log_plan_ranking", s.log_plan_ranking, false, true);
	visit("crowd_spot_players", s.crowd_spot_players, 1, 100);
	visit("crowd_penalty", s.crowd_penalty, 0.0, 3.0);
	visit("max_danger_share", s.max_danger_share, 0.0, 1.0);
	visit("danger_caution_base", s.danger_caution_base, 1.0, 3.0);
	visit("no_potion_danger_factor", s.no_potion_danger_factor, 0.0, 1.0);
	visit("road_potion_sp_share", s.road_potion_sp_share, 0.0, 1.0);
	visit("road_potion_min_tiles", s.road_potion_min_tiles, 0, 1000);
	visit("road_potion_keep", s.road_potion_keep, 0, 20);
	visit("spot_max_hit_share", s.spot_max_hit_share, 0.0, 1.0);
	visit("spot_max_kill_risk", s.spot_max_kill_risk, 0.0, 1.0);
	visit("spot_gate_min_level", s.spot_gate_min_level, 1, 200);
	visit("spot_strong_kind_share", s.spot_strong_kind_share, 0.0, 1.0);
	visit("map_max_danger_share", s.map_max_danger_share, 0.0, 1.0);
	visit("map_caster_rule", s.map_caster_rule, false, true);
	visit("map_killer_min_danger", s.map_killer_min_danger, 0.0, 2.0);
	visit("map_refused_min_share", s.map_refused_min_share, 0.0, 1.0);
	visit("map_refused_below_level", s.map_refused_below_level, 0, 200);
	visit("dummy_max_level", s.dummy_max_level, 1, 50);
	visit("spot_tie_share", s.spot_tie_share, 0.0, 0.5);
	visit("death_map_kind_share", s.death_map_kind_share, 0.0, 2.0);
	visit("death_map_share", s.death_map_share, 0.0, 1.0);
	visit("death_route_share", s.death_route_share, 0.0, 2.0);
	visit("death_level_band", s.death_level_band, 0, 200);
	visit("death_old_level_share", s.death_old_level_share, 0.0, 1.0);
	visit("death_memory_seconds", s.death_memory_seconds, 60.0, 864000.0);
	visit("death_reach_tiles", s.death_reach_tiles, 0, 100);
	visit("killer_kind_share", s.killer_kind_share, 0.0, 2.0);
	visit("min_death_weight", s.min_death_weight, 0.0, 1.0);
	visit("max_deaths_kept", s.max_deaths_kept, 1, 1000);
	visit("danger_factor_base", s.danger_factor_base, 0.0, 1000.0);
	visit("danger_factor_per_caution", s.danger_factor_per_caution, 0.0, 1000.0);
	visit("door_cost", s.door_cost, 0, 100);
	visit("monster_map_cost", s.monster_map_cost, 0, 1000);
	visit("max_route_failures", s.max_route_failures, 1, 20);
	visit("route_retry_ms", s.route_retry_ms, 100, 60000);
	visit("danger_weight", s.danger_weight, 0.0, 20.0);
	visit("bad_end_weight", s.bad_end_weight, 0.0, 20.0);
	visit("bad_end_seconds", s.bad_end_seconds, 0, 3600);
	visit("bad_end_hp_share", s.bad_end_hp_share, 0.0, 1.0);
	visit("bad_end_pack_breaks", s.bad_end_pack_breaks, 1, 100);
	visit("bad_end_flight_share", s.bad_end_flight_share, 0.0, 1.0);
	visit("level_band_margin", s.level_band_margin, 0, 20);
	visit("unreachable_seconds", s.unreachable_seconds, 0, 86400);
	visit("route_flee_books_map", s.route_flee_books_map, false, true);
	visit("route_shun", s.route_shun, false, true);
	visit("route_shun_spawn_margin", s.route_shun_spawn_margin, 0, 30);
	visit("route_shun_death_tiles", s.route_shun_death_tiles, 0, 30);
	visit("route_shun_killer_min_danger", s.route_shun_killer_min_danger, 0.0, 2.0);
	visit("route_shun_sight_tiles", s.route_shun_sight_tiles, 0, 20);
	visit("route_shun_expansions", s.route_shun_expansions, 1000, 200000);
	visit("route_shun_area_factor", s.route_shun_area_factor, 0.1, 10.0);
	visit("route_shun_fail_seconds", s.route_shun_fail_seconds, 0, 3600);
	visit("route_shun_drop_tiers", s.route_shun_drop_tiers, false, true);
	visit("route_shun_max_stretch", s.route_shun_max_stretch, 1.0, 5.0);
	visit("route_shun_slack_tiles", s.route_shun_slack_tiles, 0, 200);
	visit("route_shun_refresh_ms", s.route_shun_refresh_ms, 100, 10000);
	visit("deep_free_doors", s.deep_free_doors, 0, 20);
	visit("deep_fight_potions", s.deep_fight_potions, 0, 50);
	visit("deep_potions_per_door", s.deep_potions_per_door, 0, 50);
	visit("deep_min_hunger", s.deep_min_hunger, 0, 100);
	visit("deep_walk_seconds_per_door", s.deep_walk_seconds_per_door, 0, 3600);
	visit("deep_timeout_share", s.deep_timeout_share, 0.0, 1.0);
	visit("deep_leave_potions", s.deep_leave_potions, 0, 50);
	visit("deep_leave_hunger", s.deep_leave_hunger, 0, 100);
	visit("drain_check_seconds", s.drain_check_seconds, 1, 600);
	visit("deep_recall_on_leave", s.deep_recall_on_leave, false, true);
	visit("recall_wait_ms", s.recall_wait_ms, 1000, 60000);
	visit("william", s.william, false, true);
	visit("william_gold_reserve", s.william_gold_reserve, 0, 100000000);
	visit("william_door_cost", s.william_door_cost, 0, 100);
	visit("william_min_saving", s.william_min_saving, 0, 100);
	visit("william_answer_ms", s.william_answer_ms, 1000, 60000);
	visit("william_backoff_minutes", s.william_backoff_minutes, 0, 1440);
}

/// <summary>The pack keys with their ranges (d-167, HH-0686), in one place for writing, reading and checking: visit(name, field, low,
/// high).</summary>
/// <tags>bots.json, hunt, pack</tags>
template <typename settings_type, typename visitor>
static void for_each_pack_key(settings_type& s, visitor&& visit)
{
	visit("max_adjacent_base", s.max_adjacent_base, 0.5, 8.0);
	visit("max_adjacent_per_caution", s.max_adjacent_per_caution, 0.0, 8.0);
	visit("back_off_min_threat_share", s.back_off_min_threat_share, 0.0, 5.0);
	visit("back_off_min_tiles", s.back_off_min_tiles, 1, 8);
	visit("back_off_max_tiles", s.back_off_max_tiles, 1, 10);
	visit("back_off_cooldown_ms", s.back_off_cooldown_ms, 500, 60000);
	visit("hold_ms", s.hold_ms, 500, 20000);
	visit("closing_radius_tiles", s.closing_radius_tiles, 1, 13);
	visit("closing_memory_ms", s.closing_memory_ms, 200, 10000);
	visit("closing_min_steps", s.closing_min_steps, 1, 10);
	visit("neighbour_radius_tiles", s.neighbour_radius_tiles, 1, 10);
	visit("idle_neighbour_weight", s.idle_neighbour_weight, 0.0, 1.0);
	visit("edge_weight", s.edge_weight, 0.0, 10.0);
	visit("disengage_base", s.disengage_base, 1.0, 20.0);
	visit("disengage_per_caution", s.disengage_per_caution, 0.0, 20.0);
	visit("disengage_min_threat_share", s.disengage_min_threat_share, 0.0, 5.0);
	visit("disengage_tiles", s.disengage_tiles, 3, 20);
	visit("disengage_clear_tiles", s.disengage_clear_tiles, 0, 13);
	visit("disengage_cooldown_ms", s.disengage_cooldown_ms, 1000, 120000);
	visit("disengage_leave_count", s.disengage_leave_count, 1, 20);
	visit("disengage_window_seconds", s.disengage_window_seconds, 10, 3600);
	visit("summary_seconds", s.summary_seconds, 10, 86400);
	visit("box_in_free_sides", s.box_in_free_sides, 0, 7);
	visit("box_in_min_adjacent", s.box_in_min_adjacent, 1, 8);
	visit("back_off_slip_mild", s.back_off_slip_mild, 0.0, 5.0);
	visit("back_off_slip_gross", s.back_off_slip_gross, 0.0, 5.0);
	visit("box_in_slip_mild", s.box_in_slip_mild, 0.0, 5.0);
	visit("box_in_slip_gross", s.box_in_slip_gross, 0.0, 5.0);
	visit("leave_cooldown_ms", s.leave_cooldown_ms, 1000, 600000);
	visit("leave_cooldown_pack_ms", s.leave_cooldown_pack_ms, 1000, 600000);
	visit("boxed_recall_seconds", s.boxed_recall_seconds, 0, 600);
	visit("ring_walk_hold_ms", s.ring_walk_hold_ms, 0, 30000);
	visit("ring_walk_stall_ms", s.ring_walk_stall_ms, 100, 10000);
}

/// <summary>The hunt keys with their ranges (d-167, HH-0670), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, hunt</tags>
template <typename settings_type, typename visitor>
static void for_each_hunt_key(settings_type& s, visitor&& visit)
{
	visit("sheathe_between_fights", s.sheathe_between_fights, false, true);
	visit("sheathe_idle_ms", s.sheathe_idle_ms, 500, 120000);
	visit("sheathe_share", s.sheathe_share, 0.0, 1.0);
	visit("detour_from_spot_tiles", s.detour_from_spot_tiles, 0, 500);
	visit("detour_value_floor", s.detour_value_floor, 0.0, 1.0);
	visit("detour_shun_tiles", s.detour_shun_tiles, 0, 30);
	visit("view_edge_tiles", s.view_edge_tiles, 0, 5);
	visit("lost_place_tiles", s.lost_place_tiles, 0, 20);
	visit("lost_place_cooldown_ms", s.lost_place_cooldown_ms, 0, 600000);
	visit("lost_loop_count", s.lost_loop_count, 2, 50);
	visit("lost_loop_window_ms", s.lost_loop_window_ms, 5000, 600000);
	visit("flee_walk_max_tiles", s.flee_walk_max_tiles, 10, 100);
	visit("chaser_late_ms", s.chaser_late_ms, 0, 2500);
	visit("chaser_slip_mild", s.chaser_slip_mild, 0.0, 5.0);
	visit("chaser_slip_gross", s.chaser_slip_gross, 0.0, 5.0);
	visit("defend_retreat_tiles", s.defend_retreat_tiles, 6, 30);
	visit("unbeatable_hitter_escape", s.unbeatable_hitter_escape, false, true);
	visit("unbeatable_hits_before_escape", s.unbeatable_hits_before_escape, 1, 10);
	visit("unbeatable_hit_window_ms", s.unbeatable_hit_window_ms, 3000, 120000);
	visit("unbeatable_slip_max_hits", s.unbeatable_slip_max_hits, 1, 10);
	visit("travel_hit_grace_ms", s.travel_hit_grace_ms, 0, 3000);
	visit("leash_tiles", s.leash_tiles, 0, 200);
	visit("leash_recentre_losses", s.leash_recentre_losses, 1, 20);
	visit("contest_tiles", s.contest_tiles, 0, 12);
	visit("contest_active_ms", s.contest_active_ms, 0, 300000);
	visit("crowd_players", s.crowd_players, 1, 50);
	visit("crowd_radius_tiles", s.crowd_radius_tiles, 1, 20);
	visit("dawdle_min_ms", s.dawdle_min_ms, 0, 60000);
	visit("dawdle_max_ms", s.dawdle_max_ms, 0, 60000);
	visit("dawdle_slip_mild", s.dawdle_slip_mild, 0.0, 5.0);
	visit("dawdle_slip_gross", s.dawdle_slip_gross, 0.0, 5.0);
	visit("unkillable_damage_share", s.unkillable_damage_share, 0.0, 10.0);
	visit("unkillable_zero_damage_attacks", s.unkillable_zero_damage_attacks, 0, 100);
	visit("min_damage_over_regen", s.min_damage_over_regen, 0.0, 10.0);
	visit("regen_check_seconds", s.regen_check_seconds, 1, 120);
	visit("critical_strikes", s.critical_strikes, false, true);
	visit("critical_reserve", s.critical_reserve, 0, 20);
	visit("critical_kill_seconds", s.critical_kill_seconds, 0.0, 600.0);
	visit("critical_hp", s.critical_hp, 0, 100000);
	visit("critical_risk", s.critical_risk, 0.0, 1.0);
	visit("critical_easy_swings", s.critical_easy_swings, 0, 50);
	visit("critical_emergency_hp_share", s.critical_emergency_hp_share, 0.0, 1.0);
}

/// <summary>The escape keys with their ranges (d-167, HH-0693), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, survival, escape</tags>
template <typename settings_type, typename visitor>
static void for_each_escape_key(settings_type& s, visitor&& visit)
{
	visit("attacker_memory_ms", s.attacker_memory_ms, 500, 15000);
	visit("leg_retry_ms", s.leg_retry_ms, 50, 5000);
	visit("burst_lookahead_rounds", s.burst_lookahead_rounds, 0.0, 5.0);
	visit("burst_round_ms", s.burst_round_ms, 300, 3000);
	visit("burst_window_ms", s.burst_window_ms, 500, 10000);
	visit("burst_min_share", s.burst_min_share, 0.01, 1.0);
	visit("burst_min_hits", s.burst_min_hits, 1, 16);
	visit("burst_slip_mild", s.burst_slip_mild, 0.0, 1.0);
	visit("burst_slip_gross", s.burst_slip_gross, 0.0, 1.0);
	visit("late_use_slip_mild", s.late_use_slip_mild, 0.0, 10.0);
	visit("late_use_slip_gross", s.late_use_slip_gross, 0.0, 10.0);
	visit("burst_threat_weight", s.burst_threat_weight, 0.0, 2.0);
	visit("burst_closing_weight", s.burst_closing_weight, 0.0, 2.0);
	visit("cast_hit_radius_tiles", s.cast_hit_radius_tiles, 0, 3);
	visit("leg_shun_max_tiles", s.leg_shun_max_tiles, 0, 15);
	visit("door_flight_max_tiles", s.door_flight_max_tiles, 0, 40);
	visit("door_flight_seconds", s.door_flight_seconds, 2, 120);
	visit("door_flight_stall_ms", s.door_flight_stall_ms, 500, 10000);
	visit("drink_potions", s.drink_potions, 0, 5);
	visit("drink_flee_share", s.drink_flee_share, 0.0, 1.0);
	visit("drink_floor_share", s.drink_floor_share, 0.0, 1.0);
	visit("cure_quick", s.cure_quick, false, true);
	visit("drink_to_rest", s.drink_to_rest, false, true);
	visit("resume_margin", s.resume_margin, 0.0, 0.5);
	visit("rest_safe_tiles", s.rest_safe_tiles, 4, 40);
	visit("rest_haven_seconds", s.rest_haven_seconds, 10, 600);
	visit("rest_defend_min_share", s.rest_defend_min_share, 0.0, 1.0);
	visit("rest_reflee_max", s.rest_reflee_max, 0, 10);
	visit("rest_max_seconds", s.rest_max_seconds, 5, 600);
	visit("rest_pause_seconds", s.rest_pause_seconds, 0, 1800);
	visit("rest_shop_tiles", s.rest_shop_tiles, 0, 1000);
	visit("recall_lock_ms", s.recall_lock_ms, 1000, 60000);
	visit("recall_try_max_ms", s.recall_try_max_ms, 500, 30000);
	visit("recall_lock_wait_max_ms", s.recall_lock_wait_max_ms, 0, 30000);
	visit("potion_hp_base", s.potion_hp_base, 0.0, 1.0);
	visit("potion_hp_per_caution", s.potion_hp_per_caution, 0.0, 1.0);
	visit("flee_hp_base", s.flee_hp_base, 0.0, 1.0);
	visit("flee_hp_per_caution", s.flee_hp_per_caution, 0.0, 1.0);
	visit("rest_below_hp_base", s.rest_below_hp_base, 0.0, 1.0);
	visit("rest_below_hp_per_caution", s.rest_below_hp_per_caution, 0.0, 1.0);
	visit("rest_until_hp_base", s.rest_until_hp_base, 0.0, 1.0);
	visit("rest_until_hp_per_caution", s.rest_until_hp_per_caution, 0.0, 1.0);
	visit("logout_hp_base", s.logout_hp_base, 0.0, 1.0);
	visit("logout_hp_per_caution", s.logout_hp_per_caution, 0.0, 1.0);
	visit("mana_share", s.mana_share, 0.0, 1.0);
	visit("stamina_share", s.stamina_share, 0.0, 1.0);
	visit("eat_hunger_base", s.eat_hunger_base, 0, 100);
	visit("eat_hunger_per_caution", s.eat_hunger_per_caution, 0, 100);
	visit("fight_wound_threat_multiple", s.fight_wound_threat_multiple, 0.0, 10.0);
	visit("scratch_potion_share", s.scratch_potion_share, 0.0, 1.0);
	visit("quick_reaction_min_ms", s.quick_reaction_min_ms, 0, 5000);
	visit("quick_reaction_max_ms", s.quick_reaction_max_ms, 0, 5000);
	visit("calm_reaction_min_ms", s.calm_reaction_min_ms, 0, 10000);
	visit("calm_reaction_max_ms", s.calm_reaction_max_ms, 0, 10000);
	visit("pause_scale_min", s.pause_scale_min, 0.1, 10.0);
	visit("pause_scale_max", s.pause_scale_max, 0.1, 10.0);
	visit("after_use_min_ms", s.after_use_min_ms, 0, 5000);
	visit("after_use_max_ms", s.after_use_max_ms, 0, 5000);
	visit("use_answer_timeout_ms", s.use_answer_timeout_ms, 500, 30000);
	visit("refusal_backoff_min_s", s.refusal_backoff_min_s, 0, 600);
	visit("refusal_backoff_max_s", s.refusal_backoff_max_s, 0, 600);
	visit("escape_cooldown_ms", s.escape_cooldown_ms, 0, 600000);
	visit("escape_min_rest_ms", s.escape_min_rest_ms, 0, 600000);
}

/// <summary>The idle keys with their ranges (d-167, HH-0728), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, idle</tags>
template <typename settings_type, typename visitor>
static void for_each_idle_key(settings_type& s, visitor&& visit)
{
	visit("log_seconds", s.log_seconds, 1, 3600);
}

/// <summary>The stats keys with their ranges (d-167, HH-0733), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, stats</tags>
template <typename settings_type, typename visitor>
static void for_each_stats_key(settings_type& s, visitor&& visit)
{
	visit("spend_grace_seconds", s.spend_grace_seconds, 0, 3600);
	visit("refusal_retry_seconds", s.refusal_retry_seconds, 1, 3600);
	visit("refusal_slow_after", s.refusal_slow_after, 1, 1000);
	visit("refusal_slow_seconds", s.refusal_slow_seconds, 1, 3600);
	visit("spend_after_level_up_min_ms", s.spend_after_level_up_min_ms, 0, 600000);
	visit("spend_after_level_up_max_ms", s.spend_after_level_up_max_ms, 0, 600000);
	visit("spend_after_login_min_ms", s.spend_after_login_min_ms, 0, 600000);
	visit("spend_after_login_max_ms", s.spend_after_login_max_ms, 0, 600000);
	visit("spend_between_batches_min_ms", s.spend_between_batches_min_ms, 0, 600000);
	visit("spend_between_batches_max_ms", s.spend_between_batches_max_ms, 0, 600000);
	visit("quiet_after_hit_ms", s.quiet_after_hit_ms, 0, 600000);
	visit("stat_answer_timeout_ms", s.stat_answer_timeout_ms, 1000, 120000);
}

/// <summary>The hazard keys with their ranges (d-167, HH-0695), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, survival, hazard</tags>
template <typename settings_type, typename visitor>
static void for_each_hazard_key(settings_type& s, visitor&& visit)
{
	visit("margin_tiles", s.margin_tiles, 0, 10);
	visit("keep_out_of_notice", s.keep_out_of_notice, false, true);
	visit("closing_buffer_tiles", s.closing_buffer_tiles, 0, 10);
	visit("flee_slack_tiles", s.flee_slack_tiles, 0, 10);
	visit("step_aside_cooldown_ms", s.step_aside_cooldown_ms, 1000, 120000);
	visit("through_zone_refusal_ms", s.through_zone_refusal_ms, 1000, 600000);
	visit("max_door_waits", s.max_door_waits, 1, 600);
	visit("reach_slip_mild", s.reach_slip_mild, 0.0, 10.0);
}

/// <summary>The risk keys with their ranges (d-167, HH-0788, HH-0791), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, risk, threat memory</tags>
template <typename settings_type, typename visitor>
static void for_each_risk_key(settings_type& s, visitor&& visit)
{
	visit("sight_memory_seconds", s.sight_memory_seconds, 1, 3600);
	visit("predict_max_steps", s.predict_max_steps, 0, 30);
	visit("contact_margin_seconds", s.contact_margin_seconds, 0.0, 60.0);
	visit("max_marks", s.max_marks, 1, 1000);
	visit("standing_steps", s.standing_steps, 1, 20);
	visit("exit_hp_reserve", s.exit_hp_reserve, 1.0, 10.0);
	visit("exit_refresh_ms", s.exit_refresh_ms, 250, 60000);
	visit("exit_door_max_tiles", s.exit_door_max_tiles, 0, 200);
	visit("recall_read_ms", s.recall_read_ms, 0, 10000);
	visit("learned_hit_samples", s.learned_hit_samples, 1, 100);
	visit("exit_sight_ms", s.exit_sight_ms, 200, 60000);
	visit("exit_cool_off_seconds", s.exit_cool_off_seconds, 0, 3600);
	visit("exit_door_seconds", s.exit_door_seconds, 1, 120);
}

/// <summary>The explore keys with their ranges (d-167, HH-0792), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, explore</tags>
template <typename settings_type, typename visitor>
static void for_each_explore_key(settings_type& s, visitor&& visit)
{
	visit("cell_tiles", s.cell_tiles, 2, 20);
	visit("monster_half_life_seconds", s.monster_half_life_seconds, 10, 7200);
	visit("player_half_life_seconds", s.player_half_life_seconds, 10, 7200);
	visit("max_beliefs", s.max_beliefs, 64, 100000);
	visit("crowd_cool_off_seconds", s.crowd_cool_off_seconds, 0, 3600);
	visit("surprise_threshold", s.surprise_threshold, 0.1, 10.0);
	visit("surprise_min_count", s.surprise_min_count, 1, 50);
	visit("replan_value_share", s.replan_value_share, 0.01, 1.0);
}

/// <summary>The PvP keys with their ranges (d-167, HH-0672), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, pvp</tags>
template <typename settings_type, typename visitor>
static void for_each_pvp_key(settings_type& s, visitor&& visit)
{
	visit("start_fights", s.start_fights, false, true);
	visit("attack_bots", s.attack_bots, false, true);
	visit("allow_crimes", s.allow_crimes, false, true);
	visit("scan_ms", s.scan_ms, 250, 60000);
	visit("numbers_radius", s.numbers_radius, 1, 15);
	visit("start_odds", s.start_odds, 0.1, 20.0);
	visit("answer_odds", s.answer_odds, 0.05, 20.0);
	visit("aggression_weight", s.aggression_weight, 0.0, 10.0);
	visit("caution_weight", s.caution_weight, 0.0, 10.0);
	visit("min_aggression", s.min_aggression, 0.0, 1.0);
	visit("crime_min_aggression", s.crime_min_aggression, 0.0, 1.0);
	visit("start_min_level", s.start_min_level, 1, 400);
	visit("start_full_level", s.start_full_level, 1, 400);
	visit("level_weight", s.level_weight, 0.0, 5.0);
	visit("gear_weight", s.gear_weight, 0.0, 5.0);
	visit("hp_weight", s.hp_weight, 0.0, 5.0);
	visit("numbers_weight", s.numbers_weight, 0.0, 5.0);
	visit("record_weight", s.record_weight, 0.0, 5.0);
	visit("gear_price_unit", s.gear_price_unit, 1.0, 10000000.0);
	visit("grudge_seek", s.grudge_seek, 0.0, 5.0);
	visit("grudge_avoid", s.grudge_avoid, 0.0, 100.0);
	visit("grudge_memory_hours", s.grudge_memory_hours, 0.1, 1000.0);
	visit("max_grudges", s.max_grudges, 1, 1000);
	visit("attack_memory_seconds", s.attack_memory_seconds, 5, 3600);
	visit("fight_cooldown_seconds", s.fight_cooldown_seconds, 0, 3600);
	visit("target_cooldown_seconds", s.target_cooldown_seconds, 0, 86400);
	visit("max_fight_seconds", s.max_fight_seconds, 10, 3600);
	visit("approach_timeout_seconds", s.approach_timeout_seconds, 2, 300);
	visit("leave_odds_share", s.leave_odds_share, 0.0, 1.0);
	visit("kill_credit_ms", s.kill_credit_ms, 500, 20000);
	visit("loot_window_ms", s.loot_window_ms, 500, 60000);
	visit("hit_landing_ms", s.hit_landing_ms, 200, 5000);
	visit("damage_window_ms",s.damage_window_ms, 1000, 120000);
	visit("misjudge_mild", s.misjudge_mild, 1.0, 10.0);
	visit("misjudge_gross", s.misjudge_gross, 1.0, 20.0);
}

/// <summary>The chat keys with their ranges (d-167, HH-0670), in one place for writing, reading and checking: visit(name, field, low,
/// high).</summary>
/// <tags>bots.json, chat</tags>
template <typename settings_type, typename visitor>
static void for_each_chat_key(settings_type& s, visitor&& visit)
{
	visit("enabled", s.enabled, false, true);
	visit("shout_check_seconds", s.shout_check_seconds, 10, 3600);
	visit("shout_chance", s.shout_chance, 0.0, 1.0);
	visit("shout_spacing_minutes", s.shout_spacing_minutes, 1, 1440);
	visit("shout_weight_sell", s.shout_weight_sell, 0, 100);
	visit("shout_weight_buy", s.shout_weight_buy, 0, 100);
	visit("shout_weight_party", s.shout_weight_party, 0, 100);
	visit("shout_weight_help", s.shout_weight_help, 0, 100);
	visit("local_check_seconds", s.local_check_seconds, 10, 3600);
	visit("local_chance", s.local_chance, 0.0, 1.0);
	visit("local_spacing_minutes", s.local_spacing_minutes, 1, 1440);
	visit("reply_chance_base", s.reply_chance_base, 0.0, 1.0);
	visit("reply_chance_per_chattiness", s.reply_chance_per_chattiness, 0.0, 1.0);
	visit("reply_delay_min_ms", s.reply_delay_min_ms, 0, 120000);
	visit("reply_delay_max_ms", s.reply_delay_max_ms, 0, 120000);
	visit("reply_ms_per_char", s.reply_ms_per_char, 0, 1000);
	visit("sender_cooldown_seconds", s.sender_cooldown_seconds, 5, 3600);
	visit("sender_max_replies", s.sender_max_replies, 1, 100);
	visit("max_replies", s.max_replies, 1, 1000);
	visit("reply_window_minutes", s.reply_window_minutes, 1, 1440);
	visit("whisper_answer_ms", s.whisper_answer_ms, 500, 30000);
	visit("ad_memory_minutes", s.ad_memory_minutes, 1, 240);
	visit("social_hold_seconds", s.social_hold_seconds, 0, 600);
	visit("hold_cap_seconds", s.hold_cap_seconds, 0, 3600);
	visit("hold_window_minutes", s.hold_window_minutes, 1, 120);
	visit("sell_price_margin", s.sell_price_margin, 1.0, 10.0);
	visit("buy_price_margin", s.buy_price_margin, 0.1, 1.0);
}

/// <summary>The party keys with their ranges (d-167, HH-0670), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, party</tags>
template <typename settings_type, typename visitor>
static void for_each_party_key(settings_type& s, visitor&& visit)
{
	visit("enabled", s.enabled, false, true);
	visit("ask_check_seconds", s.ask_check_seconds, 5, 3600);
	visit("ask_chance", s.ask_chance, 0.0, 1.0);
	visit("miss_log_seconds", s.miss_log_seconds, 10, 86400);
	visit("invite_enabled", s.invite_enabled, false, true);
	visit("invite_wait_seconds", s.invite_wait_seconds, 5, 120);
	visit("invite_fight_memory_seconds", s.invite_fight_memory_seconds, 1, 60);
	visit("invite_target_cooldown_seconds", s.invite_target_cooldown_seconds, 10, 86400);
	visit("ask_radius_tiles", s.ask_radius_tiles, 1, 15);
	visit("ask_cooldown_minutes", s.ask_cooldown_minutes, 1, 1440);
	visit("ask_timeout_seconds", s.ask_timeout_seconds, 5, 600);
	visit("accept_base", s.accept_base, 0.0, 1.0);
	visit("accept_per_sociability", s.accept_per_sociability, 0.0, 1.0);
	visit("answer_delay_min_ms", s.answer_delay_min_ms, 0, 60000);
	visit("answer_delay_max_ms", s.answer_delay_max_ms, 0, 60000);
	visit("answer_wait_seconds", s.answer_wait_seconds, 1, 600);
	visit("leave_grace_seconds", s.leave_grace_seconds, 0, 3600);
	visit("answer_cooldown_seconds", s.answer_cooldown_seconds, 0, 3600);
}

/// <summary>The /online keys with their ranges (d-167, HH-0678), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, online list</tags>
template <typename settings_type, typename visitor>
static void for_each_online_key(settings_type& s, visitor&& visit)
{
	visit("enabled", s.enabled, false, true);
	visit("cooldown_seconds", s.cooldown_seconds, 30, 86400);
	visit("max_per_window", s.max_per_window, 1, 20);
	visit("window_minutes", s.window_minutes, 1, 1440);
	visit("fresh_seconds", s.fresh_seconds, 10, 86400);
	visit("reply_wait_seconds", s.reply_wait_seconds, 2, 120);
	visit("backoff_seconds", s.backoff_seconds, 30, 86400);
	visit("max_backoff_seconds", s.max_backoff_seconds, 60, 86400);
	visit("before_party_chance", s.before_party_chance, 0.0, 1.0);
	visit("before_trade_chance", s.before_trade_chance, 0.0, 1.0);
	visit("settle_seconds", s.settle_seconds, 1, 30);
	visit("random_check_seconds", s.random_check_seconds, 30, 86400);
	visit("random_chance", s.random_chance, 0.0, 1.0);
	visit("use_list", s.use_list, false, true);
	visit("trade_min_others", s.trade_min_others, 0, 1000);
	visit("max_refresh_seconds", s.max_refresh_seconds, 30, 86400);
	visit("max_list_entries", s.max_list_entries, 100, 200000);
}

/// <summary>The trade keys with their ranges (d-167, HH-0670), in one place for writing, reading and checking. rarity_source, a word,
/// is read on its own.</summary>
/// <tags>bots.json, trade</tags>
template <typename settings_type, typename visitor>
static void for_each_trade_key(settings_type& s, visitor&& visit)
{
	visit("enabled", s.enabled, false, true);
	visit("confirm_delay_min_ms", s.confirm_delay_min_ms, 0, 60000);
	visit("confirm_delay_max_ms", s.confirm_delay_max_ms, 0, 60000);
	visit("timeout_seconds", s.timeout_seconds, 10, 600);
	visit("partner_cooldown_seconds", s.partner_cooldown_seconds, 0, 3600);
	visit("max_trades", s.max_trades, 1, 100);
	visit("trade_window_seconds", s.trade_window_seconds, 1, 3600);
	visit("fair_ratio", s.fair_ratio, 1.0, 10.0);
	visit("rarity_weight", s.rarity_weight, 0.0, 20.0);
	visit("rarity_common_drop", s.rarity_common_drop, 0.000001, 1.0);
	visit("rarity_rare_drop", s.rarity_rare_drop, 0.000000001, 0.1);
	visit("own_use_factor", s.own_use_factor, 1.0, 10.0);
	visit("attribute_factor", s.attribute_factor, 1.0, 20.0);
	visit("value_slip_share", s.value_slip_share, 0.0, 0.5);
}

/// <summary>The thought stream keys with their ranges (d-167, HH-0698), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, thoughts</tags>
template <typename settings_type, typename visitor>
static void for_each_thought_key(settings_type& s, visitor&& visit)
{
	visit("enabled", s.enabled, false, true);
	visit("to_log", s.to_log, false, true);
	visit("buffer_size", s.buffer_size, 20, 5000);
	visit("port", s.port, 1024, 65535);
	visit("close_share", s.close_share, 0.0, 0.5);
	visit("question_repeat_seconds", s.question_repeat_seconds, 10, 86400);
	visit("beatable_rounds", s.beatable_rounds, 1, 100);
	visit("refusals_to_ask", s.refusals_to_ask, 1, 20);
	visit("max_connections", s.max_connections, 1, 64);
	visit("default_lines", s.default_lines, 1, 20000);
	visit("max_reply_lines", s.max_reply_lines, 10, 20000);
	visit("max_reply_kb", s.max_reply_kb, 16, 8192);
	visit("request_timeout_ms", s.request_timeout_ms, 200, 60000);
	visit("save_cooldown_seconds", s.save_cooldown_seconds, 1, 3600);
}

/// <summary>The report keys with their ranges (d-167, HH-0735), in one place for writing, reading and checking. dir and ignore_refusals
/// are read on their own.</summary>
/// <tags>bots.json, reports</tags>
template <typename settings_type, typename visitor>
static void for_each_report_key(settings_type& s, visitor&& visit)
{
	visit("enabled", s.enabled, false, true);
	visit("flush_seconds", s.flush_seconds, 1, 600);
	visit("max_files", s.max_files, 10, 10000);
	visit("max_examples", s.max_examples, 1, 20);
	visit("thought_lines", s.thought_lines, 0, 20);
	visit("max_bots_listed", s.max_bots_listed, 1, 1000);
	visit("repeat_window_seconds", s.repeat_window_seconds, 10, 86400);
	visit("detect_refusals", s.detect_refusals, false, true);
	visit("refusal_repeats", s.refusal_repeats, 1, 100);
	visit("detect_unanswered", s.detect_unanswered, false, true);
	visit("unanswered_repeats", s.unanswered_repeats, 1, 100);
	visit("detect_terrain", s.detect_terrain, false, true);
	visit("terrain_repeats", s.terrain_repeats, 1, 100);
	visit("detect_balance", s.detect_balance, false, true);
	visit("balance_level_band", s.balance_level_band, 1, 200);
	visit("balance_min_minutes", s.balance_min_minutes, 0.5, 120.0);
	visit("balance_warmup_minutes", s.balance_warmup_minutes, 0.0, 1440.0);
	visit("balance_min_samples", s.balance_min_samples, 2, 10000);
	visit("balance_exp_ratio", s.balance_exp_ratio, 1.5, 100.0);
	visit("balance_gold_ratio", s.balance_gold_ratio, 1.5, 100.0);
	visit("balance_min_exp_per_hour", s.balance_min_exp_per_hour, 0.0, 100000000.0);
	visit("balance_min_gold_per_hour", s.balance_min_gold_per_hour, 0.0, 10000000.0);
}

/// <summary>The performance-line keys with their ranges (d-167, HH-0716), in one place for writing, reading and checking.</summary>
/// <tags>bots.json, performance</tags>
template <typename settings_type, typename visitor>
static void for_each_perf_key(settings_type& s, visitor&& visit)
{
	visit("enabled", s.enabled, false, true);
	visit("report_seconds", s.report_seconds, 1, 3600);
	visit("window_samples", s.window_samples, 100, 100000);
}

/// <summary>The exploit finder keys with their ranges (d-167, HH-0757), in one place for writing, reading and checking. disabled_probes, a
/// list, is read on its own.</summary>
/// <tags>bots.json, exploit finders</tags>
template <typename settings_type, typename visitor>
static void for_each_exploit_key(settings_type& s, visitor&& visit)
{
	visit("enabled", s.enabled, false, true);
	visit("count_aresden", s.count_aresden, 0, 1000);
	visit("count_elvine", s.count_elvine, 0, 1000);
	visit("count_traveller", s.count_traveller, 0, 1000);
	visit("keep_online", s.keep_online, false, true);
	visit("reply_timeout_ms", s.reply_timeout_ms, 100, 60000);
	visit("probe_interval_seconds", s.probe_interval_seconds, 5, 3600);
	visit("probes_per_minute", s.probes_per_minute, 1, 600);
	visit("max_kicks_per_hour", s.max_kicks_per_hour, 0, 100);
	visit("kick_backoff_seconds", s.kick_backoff_seconds, 10, 3600);
	visit("stop_after_proof", s.stop_after_proof, false, true);
	visit("probe_max_ms", s.probe_max_ms, 1000, 600000);
	visit("relog_confirm", s.relog_confirm, false, true);
	visit("relog_timeout_seconds", s.relog_timeout_seconds, 60, 86400);
	visit("journal_max_mb", s.journal_max_mb, 1, 1024);
	visit("journal_keep", s.journal_keep, 1, 100);
	visit("settle_ms", s.settle_ms, 100, 60000);
	visit("purchase_item_id", s.purchase_item_id, 1, 30000);
	visit("unstocked_item_id", s.unstocked_item_id, 1, 30000);
	visit("shop_keeper_config", s.shop_keeper_config, 1, 30000);
	visit("packet_probes_per_minute", s.packet_probes_per_minute, 0, 120);
	visit("oob_requests_per_run", s.oob_requests_per_run, 1, 2);
	visit("dye_first_id", s.dye_first_id, 1, 30000);
	visit("dye_last_id", s.dye_last_id, 1, 30000);
	visit("levelup_stat_gain", s.levelup_stat_gain, 1, 100);
	// The P1b balance probes (HH-0776)
	visit("balance_scan_minutes", s.balance_scan_minutes, 5, 1440);
	visit("balance_outlier_ratio", s.balance_outlier_ratio, 1.5, 100.0);
	visit("balance_min_monsters", s.balance_min_monsters, 3, 10000);
	visit("hourly_exp_flag", s.hourly_exp_flag, 1000, 100000000);
	visit("hourly_exp_window_minutes", s.hourly_exp_window_minutes, 30, 1440);
	// HH-0778: the speed and movement probes
	visit("transient_repeats", s.transient_repeats, 1, 20);
	visit("speed_burst_max", s.speed_burst_max, 1, 5);
	visit("speed_max_sends", s.speed_max_sends, 2, 9);
	visit("speed_slack_actions", s.speed_slack_actions, 0, 3);
	visit("speed_cooldown_seconds", s.speed_cooldown_seconds, 12, 3600);
	visit("speed_idle_ms", s.speed_idle_ms, 0, 10000);
	visit("speed_allowance_ms", s.speed_allowance_ms, 100, 5000);
	visit("speed_attack_allowance_ms", s.speed_attack_allowance_ms, 100, 5000);
	visit("speed_cost_percent", s.speed_cost_percent, 50, 100);
	visit("speed_edge_margin_ms", s.speed_edge_margin_ms, 0, 2000);
	visit("speed_spell_id", s.speed_spell_id, 0, 99);
	visit("speed_wrong_spell_id", s.speed_wrong_spell_id, 0, 99);
	visit("speed_cast_min_mp", s.speed_cast_min_mp, 0, 10000);
	visit("teleport_step_tiles", s.teleport_step_tiles, 2, 30);
	visit("speed_swing_floor_ms", s.speed_swing_floor_ms, 100, 2000);
	visit("teleport_quiet_ms", s.teleport_quiet_ms, 4000, 60000);
	// HH-0779: partner pairing and the safe-zone probes
	visit("pair_lobby_ms", s.pair_lobby_ms, 500, 60000);
	visit("pair_meet_timeout_seconds", s.pair_meet_timeout_seconds, 10, 1800);
	visit("pair_trip_timeout_seconds", s.pair_trip_timeout_seconds, 60, 3600);
	visit("pair_trip_failures", s.pair_trip_failures, 1, 50);
	visit("pair_cooldown_seconds", s.pair_cooldown_seconds, 0, 3600);
	visit("pair_walk_tries", s.pair_walk_tries, 1, 10);
	visit("pair_max_walk_tiles", s.pair_max_walk_tiles, 5, 400);
	visit("zone_swings", s.zone_swings, 1, 10);
	visit("zone_swing_interval_ms", s.zone_swing_interval_ms, 700, 10000);
	visit("zone_repeats", s.zone_repeats, 1, 20);
	visit("zone_max_refused", s.zone_max_refused, 1, 1000);
	visit("zone_enemy_town", s.zone_enemy_town, false, true);
	// HH-0780: the races and two-bot conservation probes
	visit("trade_gold", s.trade_gold, 1, 100000);
	visit("race_units", s.race_units, 1, 100);
	visit("trade_step_ms", s.trade_step_ms, 50, 5000);
	visit("trade_town_only", s.trade_town_only, false, true);
	visit("trade_max_refused", s.trade_max_refused, 1, 1000);
	visit("overweight_margin_percent", s.overweight_margin_percent, 0, 1000);
	// HH-0781: the P3 single-bot probes
	visit("recall_scroll_item_id", s.recall_scroll_item_id, 1, 30000);
	visit("recall_escape_window_ms", s.recall_escape_window_ms, 1000, 9500);
	visit("recall_hit_match_ms", s.recall_hit_match_ms, 100, 5000);
	visit("traveller_level_cap", s.traveller_level_cap, 19, 200);
	visit("level_cap_recheck_minutes", s.level_cap_recheck_minutes, 1, 1440);
	visit("shield_spell_id", s.shield_spell_id, 0, 99);
	visit("shield_alt_spell_id", s.shield_alt_spell_id, 0, 99);
	visit("shield_min_mp", s.shield_min_mp, 0, 10000);
	visit("shield_release_margin_ms", s.shield_release_margin_ms, 0, 3000);
	visit("knockback_quiet_ms", s.knockback_quiet_ms, 6000, 60000);
}

/// <summary>The shared-learning keys with their ranges (d-167, HH-0699), in one place for writing, reading and checking. dir, a path, is
/// read on its own.</summary>
/// <tags>bots.json, shared learning</tags>
template <typename settings_type, typename visitor>
static void for_each_shared_key(settings_type& s, visitor&& visit)
{
	visit("enabled", s.enabled, false, true);
	visit("save_seconds", s.save_seconds, 10, 3600);
	visit("lock_stale_seconds", s.lock_stale_seconds, 30, 86400);
	visit("level_band_width", s.level_band_width, 1, 50);
	visit("neighbour_band_weight", s.neighbour_band_weight, 0.0, 1.0);
	visit("spot_memory_hours", s.spot_memory_hours, 0.1, 240.0);
	visit("danger_memory_hours", s.danger_memory_hours, 0.1, 240.0);
	visit("hazard_memory_minutes", s.hazard_memory_minutes, 1.0, 1440.0);
	visit("box_in_memory_hours", s.box_in_memory_hours, 0.1, 240.0);
	visit("leg_memory_hours", s.leg_memory_hours, 0.1, 720.0);
	visit("min_weight", s.min_weight, 0.0, 0.5);
	visit("max_reporters", s.max_reporters, 1, 8);
	visit("shared_weight", s.shared_weight, 0.0, 1.0);
	visit("max_shared_seconds", s.max_shared_seconds, 60.0, 86400.0);
	visit("min_support", s.min_support, 1, 50);
	visit("curiosity_discount", s.curiosity_discount, 0.0, 1.0);
	visit("caution_danger_base", s.caution_danger_base, 0.0, 1.0);
	visit("caution_danger_weight", s.caution_danger_weight, 0.0, 1.0);
	visit("shared_death_scale", s.shared_death_scale, 0.0, 40.0);
	visit("shared_bad_end_weight", s.shared_bad_end_weight, 0.0, 1.0);
	visit("hazard_spot_factor", s.hazard_spot_factor, 0.0, 1.0);
	visit("hazard_map_cost", s.hazard_map_cost, 0.0, 50.0);
	visit("crowd_weight", s.crowd_weight, 0.0, 5.0);
	visit("crowd_free", s.crowd_free, 0, 20);
	visit("leg_seconds_per_cost", s.leg_seconds_per_cost, 1.0, 600.0);
	visit("leg_prior_samples", s.leg_prior_samples, 0.0, 100.0);
	visit("leg_window_samples", s.leg_window_samples, 1, 1000);
	visit("leg_death_cost", s.leg_death_cost, 0.0, 100.0);
	visit("failed_leg_seconds", s.failed_leg_seconds, 0.0, 3600.0);
	visit("max_leg_seconds", s.max_leg_seconds, 60.0, 7200.0);
	// The cap ranges keep the largest pool file under shared_pool::max_file_bytes (HH-0705 review; --brain-check builds that pool)
	visit("max_spot_records", s.max_spot_records, 100, 3500);
	visit("max_deaths", s.max_deaths, 10, 3000);
	visit("max_hazards", s.max_hazards, 10, 1000);
	visit("max_box_ins", s.max_box_ins, 10, 1000);
	visit("max_legs", s.max_legs, 10, 3000);
	visit("note_share", s.note_share, 0.0, 1.0);
	visit("min_shared_seconds", s.min_shared_seconds, 0.0, 86400.0);
	visit("shared_flight_weight", s.shared_flight_weight, 0.0, 1.0);
	visit("bad_end_confidence_seconds", s.bad_end_confidence_seconds, 0.0, 360000.0);
	visit("wrong_band_max_shift", s.wrong_band_max_shift, 1, 20);
}

/// <summary>The movement keys with their ranges (d-167), in one place for writing, reading and checking: visit(name, field, low, high).
/// The [min, max] keys are for_each_movement_range.</summary>
/// <tags>bots.json, movement</tags>
template <typename settings_type, typename visitor>
static void for_each_movement_key(settings_type& s, visitor&& visit)
{
	visit("step_interval_ms", s.step_interval_ms, 0, 60000);
	visit("run_step_interval_ms", s.run_step_interval_ms, 0, 60000);
	visit("run_stop_caution_weight", s.run_stop_caution_weight, 0.0, 1.0);
	visit("stroll_walk_max_tiles", s.stroll_walk_max_tiles, 0, 50);
	visit("task_timeout_seconds", s.task_timeout_seconds, 10, 86400);
	visit("failed_goal_memory_seconds", s.failed_goal_memory_seconds, 0, 3600);
	visit("plan_expansions", s.plan_expansions, 1000, 250000);
	visit("retry_plan_expansions", s.retry_plan_expansions, 500, 250000);
	visit("no_path_tries", s.no_path_tries, 1, 120);
}

/// <summary>The movement [min, max] keys with the bounds both ends must keep: visit(name, range, low, high).</summary>
/// <tags>bots.json, movement, running</tags>
template <typename settings_type, typename visitor>
static void for_each_movement_range(settings_type& s, visitor&& visit)
{
	visit("run_stop_sp_share", s.run_stop_sp_share, 0.0, 1.0);
	visit("run_resume_sp_share", s.run_resume_sp_share, 0.0, 1.0);
	visit("stroll_walk_chance", s.stroll_walk_chance, 0.0, 1.0);
	visit("arrive_walk_steps", s.arrive_walk_steps, 0, 5);
	visit("approach_walk_tiles", s.approach_walk_tiles, 0, 5);
}

/// <summary>Reads a [min, max] key of an object, keeping the default when the key is missing; throws std::out_of_range naming
/// section.key when it is not two values in order.</summary>
template <typename range_type>
static void read_range(const ordered_json& object, std::string_view section, std::string_view key, range_type& range)
{
	const auto found = object.is_object() ? object.find(key) : object.end();
	if (found == object.end()) return;
	using value_type = decltype(range.min);
	const auto pair = found->get<std::vector<value_type>>();
	if (pair.size() != 2 || pair[0] > pair[1]) throw std::out_of_range(std::format("{}.{} must be [min, max]", section, key));
	range = {pair[0], pair[1]};
}

/// <summary>bots.json as written on first run, from default_config().</summary>
/// <tags>bots.json, defaults, serialization</tags>
static ordered_json to_json(const bot_config& config)
{
	ordered_json behaviours = ordered_json::array();
	for (const auto& behaviour : config.behaviours)
	{
		behaviours.push_back({
			{"name", behaviour.name},
			{"weight", behaviour.weight},
			{"maps", behaviour.maps},
			{"level_min", behaviour.level_min},
			{"level_max", behaviour.level_max},
		});
	}
	ordered_json personality = ordered_json::object();
	for_each_trait(config.brain.personality, [&personality](const char* name, const trait_range& range) { personality[name] = range_json(range); });
	personality["road_stamina_potions"] = config.brain.personality.road_stamina_potions;
	ordered_json intelligence = ordered_json::object();
	for_each_intelligence_key(config.brain.intelligence, [&intelligence](const char* name, const auto& field, auto, auto) { intelligence[name] = field; });
	ordered_json wander = {
		{"min_minutes", config.wander.min_minutes},
		{"max_minutes", config.wander.max_minutes},
		{"leg_min_tiles", config.wander.leg_min_tiles},
		{"leg_max_tiles", config.wander.leg_max_tiles},
		{"pause_min_seconds", config.wander.pause_min_seconds},
		{"pause_max_seconds", config.wander.pause_max_seconds},
		{"long_pause_chance", config.wander.long_pause_chance},
		{"long_pause_max_seconds", config.wander.long_pause_max_seconds},
		{"stop_chance", config.wander.stop_chance},
		{"building_weight", config.wander.building_weight},
		{"player_weight", config.wander.player_weight},
		{"random_weight", config.wander.random_weight},
	};
	for_each_wander_detour_key(config.wander, [&wander](const char* name, const auto& field, auto, auto) { wander[name] = field; });
	ordered_json errands = ordered_json::object();
	for_each_errand_key(config.errands, [&errands](const char* name, const auto& field, auto, auto) { errands[name] = field; });
	ordered_json loot = ordered_json::object();
	loot["special_items"] = config.errands.loot.special_items;
	for_each_loot_key(config.errands.loot, [&loot](const char* name, const auto& field, auto, auto) { loot[name] = field; });
	errands["loot"] = loot;
	ordered_json movement = ordered_json::object();
	for_each_movement_key(config.movement, [&movement](const char* name, const auto& field, auto, auto) { movement[name] = field; });
	for_each_movement_range(config.movement, [&movement](const char* name, const auto& range, auto, auto) { movement[name] = range_json(range); });
	ordered_json magic = ordered_json::object();
	magic["learn_order"] = config.magic.learn_order;
	for_each_magic_key(config.magic, [&magic](const char* name, const auto& field, auto, auto) { magic[name] = field; });
	ordered_json travel = ordered_json::object();
	travel["avoid_maps"] = config.travel.avoid_maps;
	travel["map_refused_kinds"] = config.travel.map_refused_kinds;
	for_each_travel_key(config.travel, [&travel](const char* name, const auto& field, auto, auto) { travel[name] = field; });
	ordered_json pack = ordered_json::object();
	for_each_pack_key(config.pack, [&pack](const char* name, const auto& field, auto, auto) { pack[name] = field; });
	ordered_json hunt = ordered_json::object();
	for_each_hunt_key(config.hunt, [&hunt](const char* name, const auto& field, auto, auto) { hunt[name] = field; });
	ordered_json escape = ordered_json::object();
	for_each_escape_key(config.escape, [&escape](const char* name, const auto& field, auto, auto) { escape[name] = field; });
	ordered_json idle = ordered_json::object();
	for_each_idle_key(config.idle, [&idle](const char* name, const auto& field, auto, auto) { idle[name] = field; });
	ordered_json stats = ordered_json::object();
	for_each_stats_key(config.stats, [&stats](const char* name, const auto& field, auto, auto) { stats[name] = field; });
	ordered_json hazard = ordered_json::object();
	for_each_hazard_key(config.hazard, [&hazard](const char* name, const auto& field, auto, auto) { hazard[name] = field; });
	ordered_json risk = ordered_json::object();
	for_each_risk_key(config.risk, [&risk](const char* name, const auto& field, auto, auto) { risk[name] = field; });
	ordered_json explore = ordered_json::object();
	for_each_explore_key(config.explore, [&explore](const char* name, const auto& field, auto, auto) { explore[name] = field; });
	ordered_json pvp = ordered_json::object();
	for_each_pvp_key(config.pvp, [&pvp](const char* name, const auto& field, auto, auto) { pvp[name] = field; });
	ordered_json chat = ordered_json::object();
	for_each_chat_key(config.chat, [&chat](const char* name, const auto& field, auto, auto) { chat[name] = field; });
	ordered_json party = ordered_json::object();
	for_each_party_key(config.party, [&party](const char* name, const auto& field, auto, auto) { party[name] = field; });
	ordered_json online = ordered_json::object();
	for_each_online_key(config.online, [&online](const char* name, const auto& field, auto, auto) { online[name] = field; });
	ordered_json trade = ordered_json::object();
	for_each_trade_key(config.trade, [&trade](const char* name, const auto& field, auto, auto) { trade[name] = field; });
	trade["rarity_source"] = config.trade.rarity_source;
	ordered_json thoughts = ordered_json::object();
	for_each_thought_key(config.thoughts, [&thoughts](const char* name, const auto& field, auto, auto) { thoughts[name] = field; });
	ordered_json perf = ordered_json::object();
	for_each_perf_key(config.perf, [&perf](const char* name, const auto& field, auto, auto) { perf[name] = field; });
	ordered_json reports = ordered_json::object();
	reports["dir"] = config.reports.dir;
	for_each_report_key(config.reports, [&reports](const char* name, const auto& field, auto, auto) { reports[name] = field; });
	reports["ignore_refusals"] = config.reports.ignore_refusals;
	ordered_json shared = ordered_json::object();
	shared["dir"] = config.shared.dir;
	for_each_shared_key(config.shared, [&shared](const char* name, const auto& field, auto, auto) { shared[name] = field; });
	ordered_json exploit = ordered_json::object();
	for_each_exploit_key(config.exploit, [&exploit](const char* name, const auto& field, auto, auto) { exploit[name] = field; });
	exploit["disabled_probes"] = config.exploit.disabled_probes;
	exploit["zone_maps"] = config.exploit.zone_maps;   // HH-0779
	exploit["warehouse_maps"] = config.exploit.warehouse_maps;   // HH-0780
	exploit["shop_maps"] = config.exploit.shop_maps;             // HH-0780
	exploit["aresden_building_maps"] = config.exploit.aresden_building_maps;   // HH-0781
	exploit["elvine_building_maps"] = config.exploit.elvine_building_maps;
	exploit["cityhall_maps"] = config.exploit.cityhall_maps;

	return {
		{"server", {
			{"host", config.server.host},
			{"port", config.server.port},
			{"secret_path", config.server.secret_path},
		}},
		{"accounts", {
			{"prefix", config.accounts.prefix},
			{"digits", config.accounts.digits},
			{"start", config.accounts.start},
			{"pool_size", config.accounts.pool_size},
			{"password", "derived per account as HMAC-SHA256(secret, \"bot-password:\" + account name), 10 letters and digits; never stored"},
		}},
		{"population", {
			{"min", config.population.min},
			{"max", config.population.max},
			{"period_minutes", config.population.period_minutes},
			{"phase_minutes", config.population.phase_minutes},
			{"jitter", config.population.jitter},
			{"logins_per_minute", config.population.logins_per_minute},
			{"login_batch_size", config.population.login_batch_size},
			{"login_batch_minutes", config.population.login_batch_minutes},
			{"login_batch_spacing_seconds", config.population.login_batch_spacing_seconds},
			{"relogin_cooldown_seconds", config.population.relogin_cooldown_seconds},
			{"drain_minutes", config.population.drain_minutes},
			{"max_catch_up_ticks", config.population.max_catch_up_ticks},
			{"failure_cooldown_ms", config.population.failure_cooldown_ms},
			{"max_cooldown_steps", config.population.max_cooldown_steps},
			{"task_retry_ms", config.population.task_retry_ms},
			{"task_retry_max_ms", config.population.task_retry_max_ms},
			{"max_task_failures", config.population.max_task_failures},
		}},
		{"behaviours", behaviours},
		{"logout", {
			{"town_buildings", config.logout.town_buildings},
			{"idle_seconds", config.logout.idle_seconds},
			{"task_timeout_seconds", config.logout.task_timeout_seconds},
			{"max_building_failures", config.logout.max_building_failures},
		}},
		{"wander", wander},
		{"citizenship", {
			{"min_level", config.citizenship.min_level},
		}},
		{"world", {
			{"mapdata_dir", config.world.mapdata_dir},
			{"world_db", config.world.world_db},
			{"formulas_dir", config.world.formulas_dir},
		}},
		{"movement", movement},
		{"reports", reports},
		{"brain", {
			{"seed", config.brain.seed},
			{"builds", {
				{"warrior", config.brain.warrior_weight},
				{"mage", config.brain.mage_weight},
			}},
			{"personality", personality},
			{"intelligence", intelligence},
			{"knowledge_dir", config.brain.knowledge_dir},
			{"decision_log", config.brain.decision_log},
		}},
		{"errands", errands},
		{"magic", magic},
		{"travel", travel},
		{"pack", pack},
		{"hunt", hunt},
		{"escape", escape},
		{"idle", idle},
		{"stats", stats},
		{"hazard", hazard},
		{"risk", risk},
		{"explore", explore},
		{"pvp", pvp},
		{"chat", chat},
		{"party", party},
		{"online", online},
		{"trade", trade},
		{"thoughts", thoughts},
		{"perf", perf},
		{"shared", shared},
		{"exploit", exploit},
		{"safety", {
			{"note", "the server decides: its bot socket opens only when bots.enabled is true in server.local.json (d-153)"},
		}},
	};
}

/// <summary>Reads a key of an object, keeping the default when the key is missing or the object is not one.</summary>
/// <remarks>An int is read wide and refused (std::out_of_range) when it does not fit, so a huge value can never narrow into a valid-looking one.</remarks>
template <typename value_type>
static void read_key(const ordered_json& object, std::string_view key, value_type& out)
{
	const auto found = object.is_object() ? object.find(key) : object.end();
	if (found == object.end()) return;
	if constexpr (std::is_same_v<value_type, int>)
	{
		const auto wide = found->get<std::int64_t>();
		if (wide < std::numeric_limits<int>::min() || wide > std::numeric_limits<int>::max())
		{
			throw std::out_of_range(std::format("{} = {} does not fit an int", key, wide));
		}
		out = static_cast<int>(wide);
	}
	else
	{
		out = found->get<value_type>();
	}
}

/// <summary>A bot_config from parsed bots.json; keys it lacks keep their defaults.</summary>
/// <tags>bots.json, parsing</tags>
/// <remarks>Throws nlohmann::json::exception when a key holds the wrong type.</remarks>
static bot_config from_json(const ordered_json& root)
{
	bot_config config = default_config();

	const auto section = [&root](std::string_view name) -> ordered_json
	{
		const auto found = root.find(name);
		return found != root.end() ? *found : ordered_json::object();
	};

	const ordered_json server = section("server");
	read_key(server, "host", config.server.host);
	read_key(server, "port", config.server.port);
	read_key(server, "secret_path", config.server.secret_path);

	const ordered_json accounts = section("accounts");
	read_key(accounts, "prefix", config.accounts.prefix);
	read_key(accounts, "digits", config.accounts.digits);
	read_key(accounts, "start", config.accounts.start);
	read_key(accounts, "pool_size", config.accounts.pool_size);

	const ordered_json population = section("population");
	read_key(population, "min", config.population.min);
	read_key(population, "max", config.population.max);
	read_key(population, "period_minutes", config.population.period_minutes);
	read_key(population, "phase_minutes", config.population.phase_minutes);
	read_key(population, "jitter", config.population.jitter);
	read_key(population, "logins_per_minute", config.population.logins_per_minute);
	read_key(population, "login_batch_size", config.population.login_batch_size);
	read_key(population, "login_batch_minutes", config.population.login_batch_minutes);
	read_key(population, "login_batch_spacing_seconds", config.population.login_batch_spacing_seconds);
	read_key(population, "relogin_cooldown_seconds", config.population.relogin_cooldown_seconds);
	read_key(population, "drain_minutes", config.population.drain_minutes);
	read_key(population, "max_catch_up_ticks", config.population.max_catch_up_ticks);

	if (root.contains("behaviours"))
	{
		config.behaviours.clear();
		for (const auto& entry : root.at("behaviours"))
		{
			behaviour_settings behaviour;
			read_key(entry, "name", behaviour.name);
			read_key(entry, "weight", behaviour.weight);
			read_key(entry, "maps", behaviour.maps);
			read_key(entry, "level_min", behaviour.level_min);
			read_key(entry, "level_max", behaviour.level_max);
			config.behaviours.push_back(std::move(behaviour));
		}
	}

	const ordered_json logout = section("logout");
	if (logout.contains("buildings") && !logout.contains("town_buildings"))
	{
		hb::logger::warn("bots.json: logout.buildings is no longer read; the default logout.town_buildings is used (add it to change the list)");
	}
	read_key(logout, "town_buildings", config.logout.town_buildings);
	read_key(logout, "idle_seconds", config.logout.idle_seconds);
	read_key(logout, "task_timeout_seconds", config.logout.task_timeout_seconds);
	read_key(logout, "max_building_failures", config.logout.max_building_failures);

	const ordered_json wander = section("wander");
	read_key(wander, "min_minutes", config.wander.min_minutes);
	read_key(wander, "max_minutes", config.wander.max_minutes);
	read_key(wander, "leg_min_tiles", config.wander.leg_min_tiles);
	read_key(wander, "leg_max_tiles", config.wander.leg_max_tiles);
	read_key(wander, "pause_min_seconds", config.wander.pause_min_seconds);
	read_key(wander, "pause_max_seconds", config.wander.pause_max_seconds);
	read_key(wander, "long_pause_chance", config.wander.long_pause_chance);
	read_key(wander, "long_pause_max_seconds", config.wander.long_pause_max_seconds);
	read_key(wander, "stop_chance", config.wander.stop_chance);
	read_key(wander, "building_weight", config.wander.building_weight);
	read_key(wander, "player_weight", config.wander.player_weight);
	read_key(wander, "random_weight", config.wander.random_weight);

	read_key(section("citizenship"), "min_level", config.citizenship.min_level);

	const ordered_json world = section("world");
	read_key(world, "mapdata_dir", config.world.mapdata_dir);
	read_key(world, "world_db", config.world.world_db);
	read_key(world, "formulas_dir", config.world.formulas_dir);

	read_key(section("reports"), "dir", config.reports.dir);

	// Every bad ranged key from here on is named, then the load fails once
	std::string bad;
	if (config.population.max_catch_up_ticks < 0 || config.population.max_catch_up_ticks > 50)
	{
		bad += std::format("population.max_catch_up_ticks = {} is outside 0..50", config.population.max_catch_up_ticks);
	}
	for_each_backoff_key(config.population, [&population, &bad](const char* name, int& field, int low, int high)
	{
		read_key(population, name, field);
		if (field < low || field > high) bad += std::format("{}population.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, field, low, high);
	});
	const population_settings& pop = config.population;
	if (pop.login_batch_size < 0 || pop.login_batch_size > 1000)
	{
		bad += std::format("{}population.login_batch_size = {} is outside 0..1000", bad.empty() ? "" : "; ", pop.login_batch_size);
	}
	if (!(pop.login_batch_minutes >= 0.05 && pop.login_batch_minutes <= 1440.0))
	{
		bad += std::format("{}population.login_batch_minutes = {} is outside 0.05..1440", bad.empty() ? "" : "; ", pop.login_batch_minutes);
	}
	if (!(pop.login_batch_spacing_seconds >= 0.0 && pop.login_batch_spacing_seconds <= 600.0))
	{
		bad += std::format("{}population.login_batch_spacing_seconds = {} is outside 0..600", bad.empty() ? "" : "; ",
			pop.login_batch_spacing_seconds);
	}
	for_each_wander_detour_key(config.wander, [&wander, &bad](const char* name, auto& field, auto low, auto high)
	{
		read_key(wander, name, field);
		if (field < low || field > high) bad += std::format("{}wander.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, field, low, high);
	});
	if (config.wander.detour_min_degrees > config.wander.detour_max_degrees)
	{
		bad += std::format("{}wander.detour_min_degrees is above detour_max_degrees", bad.empty() ? "" : "; ");
	}
	const ordered_json brain = section("brain");
	read_key(brain, "seed", config.brain.seed);
	const auto builds = brain.find("builds");
	if (builds != brain.end())
	{
		read_key(*builds, "warrior", config.brain.warrior_weight);
		read_key(*builds, "mage", config.brain.mage_weight);
	}
	const auto personality = brain.find("personality");
	if (personality != brain.end())
	{
		for_each_trait(config.brain.personality, [&personality](const char* name, trait_range& range)
		{
			read_range(*personality, "brain.personality", name, range);
		});
		read_key(*personality, "road_stamina_potions", config.brain.personality.road_stamina_potions);
	}
	const double road_share = config.brain.personality.road_stamina_potions;
	if (road_share < 0.0 || road_share > 1.0)
	{
		bad += std::format("{}brain.personality.road_stamina_potions = {} is outside 0..1", bad.empty() ? "" : "; ", road_share);
	}
	// Intelligence is a share: 1 plays perfectly, 0 like a new player (HH-0688)
	const trait_range& wit = config.brain.personality.intelligence;
	if (wit.min < 0.0 || wit.max > 1.0)
	{
		bad += std::format("{}brain.personality.intelligence = [{}, {}] is outside 0..1", bad.empty() ? "" : "; ", wit.min, wit.max);
	}
	const trait_range& aggression = config.brain.personality.aggression;
	if (aggression.min < 0.0 || aggression.max > 1.0)
	{
		bad += std::format("{}brain.personality.aggression = [{}, {}] is outside 0..1", bad.empty() ? "" : "; ", aggression.min, aggression.max);
	}
	const auto intelligence = brain.find("intelligence");
	const ordered_json curve = intelligence != brain.end() ? *intelligence : ordered_json::object();
	for_each_intelligence_key(config.brain.intelligence, [&curve, &bad](const char* name, auto& field, auto low, auto high)
	{
		read_key(curve, name, field);
		if (field < low || field > high) bad += std::format("{}brain.intelligence.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, field, low, high);
	});
	read_key(brain, "knowledge_dir", config.brain.knowledge_dir);
	read_key(brain, "decision_log", config.brain.decision_log);

	// The errand keys
	const ordered_json errands = section("errands");
	for_each_errand_key(config.errands, [&errands, &bad](const char* name, auto& field, auto low, auto high)
	{
		read_key(errands, name, field);
		if (field < low || field > high) bad += std::format("{}errands.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, field, low, high);
	});
	const errand_settings& e = config.errands;
	if (e.browse_min_ms > e.browse_max_ms) bad += std::format("{}errands.browse_min_ms is above browse_max_ms", bad.empty() ? "" : "; ");
	if (e.action_min_ms > e.action_max_ms) bad += std::format("{}errands.action_min_ms is above action_max_ms", bad.empty() ? "" : "; ");
	if (e.walk_in_min_tiles > e.walk_in_max_tiles) bad += std::format("{}errands.walk_in_min_tiles is above walk_in_max_tiles", bad.empty() ? "" : "; ");
	if (e.approach_min_tiles > e.approach_max_tiles) bad += std::format("{}errands.approach_min_tiles is above approach_max_tiles", bad.empty() ? "" : "; ");
	if (e.repair_urgent_share > e.repair_below_share) bad += std::format("{}errands.repair_urgent_share is above repair_below_share", bad.empty() ? "" : "; ");
	if (e.repair_opportunistic_share < e.repair_below_share) bad += std::format("{}errands.repair_opportunistic_share is below repair_below_share", bad.empty() ? "" : "; ");
	// The loot keys (HH-0734): errands.loot
	const auto loot_found = errands.find("loot");
	const ordered_json loot = loot_found != errands.end() ? *loot_found : ordered_json::object();
	read_key(loot, "special_items", config.errands.loot.special_items);
	for_each_loot_key(config.errands.loot, [&loot, &bad](const char* name, auto& field, auto low, auto high)
	{
		read_key(loot, name, field);
		if (field < low || field > high) bad += std::format("{}errands.loot.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, field, low, high);
	});
	if (e.loot.light_load_share >= e.bag_full_weight_share)
	{
		bad += std::format("{}errands.loot.light_load_share is not below errands.bag_full_weight_share", bad.empty() ? "" : "; ");
	}

	// The movement keys the same way (HH-0675)
	const ordered_json movement = section("movement");
	for_each_movement_key(config.movement, [&movement, &bad](const char* name, auto& field, auto low, auto high)
	{
		read_key(movement, name, field);
		if (field < low || field > high) bad += std::format("{}movement.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, field, low, high);
	});
	for_each_movement_range(config.movement, [&movement, &bad](const char* name, auto& range, auto low, auto high)
	{
		read_range(movement, "movement", name, range);
		if (range.min < low || range.max > high)
		{
			bad += std::format("{}movement.{} = [{}, {}] is outside {}..{}", bad.empty() ? "" : "; ", name, range.min, range.max, low, high);
		}
	});
	// Running stops below the stop share and starts again from the resume share: every resume share must be above every stop share
	const movement_settings& m = config.movement;
	if (m.run_stop_sp_share.max >= m.run_resume_sp_share.min)
	{
		bad += std::format("{}movement.run_stop_sp_share must end below where run_resume_sp_share starts", bad.empty() ? "" : "; ");
	}

	// The magic keys the same way (HH-0668)
	const ordered_json magic = section("magic");
	read_key(magic, "learn_order", config.magic.learn_order);
	for (const int id : config.magic.learn_order)
	{
		if (id < 0 || id > 99) bad += std::format("{}magic.learn_order holds {}, outside 0..99", bad.empty() ? "" : "; ", id);
	}
	for_each_magic_key(config.magic, [&magic, &bad](const char* name, auto& field, auto low, auto high)
	{
		read_key(magic, name, field);
		if (field < low || field > high) bad += std::format("{}magic.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, field, low, high);
	});
	const magic_settings& g = config.magic;
	if (g.cast_distance_min > g.cast_distance_max) bad += std::format("{}magic.cast_distance_min is above cast_distance_max", bad.empty() ? "" : "; ");
	if (g.pit_slip_bail_mild > g.pit_slip_bail_gross) bad += std::format("{}magic.pit_slip_bail_mild is above pit_slip_bail_gross", bad.empty() ? "" : "; ");
	if (g.release_jitter_min_ms > g.release_jitter_max_ms)
	{
		bad += std::format("{}magic.release_jitter_min_ms is above release_jitter_max_ms", bad.empty() ? "" : "; ");
	}
	if (g.server_min_hit_ratio > g.server_max_hit_ratio)
	{
		bad += std::format("{}magic.server_min_hit_ratio is above server_max_hit_ratio", bad.empty() ? "" : "; ");
	}

	// The travel keys the same way (HH-0669); map names are kept lowercase, as the tables keep them
	const ordered_json travel = section("travel");
	read_key(travel, "avoid_maps", config.travel.avoid_maps);
	for (std::string& map : config.travel.avoid_maps) map = lowercase_map_name(map);
	read_key(travel, "map_refused_kinds", config.travel.map_refused_kinds);
	for (std::string& kind : config.travel.map_refused_kinds) kind = lowercase_map_name(kind);   // npc unique names are lowercase
	for_each_travel_key(config.travel, [&travel, &bad](const char* name, auto& field, auto low, auto high)
	{
		read_key(travel, name, field);
		if (field < low || field > high) bad += std::format("{}travel.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, field, low, high);
	});
	if (config.travel.min_search_seconds > config.travel.max_search_seconds)
	{
		bad += std::format("{}travel.min_search_seconds is above max_search_seconds", bad.empty() ? "" : "; ");
	}

	// The pack keys the same way (HH-0686)
	const ordered_json pack = section("pack");
	for_each_pack_key(config.pack, [&pack, &bad](const char* name, auto& field, auto low, auto high)
	{
		read_key(pack, name, field);
		if (field < low || field > high) bad += std::format("{}pack.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, field, low, high);
	});
	if (config.pack.back_off_min_tiles > config.pack.back_off_max_tiles)
	{
		bad += std::format("{}pack.back_off_min_tiles is above back_off_max_tiles", bad.empty() ? "" : "; ");
	}

	// The chat, party and trade keys the same way (HH-0670)
	const auto read_section = [&root, &bad](std::string_view name, auto& settings, auto&& for_each_key)
	{
		const auto found = root.find(name);
		const ordered_json object = found != root.end() ? *found : ordered_json::object();
		for_each_key(settings, [&object, &bad, name](const char* key, auto& field, auto low, auto high)
		{
			read_key(object, key, field);
			if (field < low || field > high) bad += std::format("{}{}.{} = {} is outside {}..{}", bad.empty() ? "" : "; ", name, key, field, low, high);
		});
		return object;
	};
	read_section("hunt", config.hunt, [](auto& s, auto&& visit) { for_each_hunt_key(s, visit); });
	if (config.hunt.dawdle_min_ms > config.hunt.dawdle_max_ms) bad += std::format("{}hunt.dawdle_min_ms is above dawdle_max_ms", bad.empty() ? "" : "; ");
	// A break-off walks at least disengage_tiles: a walk away's bound is never shorter (HH-0701 review)
	if (config.hunt.flee_walk_max_tiles < config.pack.disengage_tiles)
	{
		hb::logger::warn("bots.json: hunt.flee_walk_max_tiles {} is below pack.disengage_tiles {}; {} is used", config.hunt.flee_walk_max_tiles,
			config.pack.disengage_tiles, config.pack.disengage_tiles);
		config.hunt.flee_walk_max_tiles = config.pack.disengage_tiles;
	}
	read_section("escape", config.escape, [](auto& s, auto&& visit) { for_each_escape_key(s, visit); });
	{
		const escape_settings& es = config.escape;
		if (es.quick_reaction_min_ms > es.quick_reaction_max_ms || es.calm_reaction_min_ms > es.calm_reaction_max_ms || es.pause_scale_min > es.pause_scale_max
			|| es.after_use_min_ms > es.after_use_max_ms || es.refusal_backoff_min_s > es.refusal_backoff_max_s)
		{
			bad += std::format("{}an escape *_min is above its max (reaction, pause_scale, after_use, refusal_backoff)", bad.empty() ? "" : "; ");
		}
	}
	read_section("idle", config.idle, [](auto& s, auto&& visit) { for_each_idle_key(s, visit); });
	read_section("stats", config.stats, [](auto& s, auto&& visit) { for_each_stats_key(s, visit); });
	{
		const stats_settings& st = config.stats;
		if (st.spend_after_level_up_min_ms > st.spend_after_level_up_max_ms || st.spend_after_login_min_ms > st.spend_after_login_max_ms
			|| st.spend_between_batches_min_ms > st.spend_between_batches_max_ms)
		{
			bad += std::format("{}a stats spend_*_min_ms is above its max", bad.empty() ? "" : "; ");
		}
	}
	read_section("hazard", config.hazard, [](auto& s, auto&& visit) { for_each_hazard_key(s, visit); });
	read_section("risk", config.risk, [](auto& s, auto&& visit) { for_each_risk_key(s, visit); });
	read_section("explore", config.explore, [](auto& s, auto&& visit) { for_each_explore_key(s, visit); });
	read_section("pvp", config.pvp, [](auto& s, auto&& visit) { for_each_pvp_key(s, visit); });
	if (config.pvp.misjudge_mild > config.pvp.misjudge_gross) bad += std::format("{}pvp.misjudge_mild is above misjudge_gross", bad.empty() ? "" : "; ");
	const chat_settings& c = config.chat;
	read_section("chat", config.chat, [](auto& s, auto&& visit) { for_each_chat_key(s, visit); });
	if (c.reply_delay_min_ms > c.reply_delay_max_ms) bad += std::format("{}chat.reply_delay_min_ms is above reply_delay_max_ms", bad.empty() ? "" : "; ");
	read_section("party", config.party, [](auto& s, auto&& visit) { for_each_party_key(s, visit); });
	if (config.party.answer_delay_min_ms > config.party.answer_delay_max_ms)
	{
		bad += std::format("{}party.answer_delay_min_ms is above answer_delay_max_ms", bad.empty() ? "" : "; ");
	}
	read_section("online", config.online, [](auto& s, auto&& visit) { for_each_online_key(s, visit); });
	if (config.online.max_backoff_seconds < config.online.backoff_seconds)
	{
		bad += std::format("{}online.max_backoff_seconds is below backoff_seconds", bad.empty() ? "" : "; ");
	}
	const ordered_json trade = read_section("trade", config.trade, [](auto& s, auto&& visit) { for_each_trade_key(s, visit); });
	read_key(trade, "rarity_source", config.trade.rarity_source);
	const std::string& rarity = config.trade.rarity_source;
	if (rarity != "drops" && rarity != "shop" && rarity != "none")
	{
		bad += std::format("{}trade.rarity_source = \"{}\" is not drops, shop or none", bad.empty() ? "" : "; ", rarity);
	}
	if (config.trade.confirm_delay_min_ms > config.trade.confirm_delay_max_ms)
	{
		bad += std::format("{}trade.confirm_delay_min_ms is above confirm_delay_max_ms", bad.empty() ? "" : "; ");
	}
	if (config.trade.rarity_rare_drop >= config.trade.rarity_common_drop)
	{
		bad += std::format("{}trade.rarity_rare_drop is not below rarity_common_drop", bad.empty() ? "" : "; ");
	}
	read_section("thoughts", config.thoughts, [](auto& s, auto&& visit) { for_each_thought_key(s, visit); });
	if (config.thoughts.default_lines > config.thoughts.max_reply_lines)
	{
		bad += std::format("{}thoughts.default_lines is above max_reply_lines", bad.empty() ? "" : "; ");
	}
	read_section("perf", config.perf, [](auto& s, auto&& visit) { for_each_perf_key(s, visit); });
	const ordered_json reports = read_section("reports", config.reports, [](auto& s, auto&& visit) { for_each_report_key(s, visit); });
	read_key(reports, "ignore_refusals", config.reports.ignore_refusals);
	const ordered_json shared = read_section("shared", config.shared, [](auto& s, auto&& visit) { for_each_shared_key(s, visit); });
	read_key(shared, "dir", config.shared.dir);
	if (config.shared.dir.empty()) bad += std::format("{}shared.dir is empty", bad.empty() ? "" : "; ");
	// The heartbeat comes a little after every save_seconds: twice that, so one slow tick never loses a live host its lock
	if (config.shared.lock_stale_seconds < 2 * config.shared.save_seconds)
	{
		bad += std::format("{}shared.lock_stale_seconds is under twice save_seconds", bad.empty() ? "" : "; ");
	}
	const ordered_json exploit = read_section("exploit", config.exploit, [](auto& s, auto&& visit) { for_each_exploit_key(s, visit); });
	read_key(exploit, "disabled_probes", config.exploit.disabled_probes);
	read_key(exploit, "zone_maps", config.exploit.zone_maps);   // HH-0779
	read_key(exploit, "warehouse_maps", config.exploit.warehouse_maps);   // HH-0780
	read_key(exploit, "shop_maps", config.exploit.shop_maps);             // HH-0780
	read_key(exploit, "aresden_building_maps", config.exploit.aresden_building_maps);   // HH-0781
	read_key(exploit, "elvine_building_maps", config.exploit.elvine_building_maps);
	read_key(exploit, "cityhall_maps", config.exploit.cityhall_maps);
	for (const auto& [name, prefixes] : {std::pair{"warehouse_maps", &config.exploit.warehouse_maps}, std::pair{"shop_maps", &config.exploit.shop_maps},
		std::pair{"aresden_building_maps", &config.exploit.aresden_building_maps}, std::pair{"elvine_building_maps", &config.exploit.elvine_building_maps},
		std::pair{"cityhall_maps", &config.exploit.cityhall_maps}})
	{
		// An empty prefix would match every map: the bank and sale probes would run anywhere
		if (std::any_of(prefixes->begin(), prefixes->end(), [](const std::string& prefix) { return prefix.empty(); }))
		{
			bad += std::format("{}exploit.{} holds an empty prefix", bad.empty() ? "" : "; ", name);
		}
	}
	if (config.exploit.probe_interval_seconds > config.exploit.pair_meet_timeout_seconds)
	{
		// HH-0779: a met pair waits for its lead's runner; past the meet timeout it parts before the probe could start
		hb::logger::warn("bots.json: exploit.probe_interval_seconds {} is above pair_meet_timeout_seconds {}; a met pair may part before its "
			"probe starts", config.exploit.probe_interval_seconds, config.exploit.pair_meet_timeout_seconds);
	}
	if (config.exploit.probe_max_ms < config.exploit.reply_timeout_ms)
	{
		bad += std::format("{}exploit.probe_max_ms is under reply_timeout_ms", bad.empty() ? "" : "; ");
	}
	if (config.exploit.settle_ms >= config.exploit.reply_timeout_ms)
	{
		// A probe that waited settle_ms after a send would be ended by the silence clock first
		bad += std::format("{}exploit.settle_ms is not under reply_timeout_ms", bad.empty() ? "" : "; ");
	}
	if ((config.exploit.settle_ms + 100) * 10 >= config.exploit.probe_max_ms)
	{
		// items.amount_sell sends up to 10 messages, each followed by settle_ms and a tick or two: it must finish inside probe_max_ms
		bad += std::format("{}exploit.settle_ms times 10 is not under probe_max_ms", bad.empty() ? "" : "; ");
	}
	if (config.exploit.trade_step_ms * 2 + config.exploit.settle_ms >= config.exploit.reply_timeout_ms)
	{
		// A paired probe waits up to two trade steps (a partner's step goes unseen by the lead's silence clock) and settle_ms between two
		// sends of the lead: the silence clock must not end it in between (HH-0780)
		bad += std::format("{}exploit.trade_step_ms x 2 + settle_ms is not under reply_timeout_ms", bad.empty() ? "" : "; ");
	}
	if (config.exploit.dye_first_id > config.exploit.dye_last_id)
	{
		bad += std::format("{}exploit.dye_first_id is above dye_last_id", bad.empty() ? "" : "; ");
	}
	if (config.exploit.enabled)
	{
		// The finders come from the population's own accounts (bot_population: min(population.max, pool_size) from accounts.start)
		const exploit_settings& e = config.exploit;
		const int bots = std::clamp(config.population.max, 1, std::max(config.accounts.pool_size, 1));
		const int first = config.accounts.start;
		const int odd = (bots + (first % 2 == 1 ? 1 : 0)) / 2;
		const int even = bots - odd;
		if (e.count_aresden > odd)
		{
			bad += std::format("{}exploit.count_aresden {} is above the {} odd-numbered accounts the population has", bad.empty() ? "" : "; ",
				e.count_aresden, odd);
		}
		if (e.count_elvine > even)
		{
			bad += std::format("{}exploit.count_elvine {} is above the {} even-numbered accounts the population has", bad.empty() ? "" : "; ",
				e.count_elvine, even);
		}
		if (e.count_aresden + e.count_elvine + e.count_traveller > bots)
		{
			bad += std::format("{}exploit counts ({} in all) are above the population's {} accounts", bad.empty() ? "" : "; ",
				e.count_aresden + e.count_elvine + e.count_traveller, bots);
		}
	}
	if (!bad.empty()) throw std::out_of_range(bad);
	return config;
}

/// <summary>Whether the account settings can make a name the server's bot rule accepts: bot- plus six digits (d-148).</summary>
/// <tags>bots.json, accounts, validation</tags>
static bool accounts_valid(const account_settings& accounts)
{
	namespace wire = hb::shared::net::bot;
	if (accounts.prefix != wire::account_prefix || accounts.digits != static_cast<int>(wire::account_digits))
	{
		hb::logger::error("bots.json: accounts must be prefix \"{}\" with {} digits (d-148); found \"{}\" with {}",
			wire::account_prefix, wire::account_digits, accounts.prefix, accounts.digits);
		return false;
	}
	if (accounts.start < 0 || accounts.pool_size < 1 || accounts.start + accounts.pool_size > 1000000)
	{
		hb::logger::error("bots.json: accounts start {} and pool_size {} leave the six-digit range", accounts.start, accounts.pool_size);
		return false;
	}
	return true;
}

std::filesystem::path resolve_config_path(const std::filesystem::path& config_dir, const std::string& path)
{
	const std::filesystem::path given(path);
	return given.is_absolute() ? given : config_dir / given;
}

std::optional<bot_config> load_or_create_config(const std::filesystem::path& config_dir)
{
	const std::filesystem::path file = config_dir / config_file_name;
	std::error_code ec;
	const bool exists = std::filesystem::exists(file, ec);
	if (ec)
	{
		// Unknown is not missing: writing now could truncate a file that is there
		hb::logger::error("Cannot tell whether {} exists ({})", file.string(), ec.message());
		return std::nullopt;
	}
	if (!exists)
	{
		const bot_config defaults = default_config();
		std::ofstream out(file, std::ios::binary | std::ios::trunc);
		out << to_json(defaults).dump(1, '\t') << '\n';
		if (!out)
		{
			hb::logger::error("Could not write {}", file.string());
			return std::nullopt;
		}
		hb::logger::log("Wrote {} with defaults", file.string());
		return defaults;
	}

	std::ifstream in(file, std::ios::binary);
	if (!in)
	{
		hb::logger::error("Could not read {}", file.string());
		return std::nullopt;
	}

	try
	{
		const ordered_json root = ordered_json::parse(in);
		bot_config config = from_json(root);
		if (!accounts_valid(config.accounts)) return std::nullopt;
		if (config.server.port < 1 || config.server.port > 65535)
		{
			hb::logger::error("bots.json: server.port {} is not a TCP port (1 to 65535)", config.server.port);
			return std::nullopt;
		}
		hb::logger::log("Loaded {}", file.string());
		return config;
	}
	catch (const nlohmann::json::exception& e)
	{
		hb::logger::error("{} is not valid ({}); fix or delete it, it is never rewritten", file.string(), e.what());
		return std::nullopt;
	}
	catch (const std::out_of_range& e)
	{
		hb::logger::error("{} is not valid ({}); fix or delete it, it is never rewritten", file.string(), e.what());
		return std::nullopt;
	}
}

} // namespace hb::bot_host
