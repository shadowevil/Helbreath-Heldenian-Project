// bot_gait.cpp: run or walk, and the failed goals. Notes: bot_gait.h.

#include "bot_gait.h"
#include "bot_knowledge.h"
#include <algorithm>
#include <format>

namespace hb::bot_host
{

// Keeps the gait draws on a stream of their own, apart from the personality traits of the same account and seed
constexpr std::uint64_t gait_stream_salt = 0x6A09E667F3BCC908ull;   // fixed: a seed salt, not a behaviour

std::string_view gait_name(gait value)
{
	return value == gait::run ? "run" : "walk";
}

std::string_view pace_name(travel_pace pace)
{
	switch (pace)
	{
	case travel_pace::travel:   return "travel";
	case travel_pace::arrive:   return "arrive";
	case travel_pace::approach: return "approach";
	case travel_pace::stroll:   return "stroll";
	case travel_pace::sneak:    return "sneak";
	case travel_pace::flee:     return "flee";
	}
	return "travel";
}

/// <summary>A value at share (0..1) of the way through range.</summary>
static double at_share(const trait_range& range, double share)
{
	return range.min + (range.max - range.min) * std::clamp(share, 0.0, 1.0);
}

gait_profile gait_profile::from_seed(int account_number, int seed, double caution, const movement_settings& settings)
{
	std::uint64_t state = ((static_cast<std::uint64_t>(static_cast<std::uint32_t>(account_number)) << 32)
		| static_cast<std::uint32_t>(seed)) ^ gait_stream_salt;
	next_mix(state);   // spread the two halves before the first draw

	gait_profile profile;
	// Part caution, part chance: cautious bots stop higher, yet two equally cautious bots still differ
	const double weight = settings.run_stop_caution_weight;
	profile.stop_sp_share = at_share(settings.run_stop_sp_share, weight * caution + (1.0 - weight) * next_unit(state));
	profile.resume_sp_share = at_share(settings.run_resume_sp_share, next_unit(state));
	profile.stroll_walk_chance = at_share(settings.stroll_walk_chance, next_unit(state));
	return profile;
}

std::string gait_profile::describe() const
{
	return std::format("runs down to {:.0f}% SP, again from {:.0f}%, walks {:.0f}% of strolls", stop_sp_share * 100.0, resume_sp_share * 100.0,
		stroll_walk_chance * 100.0);
}

gait_chooser::gait_chooser(const movement_settings& settings, const gait_profile& profile, std::uint32_t seed)
	: m_arrive_walk_steps(settings.arrive_walk_steps)
	, m_approach_walk_tiles(settings.approach_walk_tiles)
	, m_stroll_walk_max_tiles(settings.stroll_walk_max_tiles)
	, m_profile(profile)
	, m_random(seed)
{
}

void gait_chooser::start_task(travel_pace pace)
{
	m_pace = pace;
	m_walk_last = 0;
	m_stroll_walked = false;
	const auto draw = [this](const count_range& range) { return std::uniform_int_distribution<int>(range.min, std::max(range.min, range.max))(m_random); };
	switch (pace)
	{
	case travel_pace::arrive:
		m_walk_last = draw(m_arrive_walk_steps);
		break;
	case travel_pace::approach:
		m_walk_last = draw(m_approach_walk_tiles);
		break;
	case travel_pace::stroll:
		m_stroll_walked = std::uniform_real_distribution<double>(0.0, 1.0)(m_random) < m_profile.stroll_walk_chance;
		break;
	case travel_pace::travel:
	case travel_pace::sneak:
	case travel_pace::flee:
		break;
	}
}

void gait_chooser::update_tired(const gait_body& body)
{
	if (body.max_sp <= 0)
	{
		m_tired = false;   // no maximum yet: only an empty pool stops a run (below)
		return;
	}
	const double share = static_cast<double>(body.sp) / body.max_sp;
	if (m_tired)
	{
		m_tired = share < m_profile.resume_sp_share;
	}
	else
	{
		m_tired = share < m_profile.stop_sp_share;
	}
}

gait gait_chooser::choose(const gait_body& body, std::size_t steps_left)
{
	update_tired(body);
	if (body.sp <= 0) return gait::walk;                 // the server walks a run at 0 SP: send what it will do
	if (m_pace == travel_pace::flee) return gait::run;   // an escape runs on the reserve, and while invisible
	if (body.invisible || m_pace == travel_pace::sneak || m_tired) return gait::walk;
	if (m_pace == travel_pace::stroll && m_stroll_walked && steps_left <= static_cast<std::size_t>(m_stroll_walk_max_tiles)) return gait::walk;
	const bool walks_last = m_pace == travel_pace::arrive || m_pace == travel_pace::approach;
	if (walks_last && steps_left <= static_cast<std::size_t>(m_walk_last)) return gait::walk;
	return gait::run;
}

void failed_goals::remember(const std::string& map, tile_pos tile, bot_time now)
{
	if (m_memory_ms <= 0) return;
	std::erase_if(m_entries, [now](const entry& e) { return reached(now, e.until_ms); });
	const auto same = std::find_if(m_entries.begin(), m_entries.end(), [&](const entry& e) { return e.tile == tile && e.map == map; });
	if (same != m_entries.end())
	{
		same->until_ms = now + m_memory_ms;
		return;
	}
	if (m_entries.size() >= max_entries)
	{
		m_entries.erase(std::min_element(m_entries.begin(), m_entries.end(), [](const entry& a, const entry& b) { return !reached(a.until_ms, b.until_ms); }));
	}
	m_entries.push_back({map, tile, now + m_memory_ms});
}

bool failed_goals::contains(const std::string& map, tile_pos tile, bot_time now) const
{
	return std::any_of(m_entries.begin(), m_entries.end(),
		[&](const entry& e) { return e.tile == tile && e.map == map && !reached(now, e.until_ms); });
}

} // namespace hb::bot_host
