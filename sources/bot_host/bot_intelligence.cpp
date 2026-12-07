// bot_intelligence.cpp: the mistake curve. Notes: bot_intelligence.h.

#include "bot_intelligence.h"
#include "bot_thoughts.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <vector>

namespace hb::bot_host
{

double mistake_chance(const intelligence_settings& settings, double intelligence)
{
	const double dullness = 1.0 - std::clamp(intelligence, 0.0, 1.0);
	if (dullness <= 0.0) return 0.0;
	return std::clamp(settings.peak_mistake_chance * std::pow(dullness, settings.curve_exponent), 0.0, 1.0);
}

double mistake_size(const intelligence_settings& settings, double intelligence)
{
	const double dullness = 1.0 - std::clamp(intelligence, 0.0, 1.0);
	if (dullness <= 0.0) return 0.0;
	return std::clamp(std::pow(dullness, settings.size_exponent), 0.0, 1.0);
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

double wits::size() const
{
	return mistake_size(curve, intelligence);
}

double wits::grow(double mild, double gross) const
{
	const double s = size();
	if (s <= 0.0) return mild;
	return mild + (gross - mild) * s;
}

int wits::count(std::mt19937& random, int most) const
{
	if (most < 2) return 1;
	const int room = static_cast<int>(std::lround(size() * (most - 1)));
	if (room < 1) return 1;
	return 1 + std::uniform_int_distribution<int>(0, room)(random);
}

std::optional<std::size_t> wits::worse_pick(std::span<const double> scores, std::size_t chosen, std::mt19937& random) const
{
	const auto others = std::count_if(scores.begin(), scores.end(), [](double score) { return score >= 0.0; })
		- (chosen < scores.size() && scores[chosen] >= 0.0 ? 1 : 0);
	if (others <= 0) return std::nullopt;
	const auto reach = static_cast<std::size_t>(1 + std::lround(size() * static_cast<double>(others - 1)));
	if (reach <= 1) return nth_best(scores, chosen, 1);
	return nth_best(scores, chosen, std::uniform_int_distribution<std::size_t>(1, reach)(random));
}

void wits::note(std::string_view account, std::string_view kind, std::string_view detail) const
{
	think(thought_kind::mistake, account, std::format("mistake {} (intelligence {:.2f}): {}", kind, intelligence, detail), hb::logger::level::debug);
}

std::optional<std::size_t> nth_best(std::span<const double> scores, std::size_t chosen, std::size_t depth)
{
	if (depth < 1) return std::nullopt;
	std::vector<std::size_t> others;
	for (std::size_t i = 0; i < scores.size(); ++i)
	{
		if (i != chosen && scores[i] >= 0.0) others.push_back(i);
	}
	if (others.size() < depth) return std::nullopt;
	std::stable_sort(others.begin(), others.end(), [&scores](std::size_t a, std::size_t b) { return scores[a] > scores[b]; });
	return others[depth - 1];
}

std::optional<std::size_t> runner_up(std::span<const double> scores, std::size_t chosen)
{
	return nth_best(scores, chosen, 1);
}

} // namespace hb::bot_host
