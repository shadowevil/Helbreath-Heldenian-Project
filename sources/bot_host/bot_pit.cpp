// bot_pit.cpp: the pit tactic's decisions (HH-0748 step 5). Notes: bot_pit.h.

#include "bot_pit.h"
#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_intelligence.h"
#include "bot_planner.h"
#include "bot_tasks.h"
#include "game/action/cast_range.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

namespace hb::bot_host
{

pit_group find_pit_group(const magic_settings& settings, const std::vector<tile_pos>& prey)
{
	pit_group best;
	for (const tile_pos centre : prey)
	{
		const int count = static_cast<int>(std::count_if(prey.begin(), prey.end(),
			[&](tile_pos tile) { return chebyshev(tile, centre) <= settings.pit_group_radius_tiles; }));
		if (count > best.count) best = {centre, count};
	}
	return best;
}

bool pit_kind_ok(const npc_info& npc, int gap)
{
	return npc.magic_level <= 0 && npc.attack_range < gap;
}

bool pit_prey(const npc_info& npc, int gap)
{
	return is_prey(npc) && !is_training_dummy(npc) && pit_kind_ok(npc, gap);
}

int pit_max_pack(const magic_settings& settings, double caution)
{
	const double pack = settings.pit_max_pack_base - settings.pit_max_pack_per_caution * std::clamp(caution, 0.0, 1.0);
	return std::max(static_cast<int>(std::floor(pack)), settings.pit_max_pack_min);
}

int pit_gap(const magic_settings& settings, bot_time cast_frames_ms)
{
	const double seconds = static_cast<double>(cast_frames_ms + std::max(settings.release_jitter_max_ms, settings.release_jitter_min_ms)) / 1000.0;
	const int walked = static_cast<int>(std::floor(seconds * settings.pit_closing_tiles_per_second));
	return std::max(settings.pit_gap_tiles, walked + 2);
}

std::string_view pit_refusal_name(pit_refusal::type why)
{
	switch (why)
	{
	case pit_refusal::none:          return "none";
	case pit_refusal::off:           return "pits off";
	case pit_refusal::no_area_spell: return "no area spell";
	case pit_refusal::small_group:   return "group too small";
	case pit_refusal::players:       return "a player near";
	case pit_refusal::vetoed:        return "a monster to keep clear of";
	case pit_refusal::hurt:          return "HP too low";
	case pit_refusal::ringed:        return "attackers next to it";
	case pit_refusal::under_attack:  return "hit from outside the group";
	case pit_refusal::potions:       return "too few health potions";
	case pit_refusal::poisoned:      return "poisoned";
	case pit_refusal::tired:         return "SP too low for the runs back";
	case pit_refusal::mana:          return "mana for too few area casts";
	case pit_refusal::weak_spell:    return "area spell too weak for the kind";
	case pit_refusal::threat:        return "group hits too hard";
	}
	return "?";
}

pit_refusal::type pit_vitals_refusal(const magic_settings& settings, const pit_entry& entry)
{
	constexpr double share_epsilon = 1e-9;   // a share times an HP is not exact in binary: the line itself passes
	const double max_hp = std::max(entry.max_hp, 1);
	if (entry.hp < settings.pit_enter_hp_share * max_hp - share_epsilon
		|| entry.hp - std::max(entry.burst, 0) < settings.pit_bail_hp_share * max_hp - share_epsilon) return pit_refusal::hurt;
	if (entry.health_potions < settings.pit_enter_potions) return pit_refusal::potions;
	if (entry.poisoned) return pit_refusal::poisoned;
	if (entry.sp < settings.pit_enter_sp_share * std::max(entry.max_sp, 0) - share_epsilon) return pit_refusal::tired;
	return pit_refusal::none;
}

pit_refusal::type pit_refusal_of(const magic_settings& settings, const pit_entry& entry)
{
	constexpr double share_epsilon = 1e-9;
	const double max_hp = std::max(entry.max_hp, 1);
	if (!settings.pit_tactic) return pit_refusal::off;
	if (entry.area_mana <= 0) return pit_refusal::no_area_spell;
	if (entry.group < settings.pit_min_group) return pit_refusal::small_group;
	if (entry.players_near > 0) return pit_refusal::players;
	if (entry.vetoed) return pit_refusal::vetoed;
	if (const pit_refusal::type vitals = pit_vitals_refusal(settings, entry); vitals != pit_refusal::none) return vitals;
	if (entry.adjacent >= settings.pit_bail_adjacent) return pit_refusal::ringed;
	if (entry.outside_hitter) return pit_refusal::under_attack;
	if (std::max(entry.mp, 0) + std::max(entry.potion_mp, 0) < settings.pit_min_area_casts * entry.area_mana) return pit_refusal::mana;
	if (entry.area_damage < settings.pit_kill_share * std::max(entry.kind_hp, 1.0) - share_epsilon) return pit_refusal::weak_spell;
	if (entry.group_threat >= settings.pit_max_threat_share * max_hp - share_epsilon) return pit_refusal::threat;
	return pit_refusal::none;
}

std::string_view pit_bail_name(pit_bail::type why)
{
	switch (why)
	{
	case pit_bail::none:           return "none";
	case pit_bail::hp:             return "hp";
	case pit_bail::surrounded:     return "surrounded";
	case pit_bail::mana:           return "out of mana";
	case pit_bail::interrupts:     return "casts cut off";
	case pit_bail::poisoned:       return "poisoned";
	case pit_bail::potions:        return "no health potion";
	case pit_bail::outside_hitter: return "hit from outside the pit";
	}
	return "?";
}

pit_bail::type pit_bail_of(const magic_settings& settings, const pit_bail_view& view)
{
	constexpr double share_epsilon = 1e-9;
	const double floor_share = std::min(settings.pit_bail_floor_share, settings.pit_bail_hp_share);
	const double line_share = std::max(settings.pit_bail_hp_share - std::max(view.late_share, 0.0), floor_share);
	if (view.hp - std::max(view.burst, 0) < line_share * std::max(view.max_hp, 1) - share_epsilon) return pit_bail::hp;
	if (view.adjacent >= settings.pit_bail_adjacent) return pit_bail::surrounded;
	if (view.mp < view.area_mana && view.mana_potions <= 0) return pit_bail::mana;
	if (view.interrupts_in_row >= settings.pit_bail_interrupts) return pit_bail::interrupts;
	if (view.poisoned) return pit_bail::poisoned;
	if (view.health_potions <= 0) return pit_bail::potions;
	if (view.outside_hitter) return pit_bail::outside_hitter;
	return pit_bail::none;
}

std::optional<pit_aim> pit_best_aim(tile_pos self, int reach, int clearance, const std::vector<tile_pos>& players,
	const std::vector<area_neighbour>& monsters)
{
	if (reach <= 0) return std::nullopt;
	std::optional<pit_aim> best;
	int best_from_self = 0;
	for (const area_neighbour& monster : monsters)
	{
		if (monster.contested || !monster.prey) continue;
		for (int dy = -reach; dy <= reach; ++dy)
		{
			for (int dx = -reach; dx <= reach; ++dx)
			{
				const std::optional<pit_aim> here = pit_aim_at(self, reach, clearance, players, monsters, {monster.tile.x + dx, monster.tile.y + dy});
				if (!here) continue;
				const tile_pos aim = here->tile;
				const int from_self = chebyshev(self, aim);
				const bool better = !best || here->count > best->count
					|| (here->count == best->count && (from_self > best_from_self
						|| (from_self == best_from_self && (aim.y < best->tile.y || (aim.y == best->tile.y && aim.x < best->tile.x)))));
				if (!better) continue;
				best = here;
				best_from_self = from_self;
			}
		}
	}
	return best;
}

std::optional<pit_aim> pit_aim_at(tile_pos self, int reach, int clearance, const std::vector<tile_pos>& players, const std::vector<area_neighbour>& monsters,
	tile_pos aim)
{
	constexpr double no_budget = std::numeric_limits<double>::infinity();   // a pit is a pack on purpose: only the vetoes stand
	constexpr int cast_limit = hb::shared::action::cast_range::rows_down;
	if (reach <= 0 || chebyshev(self, aim) <= reach || !in_cast_reach(self, aim, cast_limit)) return std::nullopt;
	const area_square square = scan_area(aim, reach, clearance, players, monsters, no_budget);
	const int count = square.vetoed ? 0 : static_cast<int>(square.hp_left.size());
	if (count == 0) return std::nullopt;
	return pit_aim{aim, count};
}

pit_slips roll_pit_slips(const magic_settings& settings, const wits& wit, std::mt19937& random)
{
	pit_slips slips;
	slips.skip = wit.slips(random);
	if (slips.skip) return slips;   // no pit: nothing else to get wrong
	if (wit.slips(random)) slips.stack_short = wit.count(random, std::clamp(settings.area_min_targets - 1, 1, std::max(settings.pit_slip_stack_max, 1)));
	slips.id_aim = wit.slips(random);
	if (wit.slips(random)) slips.gap_short = wit.count(random, std::max(settings.pit_slip_gap_tiles_max, 1));
	if (wit.slips(random))
	{
		slips.bail_late = std::clamp(wit.grow(settings.pit_slip_bail_mild, settings.pit_slip_bail_gross), 0.0, 1.0)
			* std::max(settings.pit_bail_hp_share - settings.pit_bail_floor_share, 0.0);
	}
	slips.habit_shield = wit.slips(random);
	return slips;
}

int pit_slip_gap(int gap, const pit_slips& slips)
{
	return std::max(gap - std::max(slips.gap_short, 0), 2);
}

bool pit_slips::any() const
{
	return skip || stack_short > 0 || id_aim || gap_short > 0 || bail_late > 0.0 || habit_shield;
}

std::string pit_slips::describe() const
{
	std::string text;
	const auto add = [&text](std::string_view part)
	{
		if (!text.empty()) text += "; ";
		text += part;
	};
	if (stack_short > 0) add(std::format("releases with {} fewer stacked", stack_short));
	if (id_aim) add("aims at a monster, not the best tile");
	if (gap_short > 0) add(std::format("lets the gap fall {} tiles short", gap_short));
	if (bail_late > 0.0) add(std::format("bails {:.0f}% of max HP late", bail_late * 100.0));
	if (habit_shield) add("shields out of habit");
	return text;
}

std::string_view pit_end_name(pit_end::type why)
{
	switch (why)
	{
	case pit_end::none:     return "none";
	case pit_end::cleared:  return "cleared";
	case pit_end::lost:     return "nothing came";
	case pit_end::timeout:  return "time limit";
	case pit_end::stamina:  return "out of stamina for a run back";
	case pit_end::no_spell: return "no area cast worth it (no MP, or one monster left)";
	case pit_end::leash:    return "past the leash";
	}
	return "?";
}

bool pit_end_early(pit_end::type why, int area_casts)
{
	if (why == pit_end::cleared) return false;
	return area_casts <= 0 || (why != pit_end::no_spell && why != pit_end::lost);
}

/// <summary>The held cast's move: release, drop or hold on (next_pit_step's second rule).</summary>
static pit_action::type held_cast_step(const magic_settings& settings, const pit_view& view)
{
	const bool close = view.nearest <= settings.pit_release_tiles;
	const bool held_out = view.held_ms >= settings.pit_hold_max_ms;
	if (view.best_count <= 0) return view.members == 0 || close || held_out ? pit_action::drop_cast : pit_action::hold;
	const int stacked = std::max(settings.area_min_targets - std::max(view.stack_short, 0), 1);
	return view.best_count >= stacked || close || held_out ? pit_action::release : pit_action::hold;
}

pit_step next_pit_step(const magic_settings& settings, const pit_view& view)
{
	const auto end = [](pit_end::type why) { return pit_step{pit_action::end, why}; };
	if (view.elapsed_ms >= static_cast<bot_time>(settings.pit_max_seconds) * 1000) return end(pit_end::timeout);
	if (view.holding) return {held_cast_step(settings, view)};
	if (view.walking || view.casting) return {};
	if (view.members == 0) return end(pit_end::cleared);
	if (view.beyond_leash) return end(pit_end::leash);
	if (view.coming == 0 && view.idle_ms >= settings.pit_idle_end_ms) return end(pit_end::lost);
	if (!view.has_spell) return end(pit_end::no_spell);
	if (view.nearest < view.gap)
	{
		// Step 5b: a walk opens the gap on the fastest monsters at no SP; it runs only for one coming deep inside it
		const bool run = view.coming > 0 && view.nearest_coming < view.gap - settings.pit_run_inside_tiles;
		if (run && view.sp < settings.pit_min_sp) return end(pit_end::stamina);
		return pit_step{pit_action::walk_back, pit_end::none, run};
	}
	if (view.coming < view.max_pack && view.untagged > 0 && view.tags < settings.pit_tag_casts) return {pit_action::tag};
	if (view.coming == 0 || view.best_count <= 0) return {};
	return {pit_action::precast};
}

void book_pit_precast(pit_cast_book& book, bot_time now)
{
	book.area_cast = true;
	book.released = false;
	book.precast_ms = now;
}

void clear_pit_cast(pit_cast_book& book)
{
	book.area_cast = false;
	book.released = false;
	book.precast_ms.reset();
}

bool note_pit_cast(pit_cast_book& book, cast_outcome outcome, bot_time now)
{
	if (outcome == cast_outcome::none) return false;
	if (outcome == cast_outcome::released)
	{
		book.last_release_ms = now;
		if (!book.area_cast) return false;
		++book.casts;
		book.interrupts_in_row = 0;
		clear_pit_cast(book);
		return true;
	}
	if (outcome == cast_outcome::interrupted && book.area_cast)
	{
		++book.interrupts;
		++book.interrupts_in_row;
	}
	clear_pit_cast(book);
	return false;
}

pit_aim_move::type held_aim_move(bool has_best, bool released, bool held_safe)
{
	if (has_best) return pit_aim_move::follow;
	return released || !held_safe ? pit_aim_move::abandon : pit_aim_move::keep;
}

std::optional<area_spell_pick> best_area_spell(const magic_settings& settings, const game_data& data, const bot_character& character, const npc_info& npc)
{
	std::optional<area_spell_pick> best;
	for (const auto& [id, spell] : data.magics())
	{
		if (area_reach(spell) <= 0 || role_of(spell) != spell_role::attack || !knows_spell(character, id)) continue;
		const double chance = cast_chance(character, spell);
		if (chance < settings.min_cast_chance) continue;
		const double damage = spell_damage(spell, character.stats.mag) * chance * spell_hit_chance(settings, character, spell, npc);
		if (!best || damage > best->damage) best = area_spell_pick{id, spell.mana_cost, damage};
	}
	return best;
}

int pit_cast_mana(const game_data& data, const std::optional<area_spell_pick>& strongest, const std::optional<group_choice>& pit_spell)
{
	const magic_info* cast = pit_spell ? data.magic(pit_spell->choice.magic_id) : nullptr;
	return strongest && cast ? std::max({strongest->mana, cast->mana_cost, 1}) : 0;
}

std::optional<double> pit_kill_seconds(const magic_settings& settings, const game_data& data, const bot_character& character, int potion_mp,
	int health_potions, const npc_info& npc, bot_time cast_cycle, int gap)
{
	if (!settings.area_spells || !pit_prey(npc, gap)) return std::nullopt;
	const int group = std::max(settings.pit_min_group, 1);
	const int kind_hp = std::max((npc.hp_min + npc.hp_max) / 2, 1);
	const std::optional<area_spell_pick> strongest = best_area_spell(settings, data, character, npc);
	const std::vector<int> others(static_cast<std::size_t>(group - 1), kind_hp);
	const std::optional<group_choice> pit_spell = choose_group_spell(settings, data, character, npc, kind_hp,
		[&](int) -> std::optional<std::vector<int>> { return others; });
	pit_entry entry;
	entry.group = group;
	entry.hp = character.max_hp;
	entry.max_hp = character.max_hp;
	entry.health_potions = health_potions;
	entry.sp = character.max_sp;   // it arrives rested
	entry.max_sp = character.max_sp;
	entry.mp = character.mp;
	entry.potion_mp = potion_mp;
	entry.area_mana = pit_cast_mana(data, strongest, pit_spell);
	entry.area_damage = strongest ? strongest->damage : 0.0;
	entry.kind_hp = kind_hp;
	entry.group_threat = static_cast<double>(group) * std::max(npc.max_damage, 0);
	if (pit_refusal_of(settings, entry) != pit_refusal::none || entry.area_damage <= 0.0) return std::nullopt;
	const double casts_to_kill = std::max(std::ceil(entry.kind_hp / entry.area_damage), 1.0);
	return casts_to_kill * static_cast<double>(cast_cycle) / 1000.0 / group;
}

std::optional<int> cheapest_spot_spell(const magic_settings& settings, const game_data& data, const bot_character& character)
{
	std::optional<int> best;
	int best_mana = 0;
	for (const auto& [id, spell] : data.magics())
	{
		if (area_reach(spell) > 0 || role_of(spell) != spell_role::attack || !knows_spell(character, id) || spell.mana_cost > character.mp
			|| cast_chance(character, spell) < settings.min_cast_chance)
		{
			continue;
		}
		if (!best || spell.mana_cost < best_mana)
		{
			best = id;
			best_mana = spell.mana_cost;
		}
	}
	return best;
}

} // namespace hb::bot_host
