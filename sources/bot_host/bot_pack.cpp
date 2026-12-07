// bot_pack.cpp: the pack rules. Notes: bot_pack.h.

#include "bot_pack.h"
#include "bot_planner.h"
#include "bot_world_view.h"
#include <algorithm>
#include <cstdlib>
#include <limits>

namespace hb::bot_host
{

/// <summary>The steps between two tiles, diagonals counted as one.</summary>
static int steps_between(tile_pos a, tile_pos b)
{
	return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

bool closing_in(const seen_entity& npc, tile_pos self, bot_time now, const pack_settings& settings)
{
	const int distance = steps_between(npc.tile, self);
	if (distance < 1 || distance > settings.closing_radius_tiles || npc.closing_steps < settings.closing_min_steps) return false;
	if (!npc.closing_ms || now - *npc.closing_ms > settings.closing_memory_ms) return false;
	return !(npc.player_last_ms && now - *npc.player_last_ms < courtesy_ms);
}

threat_count count_threat(const std::vector<pack_npc>& pack, tile_pos self)
{
	threat_count threat;
	long long sum_x = 0;
	long long sum_y = 0;
	for (const pack_npc& npc : pack)
	{
		const int distance = steps_between(npc.tile, self);
		if (distance <= 1 && (npc.attacking || npc.closing))
		{
			++threat.adjacent;
			threat.adjacent_damage += npc.max_damage;
		}
		else if (distance >= 2 && npc.closing)
		{
			++threat.closing;
			threat.closing_damage += npc.max_damage;
		}
		else
		{
			continue;
		}
		sum_x += npc.tile.x;
		sum_y += npc.tile.y;
	}
	const int counted = threat.engaged();
	threat.centre = counted > 0 ? tile_pos{static_cast<int>(sum_x / counted), static_cast<int>(sum_y / counted)} : self;
	return threat;
}

double adjacent_limit(const pack_settings& settings, double caution)
{
	return std::max(settings.max_adjacent_base - settings.max_adjacent_per_caution * std::clamp(caution, 0.0, 1.0), 1.0);
}

double disengage_limit(const pack_settings& settings, double caution)
{
	return std::max(settings.disengage_base - settings.disengage_per_caution * std::clamp(caution, 0.0, 1.0), 2.0);
}

bool should_back_off(const threat_count& threat, int hp, const pack_settings& settings, double caution)
{
	return threat.adjacent > adjacent_limit(settings, caution) && threat.adjacent_damage >= settings.back_off_min_threat_share * std::max(hp, 1);
}

/// <summary>The break-off test on an engaged count and its summed best hits, either of them weighted (pulls_pack).</summary>
static bool disengage_due(double engaged, double damage, int hp, const pack_settings& settings, double caution)
{
	return engaged >= disengage_limit(settings, caution) && damage >= settings.disengage_min_threat_share * std::max(hp, 1);
}

bool should_disengage(const threat_count& threat, int hp, const pack_settings& settings, double caution, int missed)
{
	return disengage_due(threat.engaged() - missed, threat.damage(), hp, settings, caution);
}

pack_neighbours neighbours_of(const std::vector<pack_npc>& pack, const pack_npc& target, const pack_settings& settings)
{
	pack_neighbours around;
	for (const pack_npc& npc : pack)
	{
		if (npc.id == target.id || npc.attacking || npc.closing || steps_between(npc.tile, target.tile) > settings.neighbour_radius_tiles) continue;
		++around.count;
		around.damage += npc.max_damage;
	}
	return around;
}

double edge_factor(int neighbours, const pack_settings& settings)
{
	return 1.0 / (1.0 + settings.edge_weight * std::max(neighbours, 0));
}

bool pulls_pack(const threat_count& threat, const pack_npc& target, const pack_neighbours& around, int hp, const pack_settings& settings,
	double caution)
{
	// The engaged ones are in the threat in full; the target joins in full; its idle neighbours may or may not
	const bool engaged = target.attacking || target.closing;
	const double weight = settings.idle_neighbour_weight;
	const double count = threat.engaged() + weight * around.count + (engaged ? 0 : 1);
	const double damage = threat.damage() + weight * around.damage + (engaged ? 0 : target.max_damage);
	return disengage_due(count, damage, hp, settings, caution);
}

std::vector<double> pack_values(const std::vector<double>& values, const std::vector<int>& neighbours, const std::vector<bool>& pulls,
	const std::vector<bool>& exempt, const pack_settings& settings)
{
	bool any_free = false;
	for (std::size_t i = 0; i < values.size(); ++i) any_free = any_free || (values[i] > 0.0 && (exempt[i] || !pulls[i]));
	std::vector<double> chosen(values.size());
	for (std::size_t i = 0; i < values.size(); ++i)
	{
		if (exempt[i]) chosen[i] = values[i];
		else if (pulls[i] && any_free) chosen[i] = -1.0;
		else chosen[i] = values[i] * edge_factor(neighbours[i], settings);
	}
	return chosen;
}

bool near_any(tile_pos tile, const std::vector<tile_pos>& others, int tiles)
{
	return std::any_of(others.begin(), others.end(), [&](tile_pos other) { return steps_between(tile, other) < tiles; });
}

int open_sides(tile_pos tile, const std::function<bool(tile_pos)>& open)
{
	int sides = 0;
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			if ((dx != 0 || dy != 0) && open({tile.x + dx, tile.y + dy})) ++sides;
		}
	}
	return sides;
}

std::optional<tile_pos> back_off_tile(tile_pos self, const std::vector<tile_pos>& pack, int min_tiles, int max_tiles,
	const std::function<bool(tile_pos)>& usable, const std::function<bool(tile_pos)>& open)
{
	std::optional<tile_pos> best;
	int best_score = std::numeric_limits<int>::min();
	int best_steps = 0;
	const int distance_cap = max_tiles + 2;
	for (int dy = -max_tiles; dy <= max_tiles; ++dy)
	{
		for (int dx = -max_tiles; dx <= max_tiles; ++dx)
		{
			const tile_pos tile{self.x + dx, self.y + dy};
			const int steps = steps_between(self, tile);
			if (steps < min_tiles) continue;
			int nearest = distance_cap;
			for (const tile_pos monster : pack) nearest = std::min(nearest, steps_between(monster, tile));
			if (nearest <= 1 || !usable(tile)) continue;
			// A tile farther from the pack is worth two open sides fewer: geometry of the choice, not a behaviour knob
			constexpr int distance_weight = 2;
			const int score = distance_weight * nearest - open_sides(tile, open);
			if (!best || score > best_score || (score == best_score && steps < best_steps))
			{
				best = tile;
				best_score = score;
				best_steps = steps;
			}
		}
	}
	return best;
}

bool box_in_risk(int free_sides, const threat_count& threat, const pack_settings& settings)
{
	return free_sides > 0 && free_sides <= settings.box_in_free_sides && threat.adjacent >= settings.box_in_min_adjacent;
}

std::vector<double> break_out_scores(const std::vector<pack_npc>& pack, tile_pos self)
{
	// A hit's worth of HP outweighs any best hit, so the damage only breaks ties: geometry of the choice, not a behaviour knob
	constexpr double damage_tie_break = 1e-6;
	std::vector<double> scores(pack.size(), -1.0);
	for (std::size_t i = 0; i < pack.size(); ++i)
	{
		if (steps_between(pack[i].tile, self) != 1) continue;
		scores[i] = std::max(1.0 / std::max(pack[i].hp_left, 1) - damage_tie_break * pack[i].max_damage, 0.0);
	}
	return scores;
}

std::optional<std::size_t> break_out_target(const std::vector<double>& scores)
{
	std::optional<std::size_t> best;
	for (std::size_t i = 0; i < scores.size(); ++i)
	{
		if (scores[i] >= 0.0 && (!best || scores[i] > scores[*best])) best = i;
	}
	return best;
}

std::optional<std::size_t> break_out_after_dry(const std::vector<double>& scores, std::size_t current, int dry_swings, int dry_limit)
{
	if (dry_swings < dry_limit || current >= scores.size()) return break_out_target(scores);
	std::vector<double> others = scores;
	others[current] = -1.0;
	const auto other = break_out_target(others);
	return other ? other : std::optional<std::size_t>(current);
}

int missed_closers(const wits& mind, std::mt19937& random, const threat_count& threat)
{
	if (threat.closing <= 0 || !mind.slips(random)) return 0;
	return mind.count(random, threat.closing);
}

} // namespace hb::bot_host
