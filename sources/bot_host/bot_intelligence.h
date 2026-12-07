// bot_intelligence.h: the intelligence trait's one mistake curve (HH-0688, d-182): every deliberate mistake a bot makes, in every
// behaviour, rolls the same chance from the same slider. Pure apart from the log line: --brain-check runs it on seeded streams.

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

/// <summary>A bot's wits: its intelligence trait and the one curve every behaviour asks (HH-0688). A default wits never errs.</summary>
/// <tags>brain, intelligence, mistakes</tags>
/// <remarks>The user's ruling (d-182): one slider controls every aspect of intelligence, never one per aspect. A behaviour whose
/// decisions come far more often than another's may pass a scale, taken from its own existing setting, never a key of its own.</remarks>
struct wits
{
	double intelligence = 1.0;
	intelligence_settings curve;

	/// <summary>The chance of a mistake at one decision: the curve times scale, clamped to 0..1.</summary>
	double chance(double scale = 1.0) const;
	/// <summary>Whether this decision goes wrong. Draws from random only when the chance is above 0, so a bot at intelligence 1 uses its
	/// random stream exactly as it did before the trait existed.</summary>
	bool slips(std::mt19937& random, double scale = 1.0) const;
	/// <summary>One debug line on the brain log for a mistake made: the bot, the kind, its intelligence and what it did instead.</summary>
	void note(std::string_view account, std::string_view kind, std::string_view detail) const;
};

/// <summary>The best candidate other than chosen: the highest score among the others that are candidates (a score of 0 or more; a
/// negative score marks one that is not). nullopt when there is none. The runner-up target, spot or the like a slip takes instead.</summary>
/// <tags>brain, intelligence, mistakes</tags>
std::optional<std::size_t> runner_up(std::span<const double> scores, std::size_t chosen);

} // namespace hb::bot_host
