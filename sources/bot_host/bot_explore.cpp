// bot_explore.cpp: exploration of the present (HH-0792).

#include "bot_explore.h"
#include "bot_game_data.h"
#include "bot_planner.h"
#include "net_constants.h"
#include <algorithm>
#include <cmath>
#include <format>

namespace hb::bot_host
{

/// <summary>A belief whose weight on both counts is under this adds nothing over the prior, and is dropped (bookkeeping only: no
/// behaviour reads a weight this small).</summary>
constexpr double forgotten_weight = 0.02;

static int floor_div(int value, int divisor)
{
	return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}

/// <summary>Calls visit(cell_x, cell_y, cell) for every cell of cell_tiles that rect touches.</summary>
template <typename visitor>
static void for_each_cell(const tile_rect& rect, int cell_tiles, visitor&& visit)
{
	if (rect.tiles() <= 0 || cell_tiles <= 0) return;
	for (int cy = floor_div(rect.y, cell_tiles); cy <= floor_div(rect.y + rect.height - 1, cell_tiles); ++cy)
	{
		for (int cx = floor_div(rect.x, cell_tiles); cx <= floor_div(rect.x + rect.width - 1, cell_tiles); ++cx)
		{
			visit(cx, cy, tile_rect{cx * cell_tiles, cy * cell_tiles, cell_tiles, cell_tiles});
		}
	}
}

static void count_sight(place_counts& counts, const place_sight& sight)
{
	if (sight.player)
	{
		counts.players += 1.0;
		if (sight.hostile) counts.hostile += 1.0;
		return;
	}
	counts.monsters += 1.0;
	if (sight.lethal) counts.lethal += 1.0;
}

static double monster_weight(const place_belief& belief, const explore_settings& rules, bot_time now)
{
	return belief_weight(belief.coverage, belief.looked_ms, now, rules.monster_half_life_seconds);
}

static double player_weight(const place_belief& belief, const explore_settings& rules, bot_time now)
{
	return belief_weight(belief.coverage, belief.looked_ms, now, rules.player_half_life_seconds);
}

static double strongest_weight(const place_belief& belief, const explore_settings& rules, bot_time now)
{
	return std::max(monster_weight(belief, rules, now), player_weight(belief, rules, now));
}

tile_rect view_rect(tile_pos self)
{
	namespace view = hb::shared::view;
	return {self.x - view::RangeX + 1, self.y - view::RangeY + 1, 2 * view::RangeX - 1, 2 * view::RangeY - 1};
}

int overlap_tiles(const tile_rect& a, const tile_rect& b)
{
	const int width = std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x);
	const int height = std::min(a.y + a.height, b.y + b.height) - std::max(a.y, b.y);
	return width > 0 && height > 0 ? width * height : 0;
}

tile_rect spot_area(const hunting_spot& spot, int radius)
{
	const int grow = std::max(radius, 0);
	return {spot.x - grow, spot.y - grow, spot.width + 2 * grow, spot.height + 2 * grow};
}

double belief_weight(double coverage, bot_time looked_ms, bot_time now, int half_life_seconds)
{
	if (coverage <= 0.0 || half_life_seconds <= 0) return 0.0;
	const double age_seconds = now > looked_ms ? (now - looked_ms) / 1000.0 : 0.0;
	return std::clamp(coverage, 0.0, 1.0) * std::exp2(-age_seconds / half_life_seconds);
}

place_counts spot_prior(const hunting_spot& spot, const std::function<bool(int config_id)>& lethal)
{
	place_counts prior;
	if (spot.mix.empty())
	{
		prior.monsters = spot.max_mobs;
		if (lethal && lethal(spot.npc_config_id)) prior.lethal = prior.monsters;
		return prior;
	}
	// A random cell's mix holds shares of its max_mobs; a spawn area's, the monsters of each kind about it
	for (const mix_entry& entry : spot.mix)
	{
		const double count = spot.random_cell ? entry.weight * spot.max_mobs : entry.weight;
		prior.monsters += count;
		if (lethal && lethal(entry.npc_config_id)) prior.lethal += count;
	}
	return prior;
}

std::uint64_t place_beliefs::cell_key(int cell_x, int cell_y)
{
	return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cell_x)) << 32) | static_cast<std::uint32_t>(cell_y);
}

const place_belief* place_beliefs::find_in(const cell_map* cells, int cell_x, int cell_y) const
{
	if (!cells) return nullptr;
	const auto belief = cells->find(cell_key(cell_x, cell_y));
	return belief != cells->end() ? &belief->second : nullptr;
}

void place_beliefs::look(std::string_view map, tile_pos self, const std::vector<place_sight>& sights, const explore_settings& rules, bot_time now)
{
	auto found = m_maps.find(map);
	if (found == m_maps.end()) found = m_maps.emplace(std::string(map), cell_map{}).first;
	cell_map& cells = found->second;
	const tile_rect view = view_rect(self);
	const double cell_area = static_cast<double>(rules.cell_tiles) * rules.cell_tiles;
	for_each_cell(view, rules.cell_tiles, [&](int cx, int cy, const tile_rect& cell)
	{
		const int seen = overlap_tiles(view, cell);
		if (seen <= 0) return;
		const double share = seen / cell_area;
		const auto [belief, added] = cells.try_emplace(cell_key(cx, cy));
		// A part smaller than what the belief still weighs tells less than it: a thin edge strip as the bot walks off would drain it
		if (!added && share < strongest_weight(belief->second, rules, now)) return;
		if (added) ++m_size;
		place_counts fresh;
		for (const place_sight& sight : sights)
		{
			if (cell.contains(sight.tile) && view.contains(sight.tile)) count_sight(fresh, sight);
		}
		belief->second = {now, share, {fresh.monsters / seen, fresh.lethal / seen, fresh.players / seen, fresh.hostile / seen}};
	});
	if (m_size > static_cast<std::size_t>(std::max(rules.max_beliefs, 1))) forget(rules, now);
}

void place_beliefs::forget(const explore_settings& rules, bot_time now)
{
	// The forgotten first; then, still over, the least confident, down to seven eighths of the cap so this does not run every look
	for (auto& [name, cells] : m_maps)
	{
		m_size -= std::erase_if(cells, [&](const auto& entry) { return strongest_weight(entry.second, rules, now) < forgotten_weight; });
	}
	const std::size_t cap = static_cast<std::size_t>(std::max(rules.max_beliefs, 1));
	if (m_size > cap)
	{
		std::vector<double> weights;
		weights.reserve(m_size);
		for (const auto& [name, cells] : m_maps)
		{
			for (const auto& [key, belief] : cells) weights.push_back(strongest_weight(belief, rules, now));
		}
		const std::size_t drop = m_size - cap * 7 / 8;
		std::nth_element(weights.begin(), weights.begin() + static_cast<std::ptrdiff_t>(drop - 1), weights.end());
		const double floor = weights[drop - 1];
		std::size_t dropped = 0;
		for (auto& [name, cells] : m_maps)
		{
			for (auto entry = cells.begin(); entry != cells.end() && dropped < drop;)
			{
				if (strongest_weight(entry->second, rules, now) <= floor)
				{
					entry = cells.erase(entry);
					++dropped;
				}
				else
				{
					++entry;
				}
			}
		}
		m_size -= dropped;
	}
	std::erase_if(m_maps, [](const auto& entry) { return entry.second.empty(); });
}

place_expectation place_beliefs::expect(std::string_view map, const tile_rect& area, const place_counts& prior, const explore_settings& rules,
	bot_time now) const
{
	place_expectation expected;
	const int area_tiles = area.tiles();
	if (area_tiles <= 0) return expected;
	const auto found = m_maps.find(map);
	const cell_map* cells = found != m_maps.end() ? &found->second : nullptr;
	double monster_tiles = 0.0;
	double player_tiles = 0.0;
	double age_sum = 0.0;
	double weight_sum = 0.0;
	for_each_cell(area, rules.cell_tiles, [&](int cx, int cy, const tile_rect& cell)
	{
		const double tiles = overlap_tiles(area, cell);
		const place_belief* belief = find_in(cells, cx, cy);
		const double by_monster = belief ? monster_weight(*belief, rules, now) : 0.0;
		const double by_player = belief ? player_weight(*belief, rules, now) : 0.0;
		const place_counts seen = belief ? belief->per_tile : place_counts{};
		place_counts& out = expected.counts;
		out.monsters += tiles * (by_monster * seen.monsters + (1.0 - by_monster) * prior.monsters / area_tiles);
		out.lethal += tiles * (by_monster * seen.lethal + (1.0 - by_monster) * prior.lethal / area_tiles);
		out.players += tiles * (by_player * seen.players + (1.0 - by_player) * prior.players / area_tiles);
		out.hostile += tiles * (by_player * seen.hostile + (1.0 - by_player) * prior.hostile / area_tiles);
		monster_tiles += tiles * by_monster;
		player_tiles += tiles * by_player;
		if (belief)
		{
			const double weight = tiles * std::max(by_monster, by_player);
			age_sum += weight * (now > belief->looked_ms ? (now - belief->looked_ms) / 1000.0 : 0.0);
			weight_sum += weight;
		}
	});
	expected.monster_confidence = monster_tiles / area_tiles;
	expected.player_confidence = player_tiles / area_tiles;
	expected.looked = weight_sum > 0.0;
	expected.age_seconds = expected.looked ? age_sum / weight_sum : 0.0;
	return expected;
}

const place_belief* place_beliefs::find(std::string_view map, int cell_x, int cell_y) const
{
	const auto found = m_maps.find(map);
	return find_in(found != m_maps.end() ? &found->second : nullptr, cell_x, cell_y);
}

place_present present_in(const tile_rect& area, tile_pos self, const std::vector<place_sight>& sights)
{
	place_present present;
	const int area_tiles = area.tiles();
	if (area_tiles <= 0) return present;
	const tile_rect view = view_rect(self);
	present.coverage = static_cast<double>(overlap_tiles(view, area)) / area_tiles;
	for (const place_sight& sight : sights)
	{
		if (area.contains(sight.tile) && view.contains(sight.tile)) count_sight(present.counts, sight);
	}
	return present;
}

std::vector<surprise_finding> surprises_of(const place_expectation& expected, const place_present& present, const explore_settings& rules)
{
	std::vector<surprise_finding> findings;
	if (present.coverage <= 0.0) return findings;
	const auto differs = [&](double expect, double seen)
	{
		const double gap = std::abs(seen - expect);
		return gap >= rules.surprise_min_count && gap >= rules.surprise_threshold * std::max(expect, 1.0);
	};
	const double monsters = expected.counts.monsters * present.coverage;
	if (differs(monsters, present.counts.monsters)) findings.push_back({"monsters", monsters, present.counts.monsters});
	const double lethal = expected.counts.lethal * present.coverage;
	if (present.counts.lethal >= 1.0 && present.counts.lethal - lethal >= rules.surprise_threshold * std::max(lethal, 1.0))
	{
		findings.push_back({"lethal", lethal, present.counts.lethal});
	}
	const double players = expected.counts.players * present.coverage;
	if (differs(players, present.counts.players)) findings.push_back({"players", players, present.counts.players});
	return findings;
}

bool crowd_replans(const place_expectation& expected, const place_present& present, int free_players, double penalty, const explore_settings& rules)
{
	if (present.coverage <= 0.0) return false;
	const double players_now = present.counts.players + expected.counts.players * (1.0 - std::min(present.coverage, 1.0));
	return crowd_factor(players_now, free_players, penalty) < crowd_factor(expected.counts.players, free_players, penalty) * (1.0 - rules.replan_value_share);
}

/// <summary>"no monsters", "about 0.4 monsters", "1 monster", "5 monsters".</summary>
static std::string count_text(double count, std::string_view noun)
{
	if (count < 0.05) return std::format("no {}s", noun);
	if (count < 0.95) return std::format("about {:.1f} {}s", count, noun);
	const long whole = std::lround(count);
	return std::format("{} {}{}", whole, noun, whole == 1 ? "" : "s");
}

/// <summary>" (2 lethal)", " (a lethal one possible)" under half a one, "" under a twentieth.</summary>
static std::string part_text(double count, std::string_view what)
{
	if (count < 0.05) return {};
	if (count < 0.5) return std::format(" (a {} one possible)", what);
	return std::format(" ({} {})", std::lround(count), what);
}

static std::string counts_text(const place_counts& counts, double share)
{
	return count_text(counts.monsters * share, "monster") + part_text(counts.lethal * share, "lethal") + ", "
		+ count_text(counts.players * share, "player") + part_text(counts.hostile * share, "hostile");
}

std::string describe_present(std::string_view spot_key, const place_expectation& expected, const place_present& present,
	const std::vector<surprise_finding>& findings, bool replan)
{
	const double age = expected.age_seconds;
	const std::string source = expected.looked
		? std::format("its look {} ago, confidence {:.2f}", age < 90.0 ? std::format("{:.0f} s", age) : std::format("{:.0f} min", age / 60.0),
			std::max(expected.monster_confidence, expected.player_confidence))
		: std::string("its rough knowledge of the spot, no look yet");
	const std::string seen = counts_text(present.counts, 1.0);
	if (findings.empty()) return std::format("at {}: as expected ({}), sees {}; hunts on", spot_key, source, seen);
	std::string reading;
	bool lethal = false;
	for (const surprise_finding& finding : findings)
	{
		if (!reading.empty()) reading += "; ";
		if (finding.fact == "monsters")
		{
			reading += finding.seen < finding.expected ? "fewer monsters than it thought: others hunt it or it was cleared"
				: "more monsters than it thought";
		}
		else if (finding.fact == "players")
		{
			reading += finding.seen > finding.expected ? std::format("{} players work it", std::lround(finding.seen))
				: std::string("the players it expected have gone");
		}
		else
		{
			lethal = true;
			reading += std::format("{} lethal it did not expect", std::lround(finding.seen));
		}
	}
	const std::string_view action = replan ? "chooses again" : lethal ? "keeps its exit ready" : "hunts on";
	return std::format("at {}: expected {} ({}); sees {}: {}; {}", spot_key, counts_text(expected.counts, present.coverage), source, seen, reading, action);
}

} // namespace hb::bot_host
