// bot_intelligence.h: the intelligence trait's one mistake curve (HH-0688, d-182): every deliberate mistake a bot makes, in every
// behaviour, rolls the same chance from the same slider, and grows to the same size. Pure apart from the log line: --brain-check runs it on
// seeded streams.

#pragma once

#include "bot_config.h"
#include <cstddef>
#include <optional>
#include <random>
#include <span>
#include <string_view>

namespace hb::bot_host
{

/// <summary>The chance of a deliberate mistake at one decision: peak_mistake_chance x (1 - intelligence) ^ curve_exponent, intelligence
/// clamped to 0..1. Exactly 0 at intelligence 1 (perfect play), the peak at 0 (a new player).</summary>
/// <tags>brain, intelligence, mistakes</tags>
double mistake_chance(const intelligence_settings& settings, double intelligence);

/// <summary>How big a mistake made is (HH-0688 follow-up): (1 - intelligence) ^ size_exponent, intelligence clamped to 0..1. 0 at
/// intelligence 1 (a slip, if one came, stays the mildest kind), 1 at 0 (a new player's gross one).</summary>
/// <tags>brain, intelligence, mistakes</tags>
double mistake_size(const intelligence_settings& settings, double intelligence);

/// <summary>A bot's wits: its intelligence trait and the one curve every behaviour asks (HH-0688). A default wits never errs.</summary>
/// <tags>brain, intelligence, mistakes</tags>
/// <remarks>The user's ruling (d-182): one slider controls every aspect of intelligence, never one per aspect. A behaviour whose
/// decisions come far more often than another's may pass a scale, taken from its own existing setting, never a key of its own. How big a
/// mistake is comes from the same slider (size, grow, count, worse_pick): a bright bot's slip is the mild one, a new player's the gross
/// one. Every extra draw for the size is made only after a slip, so intelligence 1 draws nothing.</remarks>
struct wits
{
	double intelligence = 1.0;
	intelligence_settings curve;

	/// <summary>The chance of a mistake at one decision: the curve times scale, clamped to 0..1.</summary>
	double chance(double scale = 1.0) const;
	/// <summary>Whether this decision goes wrong. Draws from random only when the chance is above 0, so a bot at intelligence 1 uses its
	/// random stream exactly as it did before the trait existed.</summary>
	bool slips(std::mt19937& random, double scale = 1.0) const;
	/// <summary>How big its mistakes are, 0..1 (mistake_size).</summary>
	double size() const;
	/// <summary>A mistake's measure by its size: mild at size 0, gross at size 1, in between along the size. Exactly mild at size 0.</summary>
	double grow(double mild, double gross) const;
	/// <summary>How many of up to most things a slip gets wrong: 1, plus a uniform draw of up to size x (most - 1) more (rounded). Draws
	/// only when that room is at least one; 1 when most is under 2.</summary>
	int count(std::mt19937& random, int most) const;
	/// <summary>The candidate a slip takes instead of chosen: one of the best others (a score of 0 or more), drawn uniformly from the top
	/// 1 + size x (the others - 1), rounded; so a bright bot takes the runner-up and a new player any other. Draws only when there is more
	/// than one to draw from. nullopt when there is no other candidate.</summary>
	std::optional<std::size_t> worse_pick(std::span<const double> scores, std::size_t chosen, std::mt19937& random) const;
	/// <summary>One debug line on the brain log for a mistake made: the bot, the kind, its intelligence and what it did instead.</summary>
	void note(std::string_view account, std::string_view kind, std::string_view detail) const;
};

/// <summary>The depth-th best candidate other than chosen (depth 1 the best of them): among the others that are candidates (a score of 0
/// or more; a negative score marks one that is not), by score, ties to the lower index. nullopt when there are fewer than depth.</summary>
/// <tags>brain, intelligence, mistakes</tags>
std::optional<std::size_t> nth_best(std::span<const double> scores, std::size_t chosen, std::size_t depth);

/// <summary>The best candidate other than chosen (nth_best at depth 1). nullopt when there is none.</summary>
/// <tags>brain, intelligence, mistakes</tags>
std::optional<std::size_t> runner_up(std::span<const double> scores, std::size_t chosen);

} // namespace hb::bot_host
