// bot_spots.cpp: the spot catalogue, the exp-per-hour estimate, danger, depth and William. Notes: bot_spots.h.

#include "bot_spots.h"
#include "bot_character.h"
#include "bot_config.h"
#include "bot_game_data.h"
#include "bot_knowledge.h"
#include "bot_magic.h"
#include "bot_map.h"
#include "bot_pit.h"
#include "bot_routes.h"
#include "bot_survival.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <map>

namespace hb::bot_host
{

spot_catalogue::spot_catalogue(const game_data& data, map_cache& maps, const travel_settings& settings)
	: m_data(data)
	, m_maps(maps)
	, m_settings(settings)
{
}

const std::vector<hunting_spot>& spot_catalogue::spots()
{
	if (!m_built) build();
	return m_spots;
}

const hunting_spot* spot_catalogue::find(std::string_view key)
{
	const auto& all = spots();
	const auto found = std::find_if(all.begin(), all.end(), [key](const hunting_spot& spot) { return spot.key() == key; });
	return found != all.end() ? &*found : nullptr;
}

/// <summary>The most common kind of a mix (a random cell's name in the logs and its kind for the death memory).</summary>
static int main_kind(const std::vector<mix_entry>& mix)
{
	const auto top = std::max_element(mix.begin(), mix.end(), [](const mix_entry& a, const mix_entry& b) { return a.weight < b.weight; });
	return top != mix.end() ? top->npc_config_id : -1;
}

/// <summary>A random-spawn map as the catalogue sees it: its grid, its generator's mix and the random monsters alive per walkable tile.</summary>
struct random_fill
{
	const map_grid* grid = nullptr;
	const std::vector<mix_entry>* mix = nullptr;
	double per_tile = 0.0;
};

/// <summary>Adds a kind to a spot's monsters from around it, or more of it when it is listed already.</summary>
static void add_roaming_kind(std::vector<mix_entry>& mix, int npc_config_id, double weight)
{
	if (weight <= 0.0) return;
	const auto known = std::find_if(mix.begin(), mix.end(), [npc_config_id](const mix_entry& entry)
	{
		return entry.roaming && entry.npc_config_id == npc_config_id;
	});
	if (known != mix.end()) known->weight += weight;
	else mix.push_back({npc_config_id, weight, true});
}

/// <summary>Adds to every spot the monsters that reach it from around (HH-0669 live run: 2ndmiddle's skeletons sit among the random
/// generator's golems and helhounds): spawn areas by the share of their area within reach tiles, and on a random-spawn map, for a spawn
/// area, the random monsters on the walkable tiles within reach. The random fill counts the spawn area's own tiles too: the generator
/// spawns on them like any other walkable tile. Spawn areas are spots [0, areas_end).</summary>
static void add_roaming(std::vector<hunting_spot>& spots, std::size_t areas_end, int reach,
	const std::map<std::string, random_fill, std::less<>>& fills)
{
	reach = std::max(reach, 0);
	std::vector<std::vector<mix_entry>> around(spots.size());
	for (std::size_t i = 0; i < spots.size(); ++i)
	{
		const hunting_spot& spot = spots[i];
		const int left = spot.x - reach;
		const int top = spot.y - reach;
		const int right = spot.x + spot.width - 1 + reach;
		const int bottom = spot.y + spot.height - 1 + reach;
		for (std::size_t j = 0; j < areas_end; ++j)
		{
			const hunting_spot& area = spots[j];
			if (j == i || area.map != spot.map) continue;
			const int width = std::min(right, area.x + area.width - 1) - std::max(left, area.x) + 1;
			const int height = std::min(bottom, area.y + area.height - 1) - std::max(top, area.y) + 1;
			if (width <= 0 || height <= 0) continue;
			const double share = static_cast<double>(width * height) / std::max(area.width * area.height, 1);
			for (const mix_entry& entry : area.mix) add_roaming_kind(around[i], entry.npc_config_id, entry.weight * share);
		}
		const auto fill = fills.find(spot.map);
		if (spot.random_cell || fill == fills.end()) continue;   // a random cell's own mix is the generator's already
		const map_grid& grid = *fill->second.grid;
		int walkable = 0;
		for (int y = std::max(top, 0); y <= std::min(bottom, grid.size_y() - 1); ++y)
		{
			for (int x = std::max(left, 0); x <= std::min(right, grid.size_x() - 1); ++x) walkable += grid.walkable(x, y) ? 1 : 0;
		}
		double total = 0.0;
		for (const mix_entry& entry : *fill->second.mix) total += entry.weight;
		if (total <= 0.0) continue;
		for (const mix_entry& entry : *fill->second.mix)
		{
			add_roaming_kind(around[i], entry.npc_config_id, walkable * fill->second.per_tile * entry.weight / total);
		}
	}
	for (std::size_t i = 0; i < spots.size(); ++i) spots[i].mix.insert(spots[i].mix.end(), around[i].begin(), around[i].end());
}

void spot_catalogue::build()
{
	m_built = true;
	const world_data& world = m_data.world();
	std::map<std::string, int, std::less<>> generated;   // per map, the monsters its spawn areas keep alive
	for (const spot_generator& generator : m_data.spot_generators())
	{
		generated[generator.map] += std::max(generator.max_mobs, 0);
		const map_info* info = world.find_map(generator.map);
		if (!info || !info->active || !m_data.npc(generator.npc_config_id) || generator.width <= 0 || generator.height <= 0 || generator.max_mobs <= 0)
		{
			continue;
		}
		// Generators on the same rectangle (the barracks' dummies and attack dummies) are one spot of their kinds by max_mobs: one key
		const auto same = std::find_if(m_spots.begin(), m_spots.end(), [&generator](const hunting_spot& spot)
		{
			return spot.map == generator.map && spot.x == generator.x && spot.y == generator.y && spot.width == generator.width
				&& spot.height == generator.height;
		});
		if (same != m_spots.end())
		{
			same->mix.push_back({generator.npc_config_id, static_cast<double>(generator.max_mobs)});
			same->max_mobs += generator.max_mobs;
			same->npc_config_id = main_kind(same->mix);
			continue;
		}
		hunting_spot spot{generator.map, generator.x, generator.y, generator.width, generator.height, generator.npc_config_id, generator.max_mobs};
		spot.mix = {{generator.npc_config_id, static_cast<double>(generator.max_mobs)}};
		m_spots.push_back(std::move(spot));
	}

	const std::size_t areas_end = m_spots.size();
	std::map<std::string, random_fill, std::less<>> fills;
	const int cell = std::max(m_settings.cell_tiles, 1);
	for (const auto& [name, info] : world.maps())
	{
		const std::vector<mix_entry>& mix = random_mix(info.random_level);
		if (!info.active || !info.random_mobs || mix.empty()) continue;
		const map_grid* grid = m_maps.get(name);
		if (!grid) continue;
		const int low = map_grid::edge_margin;
		const std::size_t first = m_spots.size();
		std::vector<int> cell_walkable;
		int map_walkable = 0;
		for (int cy = low; cy < grid->size_y() - low; cy += cell)
		{
			for (int cx = low; cx < grid->size_x() - low; cx += cell)
			{
				const int width = std::min(cell, grid->size_x() - low - cx);
				const int height = std::min(cell, grid->size_y() - low - cy);
				if (width <= 0 || height <= 0) continue;
				int walkable = 0;
				for (int y = cy; y < cy + height; ++y)
				{
					for (int x = cx; x < cx + width; ++x) walkable += grid->walkable(x, y) ? 1 : 0;
				}
				map_walkable += walkable;
				// A sliver at the edge counts against a whole cell, so it needs as many walkable tiles as a cell would
				if (walkable < m_settings.min_cell_walkable_share * cell * cell || walkable == 0) continue;
				hunting_spot spot{name, cx, cy, width, height, main_kind(mix), 0};
				spot.random_cell = true;
				spot.mix = mix;
				m_spots.push_back(std::move(spot));
				cell_walkable.push_back(walkable);
			}
		}
		// The generator fills the map up to maximum_object - 30 living objects, its spawn areas' monsters counted (process_random_spawns):
		// a cell's share of the rest by its walkable tiles
		const auto areas = generated.find(name);
		const int alive = std::max(info.maximum_object - 30 - (areas != generated.end() ? areas->second : 0), 0);
		for (std::size_t i = first; i < m_spots.size(); ++i)
		{
			const double share = map_walkable > 0 ? static_cast<double>(cell_walkable[i - first]) / map_walkable : 0.0;
			m_spots[i].max_mobs = std::max(static_cast<int>(std::lround(alive * share)), 1);
			// The mix in monsters alive in the cell, so it weighs against the monsters that reach it from around
			double total = 0.0;
			for (const mix_entry& entry : m_spots[i].mix) total += entry.weight;
			for (mix_entry& entry : m_spots[i].mix) entry.weight = total > 0.0 ? entry.weight / total * m_spots[i].max_mobs : 0.0;
		}
		if (map_walkable > 0) fills[name] = {grid, &mix, static_cast<double>(alive) / map_walkable};
	}
	add_roaming(m_spots, areas_end, m_settings.spot_reach_tiles, fills);
}

spell_fit_fn caster_fit(const magic_settings& magic, const game_data& data, const bot_character& character, const fighter& base, bot_time cast_cycle,
	bot_time cast_frames_ms, int health_potions, bool caster)
{
	if (!caster) return {};
	bot_character rested = character;
	rested.mp = std::max(character.max_mp, 0);   // a spot is judged as the bot is when it arrives
	const int potion_mp = mana_in_potions(data, character);
	const int gap = pit_gap(magic, cast_frames_ms);
	return [&magic, &data, rested = std::move(rested), base, cast_cycle, potion_mp, health_potions, gap](const npc_info& npc) -> std::optional<spell_fit>
	{
		const auto fight = spell_fighter(magic, data, rested, npc, base, cast_cycle, potion_mp, magic.area_spells);
		if (!fight) return std::nullopt;
		return spell_fit{fight->me, fight->cover >= magic.spot_mana_cover, pit_kill_seconds(magic, data, rested, potion_mp, health_potions, npc, cast_cycle, gap)};
	};
}

std::optional<pit_spot_rules> pit_spot_rules_of(const magic_settings& magic, bot_time cast_frames_ms)
{
	if (!magic.pit_tactic || !magic.area_spells) return std::nullopt;
	return pit_spot_rules{magic.pit_min_group, magic.pit_group_radius_tiles, pit_gap(magic, cast_frames_ms)};
}

/// <summary>A monster kind's target score for the fighter: a caster's by its best spell for the kind (its weapon's record of swings aside,
/// as the hunt does), else me's. short_of_mana: the caster's MP would not pay for the kill.</summary>
static target_score score_kind(const npc_info& npc, const fighter& me, const std::function<const monster_stats*(int)>& monster,
	const std::optional<spell_fit>& fit, bool& short_of_mana)
{
	short_of_mana = false;
	const monster_stats* learned = monster ? monster(npc.id) : nullptr;
	if (!fit) return score_target(npc, learned, me, 1);
	short_of_mana = !fit->enough_mana;
	monster_stats cast_record;
	if (learned)
	{
		cast_record = *learned;
		cast_record.swings_to_kill = 0.0;   // learned by the weapon: not the casts
		learned = &cast_record;
	}
	fighter caster = fit->me;
	caster.hp = me.hp;
	return score_target(npc, learned, caster, 1);
}

double prior_exp_per_hour(const travel_settings& settings, const game_data& data, const hunting_spot& spot, const fighter& me,
	const std::function<const monster_stats*(int)>& monster, const spell_fit_fn& by_spell, const std::optional<pit_spot_rules>& pits_rules)
{
	struct taken
	{
		double weight = 0.0;
		double seconds = 0.0;                  // to kill one, one at a time
		std::optional<double> pit_seconds;     // in a pit (HH-0748 step 7)
	};
	std::vector<taken> kinds;
	double total_weight = 0.0;
	double exp = 0.0;
	double pit_weight = 0.0;
	double veto_weight = 0.0;   // monsters that keep a pit off (try_start_pit's blockers): no pit prey, or too strong for it
	for (const mix_entry& entry : spot.mix)
	{
		if (entry.roaming) continue;   // the exp is the spot's own spawns'; what reaches it from around is danger (dangerous_share)
		total_weight += entry.weight;
		const npc_info* npc = data.npc(entry.npc_config_id);
		const bool dangerous = !npc || is_dangerous(*npc, me.level, me.max_hp);
		if (pits_rules && (dangerous || !pit_prey(*npc, pits_rules->gap))) veto_weight += entry.weight;
		if (dangerous) continue;
		bool short_of_mana = false;
		const std::optional<spell_fit> fit = by_spell ? by_spell(*npc) : std::nullopt;
		const target_score score = score_kind(*npc, me, monster, fit, short_of_mana);
		if (!score.eligible || short_of_mana) continue;
		exp += entry.weight * kill_exp(*npc, me.level);
		kinds.push_back({entry.weight, score.seconds_to_kill, fit ? fit->pit_kill_seconds : std::nullopt});
		if (kinds.back().pit_seconds) pit_weight += entry.weight;
	}
	if (total_weight <= 0.0 || exp <= 0.0) return 0.0;
	// The same density rule for a spawn area and a random cell (its share of the map's living monsters, spot_catalogue::build)
	const double area = static_cast<double>(std::max(spot.width * spot.height, 1));
	// The pit rate (HH-0748 step 7, design.md section 3): the kinds it would pit, when on average a pit's square (pit_group_radius_tiles each way)
	// holds pit_min_group of them (no more than the spot holds) and under one monster that vetoes it; never slower than one at a time
	bool pits = false;
	if (pits_rules && pits_rules->group > 0)
	{
		const double square = std::pow(2.0 * pits_rules->radius_tiles + 1.0, 2.0);
		const auto in_square = [&](double weight) { return std::min(weight / area * square, weight); };
		constexpr double count_epsilon = 1e-9;   // a density times the square is not exact in binary: the group size itself counts
		pits = in_square(pit_weight) >= pits_rules->group - count_epsilon && in_square(veto_weight) < 1.0;
	}
	double kill_seconds = 0.0;
	for (const taken& kind : kinds) kill_seconds += kind.weight * (pits && kind.pit_seconds ? std::min(kind.seconds, *kind.pit_seconds) : kind.seconds);
	const double search = std::clamp(settings.search_seconds * std::sqrt(area / std::max(spot.max_mobs, 1)) / 10.0, settings.min_search_seconds,
		std::max(settings.max_search_seconds, settings.min_search_seconds));
	return exp / total_weight / (search + kill_seconds / total_weight) * 3600.0;
}

bool too_strong(const npc_info& npc, const fighter& me, const std::function<const monster_stats*(int)>& monster, const spell_fit_fn& by_spell)
{
	if (is_dangerous(npc, me.level, me.max_hp) || !is_prey(npc)) return true;   // a monster that is no prey is a boss
	fighter rested = me;
	rested.hp = std::max(me.max_hp, 1);
	bool short_of_mana = false;   // not a danger: a kill it cannot pay for is only no prey (prior_exp_per_hour)
	return !score_kind(npc, rested, monster, by_spell ? by_spell(npc) : std::nullopt, short_of_mana).eligible;
}

double dangerous_share(const game_data& data, const hunting_spot& spot, const fighter& me, const std::function<const monster_stats*(int)>& monster,
	const spell_fit_fn& by_spell)
{
	double total = 0.0;
	double dangerous = 0.0;
	for (const mix_entry& entry : spot.mix)
	{
		const npc_info* npc = data.npc(entry.npc_config_id);
		if (!npc || npc->exp_max <= 0) continue;   // no monster
		total += entry.weight;
		if (too_strong(*npc, me, monster, by_spell)) dangerous += entry.weight;
	}
	return total > 0.0 ? dangerous / total : 0.0;
}

void apply_prey_gate(fighter& me, const travel_settings& settings)
{
	me.max_hit_share = settings.spot_max_hit_share;
	me.max_kill_risk = settings.spot_max_kill_risk;
	me.gate_min_level = settings.spot_gate_min_level;
}

double strongest_refused_share(const game_data& data, const hunting_spot& spot, const fighter& me,
	const std::function<const monster_stats*(int)>& monster, const spell_fit_fn& by_spell)
{
	fighter ungated = me;
	ungated.max_hit_share = 0.0;
	ungated.max_kill_risk = 0.0;
	double total = 0.0;
	double strongest = 0.0;
	for (const mix_entry& entry : spot.mix)
	{
		const npc_info* npc = data.npc(entry.npc_config_id);
		if (!npc || npc->exp_max <= 0) continue;
		total += entry.weight;
		// Only what the gate adds: a kind too strong already is the danger share's business
		if (too_strong(*npc, me, monster, by_spell) && !too_strong(*npc, ungated, monster, by_spell)) strongest = std::max(strongest, entry.weight);
	}
	return total > 0.0 ? strongest / total : 0.0;
}

bool out_hits(const npc_info& npc, const fighter& me)
{
	const int max_hp = std::max(me.max_hp, 1);
	if (is_dangerous(npc, me.level, max_hp) || npc.max_damage >= max_hp) return true;
	return me.level >= me.gate_min_level && me.max_hit_share > 0.0 && npc.max_damage > me.max_hit_share * max_hp;
}

bool out_casts(const npc_info& npc, const fighter& me, const std::function<const monster_stats*(int)>& monster, const spell_fit_fn& by_spell)
{
	if (npc.magic_level <= 0 || !is_prey(npc)) return false;
	fighter rested = me;
	rested.hp = std::max(me.max_hp, 1);
	rested.max_hit_share = rested.max_kill_risk = rested.min_damage_over_regen = 0.0;
	bool short_of_mana = false;
	return !score_kind(npc, rested, monster, by_spell ? by_spell(npc) : std::nullopt, short_of_mana).eligible;
}

double map_out_hit_share(const travel_settings& settings, const game_data& data, std::string_view map, const travel_input& input)
{
	const death_weighting rules = death_weighting_for(settings, std::max(input.me.level, 1));
	return population_danger_share(data, data.map_population(map), [&](const npc_info& npc)
	{
		if (out_hits(npc, input.me)) return true;
		if (settings.map_caster_rule && out_casts(npc, input.me, input.monster, input.by_spell)) return true;
		return settings.map_killer_min_danger > 0.0 && input.deaths
			&& kind_danger(*input.deaths, npc.id, input.play_seconds, rules) >= settings.map_killer_min_danger;
	});
}

std::vector<danger_zone> route_danger_zones(const travel_settings& settings, const game_data& data, std::string_view map, int level,
	const std::function<bool(int config_id)>& refused, const std::vector<death_record>* deaths, double play_seconds,
	const std::vector<tile_pos>& sightings)
{
	std::vector<danger_zone> zones;
	if (!settings.route_shun) return zones;
	const std::string on_map(map);
	const auto around = [&](tile_pos tile, int tiles, int npc, zone_kind::type kind)
	{
		zones.push_back({on_map, tile.x - tiles, tile.y - tiles, tile.x + tiles, tile.y + tiles, npc, kind});
	};
	const int margin = settings.route_shun_spawn_margin;
	for (const spot_generator& spot : data.spot_generators())
	{
		if (spot.map != map || !refused(spot.npc_config_id)) continue;
		zones.push_back({on_map, spot.x - margin, spot.y - margin, spot.x + spot.width - 1 + margin, spot.y + spot.height - 1 + margin, spot.npc_config_id,
			zone_kind::spawn});
	}
	if (deaths && settings.route_shun_killer_min_danger > 0.0)
	{
		const death_weighting rules = death_weighting_for(settings, std::max(level, 1));
		for (const death_record& death : *deaths)
		{
			if (death.map != map || death.killer_config < 0) continue;
			if (kind_danger(*deaths, death.killer_config, play_seconds, rules) >= settings.route_shun_killer_min_danger)
			{
				around({death.x, death.y}, settings.route_shun_death_tiles, death.killer_config, zone_kind::death);
			}
		}
	}
	if (settings.route_shun_sight_tiles > 0)
	{
		for (const tile_pos& seen : sightings) around(seen, settings.route_shun_sight_tiles, 0, zone_kind::sighting);
	}
	return zones;
}

double population_danger_share(const game_data& data, const std::vector<mix_entry>& population, const std::function<bool(const npc_info&)>& too_strong_of)
{
	double total = 0.0;
	double strong = 0.0;
	for (const mix_entry& entry : population)
	{
		const npc_info* npc = data.npc(entry.npc_config_id);
		if (!npc || npc->exp_max <= 0) continue;   // no monster
		total += entry.weight;
		if (too_strong_of(*npc)) strong += entry.weight;
	}
	return total > 0.0 ? strong / total : 0.0;
}

std::vector<int> dangerous_kinds(const game_data& data, const hunting_spot& spot, int level, int max_hp)
{
	std::vector<int> kinds;
	for (const mix_entry& entry : spot.mix)
	{
		const npc_info* npc = data.npc(entry.npc_config_id);
		if (npc && is_dangerous(*npc, level, max_hp)) kinds.push_back(entry.npc_config_id);
	}
	return kinds;
}

/// <summary>A matcher for the record of a spot: the brain file keys a spot by its map and corner.</summary>
static auto record_of(const hunting_spot& spot)
{
	return [&spot](const spot_stats& entry) { return entry.map == spot.map && entry.cell_x == spot.x && entry.cell_y == spot.y; };
}

const spot_stats* learned_at(const std::vector<spot_stats>& learned, const hunting_spot& spot)
{
	const auto found = std::find_if(learned.begin(), learned.end(), record_of(spot));
	return found != learned.end() ? &*found : nullptr;
}

double blended_exp_per_hour(const travel_settings& settings, double prior, const spot_stats* learned)
{
	const double weight = static_cast<double>(std::max(settings.prior_weight_seconds, 1));
	const double seconds = learned ? std::max(learned->seconds, 0.0) : 0.0;
	const double exp = learned ? std::max(learned->exp, 0.0) : 0.0;
	return (prior * weight / 3600.0 + exp) / (weight + seconds) * 3600.0;
}

double crowd_tolerance(double sociability)
{
	return 0.7 + 0.6 * std::clamp(sociability, 0.0, 1.0);
}

int free_crowd_players(const travel_settings& settings, double tolerance)
{
	return std::max(1, static_cast<int>(std::lround(settings.crowd_spot_players * std::max(tolerance, 0.1))));
}

double exploration_bonus(const travel_settings& settings, double curiosity, int total_visits, int visits)
{
	return std::clamp(curiosity, 0.0, 1.0) * settings.curiosity_weight
		* std::sqrt(std::log(static_cast<double>(std::max(total_visits, 0)) + 1.0) / (std::max(visits, 0) + 1.0));
}

void learn_visit(const travel_settings& settings, std::vector<spot_stats>& learned, const hunting_spot& spot, double seconds, double exp,
	int kills, int deaths, int potions, double bad_end, std::int64_t unix_now)
{
	auto found = std::find_if(learned.begin(), learned.end(), record_of(spot));
	if (found == learned.end())
	{
		spot_stats fresh;
		fresh.map = spot.map;
		fresh.cell_x = spot.x;
		fresh.cell_y = spot.y;
		learned.push_back(std::move(fresh));
		found = std::prev(learned.end());
	}
	spot_stats& entry = *found;
	entry.seconds += std::max(seconds, 0.0);
	entry.exp += std::max(exp, 0.0);
	entry.kills += std::max(kills, 0);
	entry.deaths += std::max(deaths, 0);
	entry.potions_used += std::max(potions, 0);
	entry.bad_ends += std::clamp(bad_end, 0.0, 1.0);
	++entry.visits;
	entry.last_unix = unix_now;
	// Older time fades: what it earned at level 30 says little at level 60
	const double window = static_cast<double>(std::max(settings.learn_window_seconds, 1));
	if (entry.seconds > window)
	{
		const double keep = window / entry.seconds;
		entry.seconds *= keep;
		entry.exp *= keep;
		entry.kills *= keep;
		entry.deaths *= keep;
		entry.damage_taken *= keep;
		entry.potions_used *= keep;
		entry.bad_ends *= keep;
	}
}

double bad_end_amount(const travel_settings& settings, bool died, bool flight_or_box, double max_hp_lost_share, int pack_breaks)
{
	if (died) return 1.0;
	const bool costly = flight_or_box && max_hp_lost_share >= settings.bad_end_hp_share;
	return (costly || pack_breaks >= settings.bad_end_pack_breaks) ? settings.bad_end_flight_share : 0.0;
}

double hp_lost_since(int arrival_hp, int lowest_hp, int max_hp)
{
	return max_hp > 0 ? static_cast<double>(std::max(arrival_hp - lowest_hp, 0)) / max_hp : 0.0;
}

bool charge_death(std::vector<spot_stats>& learned, const hunting_spot& spot, double already_counted)
{
	const auto found = std::find_if(learned.begin(), learned.end(), record_of(spot));
	if (found == learned.end()) return false;
	found->deaths += 1.0;
	found->bad_ends += std::max(1.0 - already_counted, 0.0);   // the closed visit counted part of it already
	return true;
}

int tiles_from_spot(const hunting_spot& spot, tile_pos tile)
{
	const int dx = std::max({spot.x - tile.x, 0, tile.x - (spot.x + spot.width - 1)});
	const int dy = std::max({spot.y - tile.y, 0, tile.y - (spot.y + spot.height - 1)});
	return std::max(dx, dy);
}

bool charge_bad_end(std::vector<spot_stats>& learned, const hunting_spot& spot, double amount)
{
	const auto found = std::find_if(learned.begin(), learned.end(), record_of(spot));
	if (found == learned.end()) return false;
	found->bad_ends += amount;
	return true;
}

bool died_leaving(const travel_settings& settings, const hunting_spot& spot, std::string_view death_map, std::int64_t seconds_since_close)
{
	return death_map == spot.map && seconds_since_close >= 0 && seconds_since_close <= settings.bad_end_seconds;
}

std::optional<int> doors_from(const world_data& world, const travel_settings& travel, std::string_view town, std::string_view map, int level,
	std::string_view enemy_town)
{
	if (town.empty()) return std::nullopt;
	const auto route = find_map_route(world, travel, town, map, level, enemy_town);
	return route ? std::optional<int>(static_cast<int>(route->size())) : std::nullopt;
}

std::optional<escape_door> escape_door_from(const world_data& world, const travel_settings& travel, const map_grid* grid, const escape_door_ask& ask)
{
	if (ask.max_tiles <= 0) return std::nullopt;
	// With no known depth here, "never deeper" cannot be judged: no run
	const std::optional<int> depth_here = doors_from(world, travel, ask.home_town, ask.map, ask.level, ask.enemy_town);
	if (!depth_here || (ask.shallower_than && *depth_here >= *ask.shallower_than)) return std::nullopt;
	const auto ran_from = [&](const std::string& map)
	{
		return ask.ran_from && std::find(ask.ran_from->begin(), ask.ran_from->end(), map) != ask.ran_from->end();
	};
	const auto nearest = [&](bool danger_filter)
	{
		std::optional<escape_door> best;
		std::set<std::string, std::less<>> judged;
		for (const teleport_row& row : world.teleports_from(ask.map))
		{
			if (row.dest_map == ask.map || ran_from(row.dest_map) || !judged.insert(row.dest_map).second) continue;
			const map_info* dest = world.find_map(row.dest_map);
			if (!dest || dest->recall_impossible || (!ask.enemy_town.empty() && (dest->location == ask.enemy_town || row.dest_map == ask.enemy_town))) continue;
			if (!map_admits_level(world, row.dest_map, ask.level)) continue;
			// Never a deeper floor: its doors from home no more than here (a map with no known way home is no refuge)
			const std::optional<int> depth_there = doors_from(world, travel, ask.home_town, row.dest_map, ask.level, ask.enemy_town);
			if (!depth_there || *depth_there > *depth_here) continue;
			if (danger_filter && ask.too_dangerous && ask.too_dangerous(row.dest_map)) continue;
			for (const tile_pos tile : world.door_tiles(ask.map, row.dest_map))
			{
				const int tiles = std::max(std::abs(tile.x - ask.from.x), std::abs(tile.y - ask.from.y));
				if (tiles > ask.max_tiles || (best && tiles >= best->tiles)) continue;
				if (grid && !grid->statically_reachable(ask.from, tile)) continue;
				best = escape_door{row.dest_map, tile, tiles, *depth_here};
			}
		}
		return best;
	};
	// A map whose every door leads somewhere too dangerous (dglv2's to helhound maps, HH-0773) still has a way out: the danger rule is dropped
	std::optional<escape_door> best = nearest(true);
	if (!best && ask.too_dangerous) best = nearest(false);
	return best;
}

std::vector<std::string> unknown_npc_kinds(const game_data& data, const std::vector<std::string>& kinds)
{
	std::vector<std::string> unknown;
	for (const std::string& kind : kinds)
	{
		const bool known = std::ranges::any_of(data.npcs(), [&kind](const auto& entry) { return entry.second.name == kind; });
		if (!known && std::ranges::find(unknown, kind) == unknown.end()) unknown.push_back(kind);
	}
	return unknown;
}

double map_danger_limit(const travel_settings& settings, double caution)
{
	return settings.map_max_danger_share * (settings.danger_caution_base - std::clamp(caution, 0.0, 1.0));
}

double map_refused_share(const travel_settings& settings, const game_data& data, std::string_view map, int level)
{
	if (level >= settings.map_refused_below_level || settings.map_refused_kinds.empty()) return 0.0;
	return population_danger_share(data, data.map_population(map), [&settings](const npc_info& npc)
	{
		return std::ranges::find(settings.map_refused_kinds, npc.name) != settings.map_refused_kinds.end();
	});
}

bool map_refused_closes(const travel_settings& settings, double refused_share, double danger_slack)
{
	const double floor = settings.map_refused_min_share;
	return refused_share > 0.0 && refused_share >= floor + std::clamp(danger_slack, 0.0, 1.0) * std::max(1.0 - floor, 0.0);
}

bool map_too_dangerous(const travel_settings& settings, const game_data& data, std::string_view map, const travel_input& input)
{
	if (map_refused_closes(settings, map_refused_share(settings, data, map, input.me.level), input.danger_slack)) return true;
	return settings.map_max_danger_share > 0.0 && map_out_hit_share(settings, data, map, input) > map_danger_limit(settings, input.me.caution);
}

std::string_view too_deep(const travel_settings& settings, int depth, const travel_input& input)
{
	const int past = depth - settings.deep_free_doors;
	if (past <= 0) return {};
	if (input.food == 0 && input.hunger >= 0 && input.hunger < settings.deep_min_hunger) return "too hungry to go that deep without food";
	if (input.health_potions < settings.deep_fight_potions) return "too few health potions to fight its way back out";
	if (input.can_recall) return {};
	if (input.health_potions < settings.deep_fight_potions + past * settings.deep_potions_per_door)
	{
		return "too few health potions for that depth, and no recall";
	}
	const double walk = static_cast<double>(depth) * settings.deep_walk_seconds_per_door;
	if (walk > input.logout_timeout_seconds * settings.deep_timeout_share) return "the walk home would outlast a logout, and no recall";
	return {};
}

std::string_view drained(const travel_settings& settings, int depth, int health_potions, bool can_recall, int food, int hunger)
{
	if (depth <= settings.deep_free_doors) return {};
	if (food == 0 && hunger >= 0 && hunger <= settings.deep_leave_hunger) return "hungry with no food";
	if (health_potions < settings.deep_leave_potions) return can_recall ? "low on health potions" : "low on health potions, and no recall";
	return {};
}

std::vector<tile_pos> spot_sample_tiles(const map_grid& grid, const hunting_spot& spot)
{
	constexpr int samples = 5;   // a side: samples x samples tiles
	std::vector<tile_pos> tiles;
	for (int i = 0; i < samples; ++i)
	{
		for (int j = 0; j < samples; ++j)
		{
			const tile_pos tile{spot.x + spot.width * (2 * i + 1) / (2 * samples), spot.y + spot.height * (2 * j + 1) / (2 * samples)};
			if (grid.walkable(tile.x, tile.y)) tiles.push_back(tile);
		}
	}
	return tiles;
}

bool spot_reachable(const map_grid& grid, tile_pos from, const hunting_spot& spot)
{
	const std::vector<tile_pos> tiles = spot_sample_tiles(grid, spot);
	return std::any_of(tiles.begin(), tiles.end(), [&](tile_pos tile) { return grid.statically_reachable(from, tile); });
}

bool spot_in_regions(const map_grid& grid, const std::set<std::uint32_t>& regions, const hunting_spot& spot)
{
	const std::vector<tile_pos> tiles = spot_sample_tiles(grid, spot);
	return std::any_of(tiles.begin(), tiles.end(), [&](tile_pos tile) { return regions.contains(grid.region_at(tile)); });
}

bool spot_reachable_by_doors(const world_data& world, const map_grid& grid, tile_pos from, const hunting_spot& spot)
{
	return spot_in_regions(grid, regions_reached(world, grid, {from}), spot);
}

spot_arrival arrival_at_spot(const world_data& world, const map_grid* grid, tile_pos here, const hunting_spot& spot)
{
	if (!grid || spot_reachable(*grid, here, spot)) return spot_arrival::visit;
	return spot_reachable_by_doors(world, *grid, here, spot) ? spot_arrival::by_doors : spot_arrival::unreachable;
}

bool william_lands_in_reach(const william_trip& trip, const hunting_spot& spot, const world_data& world, map_cache& maps)
{
	if (trip.dest_map != spot.map || trip.landing.x < 0 || trip.landing.y < 0) return true;
	const map_grid* grid = maps.get(spot.map);
	return !grid || spot_reachable_by_doors(world, *grid, trip.landing, spot);
}

double stay_bonus_share(const travel_settings& settings, int level)
{
	const int fade_level = std::max(settings.stay_bonus_fade_level, 2);
	const double floor = std::clamp(settings.stay_bonus_floor_share, 0.0, 1.0);
	const double left = std::clamp(static_cast<double>(fade_level - std::max(level, 1)) / (fade_level - 1), 0.0, 1.0);
	return floor + (1.0 - floor) * left;
}

std::string rank_breakdown(const travel_settings& settings, const std::vector<hunting_spot>& spots, const std::vector<spot_rank>& ranks,
	std::optional<std::size_t> chosen, int alternatives)
{
	std::map<std::string_view, int> closed;
	std::vector<std::size_t> open;
	for (std::size_t i = 0; i < ranks.size(); ++i)
	{
		if (ranks[i].eligible) open.push_back(i);
		else ++closed[ranks[i].why_not.empty() ? std::string_view("?") : ranks[i].why_not];
	}
	std::vector<std::pair<std::string_view, int>> by_count(closed.begin(), closed.end());
	std::stable_sort(by_count.begin(), by_count.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
	std::string text = "closed:";
	for (const auto& [why, count] : by_count) text += std::format(" {} {};", count, why);
	std::stable_sort(open.begin(), open.end(), [&](std::size_t a, std::size_t b) { return ranks[a].score > ranks[b].score; });
	std::vector<std::size_t> shown;
	if (chosen && *chosen < ranks.size()) shown.push_back(*chosen);
	for (std::size_t i : open)
	{
		if (static_cast<int>(shown.size()) >= alternatives + (chosen ? 1 : 0)) break;
		if (!chosen || i != *chosen) shown.push_back(i);
	}
	text += " ranked:";
	for (std::size_t i : shown)
	{
		const spot_rank& rank = ranks[i];
		const double bad_end_divisor = 1.0 + (rank.bad_ends + rank.pooled.bad_ends) * settings.bad_end_weight;
		text += std::format(" {}{} {:.0f} = exp/h {:.0f} x danger {:.2f} (map {:.0f}%) x deaths {:.2f} x curiosity {:.2f} x pool danger {:.2f} x crowd {:.2f}"
			" / bad ends {:.2f} (own {:.1f}, pool {:.1f}, evidence {:.2f} of {:.1f} h) / route {:.2f} x stay {:.2f};",
			chosen && i == *chosen ? "chosen " : "", rank.index < spots.size() ? spots[rank.index].key() : std::string("?"), rank.score, rank.estimate,
			std::pow(1.0 - rank.danger_share, settings.danger_weight), rank.map_danger * 100.0, rank.death_factor, 1.0 + rank.explore, rank.pooled.danger,
			rank.crowd * rank.pooled.crowd, bad_end_divisor, rank.bad_ends, rank.pooled.bad_ends, rank.pooled.evidence, rank.pooled.map_seconds / 3600.0,
			1.0 + rank.route_cost * settings.door_penalty, rank.stay);
	}
	return text;
}

/// <summary>rank_spots with the no-potion danger limit applied (potion_limit) or not, the strongest-kind rule (strong_rule) or not, and the
/// map rule (map_rule, HH-0783) or not.</summary>
static std::vector<spot_rank> rank_spots_at(const travel_settings& settings, const game_data& data, const std::vector<hunting_spot>& spots,
	const travel_input& input, bool potion_limit, bool strong_rule, bool map_rule)
{
	const world_data& world = data.world();
	const int level = std::max(input.me.level, 1);
	const std::string enemy(enemy_town_of(input.location));
	const std::string farm = home_farm_of(input.home_town);
	const double caution = std::clamp(input.me.caution, 0.0, 1.0);
	// With no health potion the limit shrinks and a slip does not widen it (HH-0737)
	const bool no_potions = potion_limit && input.health_potions <= 0;
	const double danger_limit = settings.max_danger_share * (settings.danger_caution_base - caution) * (no_potions ? settings.no_potion_danger_factor : 1.0);
	const double danger_cap = no_potions ? danger_limit
		: danger_limit + std::clamp(input.danger_slack, 0.0, 1.0) * std::max(1.0 - danger_limit, 0.0);
	const std::vector<spot_stats> none;
	const std::vector<spot_stats>& learned = input.learned ? *input.learned : none;
	const shared_reader* shared = input.shared && input.shared->pool ? input.shared : nullptr;
	const edge_cost_fn edges = shared ? shared_edge_costs(*shared->pool) : edge_cost_fn{};   // HH-0708: what its faction learned of the doors
	const std::map<std::string, double, std::less<>> map_seconds = shared ? shared_map_seconds(*shared) : std::map<std::string, double, std::less<>>{};
	const double stay_share = stay_bonus_share(settings, level);
	const auto faded = [stay_share](double bonus) { return 1.0 + (bonus - 1.0) * stay_share; };
	int total_visits = 0;
	for (const spot_stats& entry : learned) total_visits += entry.visits;
	const death_weighting death_rules = death_weighting_for(settings, level);

	// HH-0783: a map whose living monsters out-level it, as its destination or on the way (2ndmiddle's helhounds and trolls for a level 15-20
	// bot); the same limit form as danger_cap
	const double map_limit = map_danger_limit(settings, caution);
	const double map_cap = map_limit + std::clamp(input.danger_slack, 0.0, 1.0) * std::max(1.0 - map_limit, 0.0);
	std::map<std::string, double, std::less<>> map_shares;
	const auto map_share_of = [&](const std::string& map)
	{
		const auto known = map_shares.find(map);
		if (known != map_shares.end()) return known->second;
		return map_shares.emplace(map, map_out_hit_share(settings, data, map, input)).first->second;
	};
	// HH-0773: a map a refused kind lives on (2ndmiddle's helhounds) is shut under the gate level whatever the bot's caution
	const auto refused_on = [&](const std::string& map)
	{
		return map_refused_closes(settings, map_refused_share(settings, data, map, level), input.danger_slack);
	};

	// Routes, depths and danger zones per map: a catalogue has many spots on few maps
	struct map_reach
	{
		std::optional<int> cost;
		int depth = 0;
		std::vector<danger_zone> zones;
		const map_grid* grid = nullptr;   // set only when arrivals is known
		std::vector<tile_pos> arrivals;   // where it would stand on the map: its position, or the last door's landing tiles
		std::set<std::uint32_t> regions;  // the regions a walk and the map's doors onto itself lead to from arrivals (HH-0762)
		double map_danger = 0.0;          // HH-0783: the share of the map's living monsters that out-hit it
		double passed_danger = 0.0;       // and the largest of the maps the route passes through
		double route_deaths = 0.0;        // its deaths on those maps, weighted, x death_route_share
		bool refused = false;             // HH-0773: a refused kind shuts the map (map_refused_closes)
		bool passed_refused = false;      // or one of the maps the route passes through
	};
	std::map<std::string, map_reach, std::less<>> reach;
	const auto reach_of = [&](const std::string& map) -> const map_reach&
	{
		const auto known = reach.find(map);
		if (known != reach.end()) return known->second;
		map_reach entry;
		const auto route = find_map_route(world, settings, input.current_map, map, level, enemy, edges);
		if (route) entry.cost = route->empty() ? 0 : map_route_cost(world, settings, *route, input.current_map, edges);
		if (route && input.maps)
		{
			if (route->empty())
			{
				if (input.position) entry.arrivals.push_back(*input.position);
			}
			else
			{
				// A door to the initial point (-1,-1) lands anywhere: not checked, the hunt's arrival books it if need be
				const std::string& last = route->size() >= 2 ? (*route)[route->size() - 2] : input.current_map;
				bool anywhere = false;
				for (const teleport_row& row : world.teleports_from(last))
				{
					if (row.dest_map != map) continue;
					if (row.dest.x < 0 || row.dest.y < 0) anywhere = true;
					else entry.arrivals.push_back(row.dest);
				}
				if (anywhere) entry.arrivals.clear();
			}
			if (!entry.arrivals.empty()) entry.grid = input.maps->get(map);
			if (entry.grid) entry.regions = regions_reached(world, *entry.grid, entry.arrivals);
		}
		// Doors from its town; with no route from there, the doors from where it stands (never 0 for an unknown depth)
		entry.depth = doors_from(world, settings, input.home_town, map, level, enemy).value_or(route ? static_cast<int>(route->size()) : 0);
		entry.zones = danger_zones(data, {map}, level, input.me.max_hp);
		entry.map_danger = map_share_of(map);
		entry.refused = refused_on(map);
		for (std::size_t step = 0; route && step + 1 < route->size(); ++step)
		{
			const std::string& passed = (*route)[step];
			// A town is walked through inside its walls: its outskirts' monsters (aresden's orcs) never shut the maps beyond it (HH-0773)
			if (!is_town(passed))
			{
				entry.passed_danger = std::max(entry.passed_danger, map_share_of(passed));
				entry.passed_refused = entry.passed_refused || refused_on(passed);
			}
			if (!input.deaths) continue;
			for (const death_record& death : *input.deaths)
			{
				if (death.map == passed) entry.route_deaths += leveled_death_weight(death, input.play_seconds, death_rules) * settings.death_route_share;
			}
		}
		return reach.emplace(map, std::move(entry)).first->second;
	};

	std::vector<double> death_factors;
	if (input.deaths) death_factors = spot_death_factors(spots, *input.deaths, input.play_seconds, caution, death_rules);

	std::vector<spot_rank> ranks;
	ranks.reserve(spots.size());
	for (std::size_t i = 0; i < spots.size(); ++i)
	{
		const hunting_spot& spot = spots[i];
		spot_rank rank;
		rank.index = i;
		ranks.push_back(rank);
		spot_rank& out = ranks.back();
		const map_info* info = world.find_map(spot.map);
		if (std::find(settings.avoid_maps.begin(), settings.avoid_maps.end(), spot.map) != settings.avoid_maps.end())
		{
			out.why_not = "avoided map";
			continue;
		}
		if (input.map_cooling && input.map_cooling(spot.map))
		{
			out.why_not = "left for a lethal monster lately";
			continue;
		}
		if (input.spot_cooling && input.spot_cooling(spot))
		{
			out.why_not = "left for a crowd lately";
			continue;
		}
		if (info && info->recall_impossible)
		{
			out.why_not = "no recall there";
			continue;
		}
		if (!enemy.empty() && info && info->location == enemy)
		{
			out.why_not = "the other town's map";
			continue;
		}
		if (!map_admits_level(world, spot.map, level, settings.level_band_margin))
		{
			out.why_not = "outside the map's level band";
			continue;
		}
		if (!spot.random_cell && std::any_of(spot.mix.begin(), spot.mix.end(), [&](const mix_entry& entry)
		{
			const npc_info* npc = data.npc(entry.npc_config_id);
			return !entry.roaming && npc && is_dangerous(*npc, level, input.me.max_hp);
		}))
		{
			out.why_not = "its monster would kill it fast";
			continue;
		}
		const map_reach& where = reach_of(spot.map);
		if (!where.cost)
		{
			out.why_not = "unreachable";
			continue;
		}
		if (where.grid && !spot_in_regions(*where.grid, where.regions, spot))
		{
			out.why_not = why_not_region;
			continue;
		}
		if (!spot.random_cell && std::any_of(where.zones.begin(), where.zones.end(),
			[&spot](const danger_zone& zone) { return zone.overlaps(spot.map, spot.x, spot.y, spot.width, spot.height); }))
		{
			out.why_not = "next to monsters that would kill it fast";
			continue;
		}
		out.danger_share = dangerous_share(data, spot, input.me, input.monster, input.by_spell);
		if (out.danger_share > danger_cap)
		{
			out.why_not = "too many of the monsters about it are too strong for it";
			continue;
		}
		if (strong_rule && settings.spot_strong_kind_share > 0.0
			&& strongest_refused_share(data, spot, input.me, input.monster, input.by_spell) >= settings.spot_strong_kind_share)
		{
			out.why_not = "monsters about it out-hit it or cost too much to kill";
			continue;
		}
		out.map_danger = std::max(where.map_danger, where.passed_danger);
		if (map_rule && (where.refused || where.passed_refused))
		{
			out.why_not = where.refused ? why_not_map_out_hits : why_not_way_out_hits;
			continue;
		}
		if (map_rule && settings.map_max_danger_share > 0.0 && out.map_danger > map_cap)
		{
			out.why_not = where.map_danger > map_cap ? why_not_map_out_hits : why_not_way_out_hits;
			continue;
		}
		out.route_cost = *where.cost;
		out.depth = where.depth;
		if (const std::string_view deep = too_deep(settings, out.depth, input); !deep.empty())
		{
			out.why_not = deep;
			continue;
		}
		out.prior = prior_exp_per_hour(settings, data, spot, input.me, input.monster, input.by_spell, input.by_spell ? input.pits : std::nullopt);
		if (out.prior <= 0.0)
		{
			out.why_not = "nothing there it would take";
			continue;
		}
		const spot_stats* measured = learned_at(learned, spot);
		const double own_estimate = blended_exp_per_hour(settings, out.prior, measured);
		out.estimate = own_estimate;
		if (shared)
		{
			const auto on_map = map_seconds.find(spot.map);
			out.pooled = read_shared_spot(*shared, spot, settings.spot_reach_tiles, on_map != map_seconds.end() ? on_map->second : 0.0);
			out.estimate = blended_exp_per_hour(settings, blend_shared_prior(out.prior, out.pooled, settings.prior_weight_seconds), measured);
		}
		out.learned_hours = measured ? measured->seconds / 3600.0 : 0.0;
		out.visits = measured ? measured->visits : 0;
		out.bad_ends = measured ? std::max(measured->bad_ends, 0.0) : 0.0;
		out.spot_death_factor = i < death_factors.size() ? death_factors[i] : 1.0;
		out.death_factor = out.spot_death_factor * danger_factor(where.route_deaths, caution, death_rules);
		out.explore = exploration_bonus(settings, input.curiosity, total_visits, out.visits);
		// HH-0772: the stay-put bonuses fade with level (travel.stay_bonus_fade_level)
		if (spot.map == input.current_map) out.stay *= faded(settings.current_map_bonus);
		if (!farm.empty() && spot.map == farm) out.stay *= faded(settings.home_farm_bonus);
		if (!input.last_spot.empty() && spot.key() == input.last_spot) out.stay *= faded(settings.last_spot_bonus);
		double score = std::pow(1.0 - out.danger_share, settings.danger_weight) * out.death_factor * (1.0 + out.explore)
			/ (1.0 + out.route_cost * settings.door_penalty) * out.stay;
		if (input.crowd_players)
		{
			out.crowd = crowd_factor(input.crowd_players(spot), free_crowd_players(settings, input.crowd_tolerance), settings.crowd_penalty);
			score *= out.crowd;
		}
		out.own_score = own_estimate * score / (1.0 + out.bad_ends * settings.bad_end_weight);
		out.score = out.estimate * score * out.pooled.danger * out.pooled.crowd
			/ (1.0 + (out.bad_ends + out.pooled.bad_ends) * settings.bad_end_weight);
		out.shared_effect = out.own_score > 0.0 ? out.score / out.own_score : 1.0;
		out.eligible = true;
	}
	// d-197 "Low levels only": past travel.dummy_max_level a spot of training dummies is not hunted while a spot of real monsters is open
	if (level > settings.dummy_max_level)
	{
		const auto dummies_only = [&](const spot_rank& rank)
		{
			const std::vector<mix_entry>& mix = spots[rank.index].mix;
			bool any = false;
			for (const mix_entry& entry : mix)
			{
				if (entry.roaming) continue;
				const npc_info* npc = data.npc(entry.npc_config_id);
				if (!npc || !is_training_dummy(*npc)) return false;
				any = true;
			}
			return any;
		};
		if (std::any_of(ranks.begin(), ranks.end(), [&](const spot_rank& rank) { return rank.eligible && !dummies_only(rank); }))
		{
			for (spot_rank& rank : ranks)
			{
				if (!rank.eligible || !dummies_only(rank)) continue;
				rank.eligible = false;
				rank.why_not = "training dummies are for low levels (d-197)";
			}
		}
	}
	// A caster with no spot open by spell (its full MP pays for no kill yet) is ranked by its weapon: it always has somewhere to hunt
	const bool none_open = std::none_of(ranks.begin(), ranks.end(), [](const spot_rank& rank) { return rank.eligible; });
	if (none_open && input.by_spell)
	{
		travel_input by_weapon = input;
		by_weapon.by_spell = {};
		std::vector<spot_rank> weapon_ranks = rank_spots(settings, data, spots, by_weapon);
		for (spot_rank& rank : weapon_ranks) rank.by_weapon = true;
		return weapon_ranks;
	}
	return ranks;
}

std::vector<spot_rank> rank_spots(const travel_settings& settings, const game_data& data, const std::vector<hunting_spot>& spots,
	const travel_input& input)
{
	std::vector<spot_rank> ranks = rank_spots_at(settings, data, spots, input, true, true, true);
	// Nowhere to hunt under the tight rules: a bot with no potion keeps to the normal danger limit (d-193), one the map rule leaves nowhere
	// drops it (HH-0783), then one the strongest-kind rule leaves nowhere drops that too (HH-0729): it still moves like a real player
	const auto open = [](const std::vector<spot_rank>& list)
	{
		return std::any_of(list.begin(), list.end(), [](const spot_rank& rank) { return rank.eligible; });
	};
	if (open(ranks)) return ranks;
	const bool no_potions = input.health_potions <= 0;
	if (no_potions)
	{
		std::vector<spot_rank> normal = rank_spots_at(settings, data, spots, input, false, true, true);
		if (open(normal)) return normal;
	}
	for (const bool strong_rule : {true, false})   // the map rule dropped, then the strongest-kind rule as well
	{
		std::vector<spot_rank> loose = rank_spots_at(settings, data, spots, input, true, strong_rule, false);
		if (open(loose)) return loose;
		if (no_potions)
		{
			loose = rank_spots_at(settings, data, spots, input, false, strong_rule, false);
			if (open(loose)) return loose;
		}
	}
	// Last resort (HH-0729): the gate itself shuts every spot (a weak bot): it hunts by the old rules rather than have nowhere to go
	if (input.me.max_hit_share > 0.0 || input.me.max_kill_risk > 0.0)
	{
		travel_input ungated = input;
		ungated.me.max_hit_share = 0.0;
		ungated.me.max_kill_risk = 0.0;
		if (ungated.by_spell)
		{
			// A caster's spell fighters were built from the gated fighter: rebuild them gate-free
			const spell_fit_fn gated_fit = ungated.by_spell;
			ungated.by_spell = [gated_fit](const npc_info& npc)
			{
				auto fit = gated_fit(npc);
				if (fit) fit->me.max_hit_share = fit->me.max_kill_risk = 0.0;
				return fit;
			};
		}
		std::vector<spot_rank> old_rules = rank_spots_at(settings, data, spots, ungated, true, false, false);
		if (!open(old_rules) && no_potions) old_rules = rank_spots_at(settings, data, spots, ungated, false, false, false);
		if (open(old_rules))
		{
			for (spot_rank& rank : old_rules) rank.gate_dropped = true;
			return old_rules;
		}
	}
	return ranks;
}

std::optional<std::size_t> pick_spot(const std::vector<spot_rank>& ranks, double curiosity, std::mt19937& random, double tie_share)
{
	const double spread = std::clamp(curiosity, 0.0, 1.0) / 2.0;
	std::uniform_real_distribution<double> stretch(1.0 - spread, 1.0 + spread);
	std::vector<double> stretched(ranks.size(), 0.0);
	std::optional<std::size_t> best;
	for (std::size_t i = 0; i < ranks.size(); ++i)
	{
		if (!ranks[i].eligible) continue;
		stretched[i] = ranks[i].score * stretch(random);
		if (!best || stretched[i] > stretched[*best]) best = i;
	}
	if (!best) return best;
	// A tie (HH-0707): within tie_share of the best, the nearer spot, then the emptier one, then the higher random stretch
	const double floor = stretched[*best] * (1.0 - std::clamp(tie_share, 0.0, 1.0));
	for (std::size_t i = 0; i < ranks.size(); ++i)
	{
		if (!ranks[i].eligible || i == *best || stretched[i] < floor) continue;
		const spot_rank& a = ranks[i];
		const spot_rank& b = ranks[*best];
		const bool better = a.route_cost != b.route_cost ? a.route_cost < b.route_cost
			: a.pooled.others != b.pooled.others ? a.pooled.others < b.pooled.others : stretched[i] > stretched[*best];
		if (better) best = i;
	}
	return best;
}

std::optional<std::size_t> spot_avoided_by_pool(const std::vector<spot_rank>& ranks, std::size_t chosen)
{
	if (chosen >= ranks.size()) return std::nullopt;
	const auto undangered = [&](std::size_t i) { return ranks[i].score / std::max(ranks[i].pooled.danger, 1e-9); };
	std::optional<std::size_t> best;
	for (std::size_t i = 0; i < ranks.size(); ++i)
	{
		if (ranks[i].eligible && (!best || undangered(i) > undangered(*best))) best = i;
	}
	if (!best || *best == chosen || ranks[*best].pooled.danger >= 1.0 || undangered(*best) <= undangered(chosen)) return std::nullopt;
	return best;
}

std::optional<william_trip> william_route(const travel_settings& settings, const game_data& data, std::string_view location, int level,
	std::uint64_t gold, std::string_view from, std::string_view to, const shared_pool* pool)
{
	if (!settings.william) return std::nullopt;
	const std::string town = location == "aresden" || location == "elvine" ? std::string(location) : std::string();
	const std::string hall = cityhall_of(town);
	if (hall.empty()) return std::nullopt;   // a traveller or a hunter: the rows need a citizen of the town (and hunters are refused)
	const world_data& world = data.world();
	const std::string_view enemy = enemy_town_of(location);
	const edge_cost_fn edges = pool ? shared_edge_costs(*pool) : edge_cost_fn{};
	const auto direct = find_map_route(world, settings, from, to, level, enemy, edges);
	const auto to_hall = find_map_route(world, settings, from, hall, level, enemy, edges);
	if (!to_hall) return std::nullopt;
	const int hall_cost = to_hall->empty() ? 0 : map_route_cost(world, settings, *to_hall, from, edges);
	std::optional<william_trip> best;
	for (const paid_teleport& row : data.paid_teleports())
	{
		if (row.npc_name != "William" || row.source_location != town) continue;
		if (row.side != town && row.side != "both" && row.side != "all") continue;
		if (level < row.min_level || level >= row.max_level || !map_admits_level(world, row.dest_map, level)) continue;
		if (gold < static_cast<std::uint64_t>(std::max(row.cost, 0)) + static_cast<std::uint64_t>(std::max(settings.william_gold_reserve, 0))) continue;
		const auto onward = find_map_route(world, settings, row.dest_map, to, level, enemy, edges);
		if (!onward) continue;
		// The teleport is a leg of its own in the pool: from "william:<hall>" to the landing map, timed from the purchase
		const std::string teleport_from = "william:" + lowercase_map_name(hall);
		const int teleport = edges ? std::max(edges(route_edge{teleport_from, row.dest_map, false, settings.william_door_cost, 0}), 0) : settings.william_door_cost;
		const int via = hall_cost + teleport + (onward->empty() ? 0 : map_route_cost(world, settings, *onward, row.dest_map, edges));
		const int saving = direct ? (direct->empty() ? 0 : map_route_cost(world, settings, *direct, from, edges)) - via : settings.william_min_saving;
		if (saving < settings.william_min_saving || (best && saving <= best->saving)) continue;
		best = william_trip{row.id, hall, row.dest_map, row.cost, saving, {row.dest_x, row.dest_y}};
	}
	return best;
}

} // namespace hb::bot_host
