// bot_stat_plan.cpp: stat plans and their allocation. Notes: bot_stat_plan.h.

#include "bot_stat_plan.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace hb::bot_host
{

// Packet-order indices of the milestone stats
constexpr int str_index = 0;
constexpr int int_index = 3;

constexpr std::uint64_t plan_salt = 0x53544154504C414Eull;   // "STATPLAN": a draw of its own, apart from the personality's
constexpr double leaning_chance = 0.33;
constexpr double charisma_chance = 0.10;

stat_plan make_stat_plan(build_kind build, int account_number, int seed, const personality& traits)
{
	std::uint64_t state = ((static_cast<std::uint64_t>(static_cast<std::uint32_t>(account_number)) << 32)
		| static_cast<std::uint32_t>(seed)) ^ plan_salt;
	next_mix(state);
	const bool leaning = next_unit(state) < leaning_chance;
	const bool charisma = next_unit(state) < charisma_chance;
	const int caution_points = static_cast<int>(std::lround(std::clamp(traits.caution, 0.0, 1.0) * 2.0));

	stat_plan plan;
	plan.build = build;
	stat_block& weights = plan.weights;
	if (build == build_kind::mage)
	{
		weights.intel = 4;
		weights.mag = leaning ? 5 : 4;
		weights.vit = 1 + caution_points;
		for (const int intel : {18, 20}) plan.goals.push_back({int_index, intel});
		plan.goals.push_back({str_index, 15});
		for (const int intel : {24, 26, 34, 47, 67, 123}) plan.goals.push_back({int_index, intel});
	}
	else
	{
		weights.str = 4;
		weights.dex = leaning ? 4 : 3;
		weights.vit = 2 + caution_points;
		for (const int str : {14, 28, 40, 52}) plan.goals.push_back({str_index, str});
	}
	weights.chr = charisma ? 1 : 0;
	return plan;
}

/// <summary>The stat of the first milestone not reached (and not at cap); -1 when none is left.</summary>
static int active_goal(const stat_plan& plan, const stat_block& stats, int cap)
{
	for (const stat_goal& goal : plan.goals)
	{
		if (goal.stat < 0 || goal.stat >= stat_block::count) continue;
		const int value = stats.value(goal.stat);
		if (value < goal.value && value < cap) return goal.stat;
	}
	return -1;
}

/// <summary>The stat the next point goes to (see allocate_points); -1 when every stat is at cap.</summary>
static int next_stat(const stat_plan& plan, const stat_block& stats, int base, int cap)
{
	const int goal = active_goal(plan, stats, cap);
	int best = -1;
	double best_need = 0.0;
	for (int i = 0; i < stat_block::count; ++i)
	{
		// A milestone's stat takes points even when the plan gives it no share (a mage's STR 15)
		const int weight = i == goal ? std::max(plan.weights.value(i), 1) : plan.weights.value(i);
		if (weight <= 0 || stats.value(i) >= cap) continue;
		const double boost = i == goal ? goal_boost : 1.0;
		const double need = weight * boost / static_cast<double>(std::max(stats.value(i) - base, 0) + 1);
		if (best < 0 || need > best_need)
		{
			best = i;
			best_need = need;
		}
	}
	if (best >= 0) return best;
	// Every planned stat is at cap: the lowest other one under it
	for (int i = 0; i < stat_block::count; ++i)
	{
		if (stats.value(i) < cap && (best < 0 || stats.value(i) < stats.value(best))) best = i;
	}
	return best;
}

stat_block allocate_points(const stat_plan& plan, const stat_block& stats, int points, int base, int cap)
{
	stat_block added;
	stat_block now = stats;
	for (int left = std::max(points, 0); left > 0; --left)
	{
		const int stat = next_stat(plan, now, base, cap);
		if (stat < 0) break;
		++added.value(stat);
		++now.value(stat);
	}
	return added;
}

int batch_points(int pool, double roll)
{
	if (pool <= batch_whole_pool) return std::max(pool, 0);
	const int share = static_cast<int>(std::lround(pool * (0.4 + 0.6 * std::clamp(roll, 0.0, 1.0))));
	return std::clamp(share, batch_whole_pool, pool);
}

bool stat_spend_due(bot_time now, bot_time spend_at, bot_time unspent_since, int grace_seconds, bool busy)
{
	if (now >= unspent_since + static_cast<bot_time>(grace_seconds) * 1000) return true;
	return now >= spend_at && !busy;
}

bool stat_can_send(bool dead, bool in_game)
{
	return in_game && !dead;
}

bot_time stat_retry_delay_ms(int refusals, const stats_settings& settings)
{
	return static_cast<bot_time>(refusals > settings.refusal_slow_after ? settings.refusal_slow_seconds : settings.refusal_retry_seconds) * 1000;
}

stat_block misplace_point(const stat_plan& plan, const stat_block& stats, const stat_block& added, int cap, std::mt19937& random)
{
	int from = -1;
	for (int i = 0; i < stat_block::count; ++i)
	{
		if (added.value(i) > 0 && (from < 0 || added.value(i) > added.value(from))) from = i;
	}
	if (from < 0) return added;
	std::vector<int> to;
	for (int i = 0; i < stat_block::count; ++i)
	{
		if (i != from && plan.weights.value(i) > 0 && stats.value(i) + added.value(i) < cap) to.push_back(i);
	}
	if (to.empty()) return added;
	const int pick = to[std::uniform_int_distribution<std::size_t>(0, to.size() - 1)(random)];
	stat_block moved = added;
	--moved.value(from);
	++moved.value(pick);
	return moved;
}

stat_block misplace_points(const stat_plan& plan, const stat_block& stats, const stat_block& added, int cap, int count, std::mt19937& random)
{
	stat_block moved = added;
	for (int i = 0; i < count; ++i) moved = misplace_point(plan, stats, moved, cap, random);
	return moved;
}

} // namespace hb::bot_host
