// bot_intelligence.cpp: the mistake curve. Notes: bot_intelligence.h.

#include "bot_intelligence.h"
#include "bot_log_channels.h"
#include "log.h"
#include <algorithm>
#include <cmath>

namespace hb::bot_host
{

double mistake_chance(const intelligence_settings& settings, double intelligence)
{
	const double dullness = 1.0 - std::clamp(intelligence, 0.0, 1.0);
	if (dullness <= 0.0) return 0.0;
	return std::clamp(settings.peak_mistake_chance * std::pow(dullness, settings.curve_exponent), 0.0, 1.0);
}

double wits::chance(double scale) const
{
	return std::clamp(mistake_chance(curve, intelligence) * std::max(scale, 0.0), 0.0, 1.0);
}

bool wits::slips(std::mt19937& random, double scale) const
{
	const double p = chance(scale);
	if (p <= 0.0) return false;
	return std::uniform_real_distribution<double>(0.0, 1.0)(random) < p;
}

void wits::note(std::string_view account, std::string_view kind, std::string_view detail) const
{
	hb::logger::debug<hb::log_channel::brain>("{}: mistake {} (intelligence {:.2f}): {}", account, kind, intelligence, detail);
}

std::optional<std::size_t> runner_up(std::span<const double> scores, std::size_t chosen)
{
	std::optional<std::size_t> best;
	for (std::size_t i = 0; i < scores.size(); ++i)
	{
		if (i == chosen || scores[i] < 0.0) continue;
		if (!best || scores[i] > scores[*best]) best = i;
	}
	return best;
}

} // namespace hb::bot_host
