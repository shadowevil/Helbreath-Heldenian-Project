// bot_stat_plan.h: how a bot spends its level-up points (HH-0665): its stat plan, chosen once from its build and personality, and the
// points of a request allocated by it. Pure: --brain-check runs it on made-up characters.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_knowledge.h"
#include <random>

namespace hb::bot_host
{

/// <summary>A bot's stat plan (HH-0655 plan section 4), the same every time for an account and seed.</summary>
/// <tags>brain, build, stat plan</tags>
/// <remarks>
/// - Warrior: STR:DEX:VIT 4:3:3 at heart, STR to each next weapon first (14 long sword, 28 broad sword, 40 claymore, 52 great sword);
///   about one in three leans on DEX (4), VIT rises with caution (2 to 4).
/// - Mage: INT:MAG:VIT 4:4:2 at heart, INT to each next spell first (18, 20, 24, 26, 34, 47, 67, 123), STR 15 on the way (a wand and the
///   melee before its spells); about one in three leans on MAG (5), VIT rises with caution (1 to 3).
/// - CHR (a shop discount only) is in about one plan in ten, at weight 1.
/// The leanings come from a draw on (account number, brain.seed) of its own, so they do not move when bots.json changes the
/// personality ranges; caution is the personality's.
/// </remarks>
stat_plan make_stat_plan(build_kind build, int account_number, int seed, const personality& traits);

/// <summary>The points of one request, by stat: each point goes to the stat furthest below its share of the plan's weights (its weight
/// over the points it holds above base, plus one), the stat of the first milestone not yet reached counting goal_boost times (with a
/// weight of at least 1, so a mage's STR milestone is reached); a stat at cap takes none. When no planned stat can take a point it goes to the lowest other stat under cap.</summary>
/// <tags>brain, stat plan, level-up points</tags>
/// <remarks>The sum is points, or less when every stat reaches cap; never a negative, never a stat past cap (the server's
/// max_stat_value, level_up_settings_handler). It works from the stats as they are, so a character whose stats were spent another way
/// (the random creation before HH-0663) is brought back towards its plan.</remarks>
stat_block allocate_points(const stat_plan& plan, const stat_block& stats, int points, int base, int cap);
constexpr double goal_boost = 2.0;

/// <summary>How many of the pool one visit to the stat window spends: all of it up to batch_whole_pool, else a share from 40% to all of
/// it by roll (0..1), at least batch_whole_pool.</summary>
/// <tags>brain, stat plan, pacing</tags>
int batch_points(int pool, double roll);
constexpr int batch_whole_pool = 9;

/// <summary>A deliberate mistake on a request (HH-0688): added with one point moved from the stat it gave most to another stat the plan
/// weights (drawn at random), one under cap with the point. The sum is unchanged and no stat passes cap, so the server takes it; added
/// unchanged when no such stat exists.</summary>
/// <tags>brain, stat plan, intelligence, mistakes</tags>
stat_block misplace_point(const stat_plan& plan, const stat_block& stats, const stat_block& added, int cap, std::mt19937& random);

/// <summary>misplace_point count times over (HH-0688: one point for a bright bot's slip, up to the whole batch for a new player's): each
/// keeps the sum and every cap, so the request stays one the server takes.</summary>
/// <tags>brain, stat plan, intelligence, mistakes</tags>
stat_block misplace_points(const stat_plan& plan, const stat_block& stats, const stat_block& added, int cap, int count, std::mt19937& random);

/// <summary>Whether a batch of points is due (HH-0733): its pacing time came and the bot is not busy, or the points have waited
/// grace_seconds (stats.spend_grace_seconds) since unspent_since, busy or not.</summary>
/// <tags>brain, stat plan, pacing</tags>
/// <remarks>The grace is the bound on unspent points; busy (a fight, a hit) may hold a batch only until then. The caller sends nothing
/// while the bot is dead or out of the game.</remarks>
bool stat_spend_due(bot_time now, bot_time spend_at, bot_time unspent_since, int grace_seconds, bool busy);

/// <summary>Whether a stat request may be planned and sent now (HH-0733): only in the game and alive; the grace never overrides this, so a
/// dead bot draws no plan and logs nothing each tick.</summary>
/// <tags>brain, stat plan</tags>
bool stat_can_send(bool dead, bool in_game);

/// <summary>The wait before a refused or unanswered stat request is asked again (HH-0733): refusal_retry_seconds, and refusal_slow_seconds
/// once more than refusal_slow_after refusals have happened in the session.</summary>
/// <tags>brain, stat plan, refusals</tags>
bot_time stat_retry_delay_ms(int refusals, const stats_settings& settings);

} // namespace hb::bot_host
