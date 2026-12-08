// bot_pit.cpp: the pit tactic's decisions (HH-0748 step 5). Notes: bot_pit.h.

#include "bot_pit.h"
#include "bot_character.h"
#include "bot_game_data.h"
#include "bot_tasks.h"
#include "game/action/cast_range.h"
#include <algorithm>
#include <cmath>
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

bool pit_entry_ok(const magic_settings& settings, const pit_entry& entry)
{
	return settings.pit_tactic && entry.knows_area_spell && entry.group >= settings.pit_min_group && entry.players_near == 0 && !entry.vetoed
		&& !entry.on_cooldown;
}

std::optional<pit_aim> pit_best_aim(tile_pos self, int reach, int clearance, const std::vector<tile_pos>& players,
	const std::vector<area_neighbour>& monsters)
{
	if (reach <= 0) return std::nullopt;
	constexpr double no_budget = std::numeric_limits<double>::infinity();   // a pit is a pack on purpose: only the vetoes stand
	constexpr int cast_limit = hb::shared::action::cast_range::rows_down;
	std::optional<pit_aim> best;
	int best_from_self = 0;
	for (const area_neighbour& monster : monsters)
	{
		if (monster.contested || !monster.prey) continue;
		for (int dy = -reach; dy <= reach; ++dy)
		{
			for (int dx = -reach; dx <= reach; ++dx)
			{
				const tile_pos aim{monster.tile.x + dx, monster.tile.y + dy};
				const int from_self = chebyshev(self, aim);
				if (from_self <= reach || !in_cast_reach(self, aim, cast_limit)) continue;
				const area_square square = scan_area(aim, reach, clearance, players, monsters, no_budget);
				const int count = square.vetoed ? 0 : static_cast<int>(square.hp_left.size());
				if (count == 0) continue;
				const bool better = !best || count > best->count
					|| (count == best->count && (from_self > best_from_self
						|| (from_self == best_from_self && (aim.y < best->tile.y || (aim.y == best->tile.y && aim.x < best->tile.x)))));
				if (!better) continue;
				best = pit_aim{aim, count};
				best_from_self = from_self;
			}
		}
	}
	return best;
}

std::string_view pit_end_name(pit_end::type why)
{
	switch (why)
	{
	case pit_end::none:     return "none";
	case pit_end::cleared:  return "cleared";
	case pit_end::lost:     return "nothing came";
	case pit_end::timeout:  return "time limit";
	case pit_end::stamina:  return "out of stamina for a walk back";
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
	return view.best_count >= settings.area_min_targets || close || held_out ? pit_action::release : pit_action::hold;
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
		return view.sp < settings.pit_min_sp ? end(pit_end::stamina) : pit_step{pit_action::walk_back};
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
		clear_pit_cast(book);
		return true;
	}
	if (outcome == cast_outcome::interrupted && book.area_cast) ++book.interrupts;
	clear_pit_cast(book);
	return false;
}

pit_aim_move::type held_aim_move(bool has_best, bool released, bool held_safe)
{
	if (has_best) return pit_aim_move::follow;
	return released || !held_safe ? pit_aim_move::abandon : pit_aim_move::keep;
}

bool knows_area_spell(const magic_settings& settings, const game_data& data, const bot_character& character)
{
	return std::any_of(data.magics().begin(), data.magics().end(), [&](const auto& entry)
	{
		const magic_info& spell = entry.second;
		return area_reach(spell) > 0 && role_of(spell) == spell_role::attack && knows_spell(character, spell.id)
			&& cast_chance(character, spell) >= settings.min_cast_chance;
	});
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
