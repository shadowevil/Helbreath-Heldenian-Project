// bot_perf.h: the bot host's performance log lines (HH-0716): request-to-reply time by kind, brain and decision times, population.update() against the tick.

#pragma once

#include "bot_config.h"
#include "log.h"
#include "util/rolling_stats.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>The motion kinds a reply time is kept for: every request that sets a pending send time in the navigator (note_sent).</summary>
/// <tags>performance, latency, motion</tags>
/// <remarks>A magic release has no pending send time of its own (the precast's is the only one), so no reply time is kept for it.</remarks>
enum class perf_kind : std::uint8_t
{
	step,
	swing,      // an attack
	pickup,
	precast,    // the first half of a cast
	count
};

/// <summary>The host's tick: main.cpp's loop sleeps this long after each population.update().</summary>
inline constexpr std::chrono::milliseconds perf_tick{20};

/// <summary>Rolling timings of the whole host, one instance: reply times by kind, brain update time, the gaps between a bot's updates and decisions, and population.update().</summary>
/// <tags>performance, latency, decisions, population, log</tags>
/// <remarks>Main thread only (every bot runs on it). A decision is a task given to a bot: chosen, recovery, escape, player-fight or
/// hazard step-aside (bot_population::run_agent); the decision gap is the time between one bot's successive decisions in a session,
/// the update gap the time between its successive in-game updates (about one tick when the host keeps up). min, avg and max cover the
/// interval since the last lines; the 95th percentile covers the last window_samples samples. Nothing allocates per sample: the rings are
/// sized in configure(), and only the lines allocate, once per interval. configure() runs once per bot_population (once per wave run)
/// and resets the interval and its clock, so a second call would start clean.
/// Not recorded: a request that never gets a reply (a timeout) has no reply time, so the latency tail is understated by every lost
/// reply. The update and decision gaps are not reset by a map change or teleport (the session goes on), so a slow map change shows
/// as one long gap; they restart only when the session ends.</remarks>
class bot_perf
{
public:
	using clock = std::chrono::steady_clock;

	/// <summary>Sizes the windows from bots.json (the settings are copied) and starts the first interval.</summary>
	void configure(const perf_settings& settings)
	{
		m_settings = settings;
		const auto window = static_cast<std::size_t>(settings.window_samples);
		for (auto& stats : m_reply) stats.set_window(window);
		m_brain.set_window(window);
		m_update_gap.set_window(window);
		m_decision_gap.set_window(window);
		m_population.set_window(window);
		m_period.set_window(window);
		m_last_report = clock::now();
		reset_interval();
	}

	/// <summary>Whether bots.json perf.enabled is on; off, every note_ call returns at once and nothing is logged.</summary>
	bool enabled() const { return m_settings.enabled; }

	/// <summary>A request's reply (confirm or refusal) came elapsed after it was sent.</summary>
	void note_reply(perf_kind kind, clock::duration elapsed, bool refused)
	{
		if (!enabled()) return;
		const auto index = static_cast<std::size_t>(kind);
		m_reply[index].add(elapsed);
		if (refused) ++m_refused[index];
	}

	void note_brain_update(clock::duration elapsed) { if (enabled()) m_brain.add(elapsed); }
	void note_update_gap(clock::duration elapsed) { if (enabled()) m_update_gap.add(elapsed); }
	void note_decision_gap(clock::duration elapsed) { if (enabled()) m_decision_gap.add(elapsed); }
	void note_decision() { if (enabled()) ++m_decisions; }

	/// <summary>One population.update() took elapsed and started period after the last one started (zero for the first).</summary>
	void note_population(clock::duration elapsed, clock::duration period)
	{
		if (!enabled()) return;
		m_population.add(elapsed);
		if (period > clock::duration::zero()) m_period.add(period);
		if (elapsed > perf_tick) ++m_over_tick;
	}

	/// <summary>Logs the lines and starts a new interval when report_seconds have passed since the last ones.</summary>
	void report_if_due(clock::time_point now, int bots_online)
	{
		if (!enabled() || now - m_last_report < std::chrono::seconds(m_settings.report_seconds)) return;
		const double elapsed = std::chrono::duration<double>(now - m_last_report).count();
		m_last_report = now;
		if (m_population.interval_count() == 0) return;

		std::string latency;
		for (std::size_t i = 0; i < m_reply.size(); ++i)
		{
			if (m_reply[i].interval_count() == 0) continue;
			latency += std::format("{}{} n={} ms {} refused={}", latency.empty() ? "" : "; ", kind_name(static_cast<perf_kind>(i)),
				m_reply[i].interval_count(), figures(m_reply[i], 1.0), m_refused[i]);
		}
		hb::logger::log("Perf latency (request to reply) over {:.0f} s: {}", elapsed, latency.empty() ? "no replies" : latency);

		hb::logger::log("Perf decisions over {:.0f} s: brain update n={} ms {}; update gap ms {}; {} decisions, gap per bot s {}", elapsed,
			m_brain.interval_count(), figures(m_brain, 1.0), figures(m_update_gap, 1.0), m_decisions, figures(m_decision_gap, 0.001));

		hb::logger::log("Perf population over {:.0f} s: {} bots, update n={} ms {} against the {} ms tick, over the tick {} ({:.1f}%); start-to-start period ms {}",
			elapsed, bots_online, m_population.interval_count(), figures(m_population, 1.0), perf_tick.count(), m_over_tick,
			100.0 * static_cast<double>(m_over_tick) / static_cast<double>(m_population.interval_count()), figures(m_period, 1.0));
		reset_interval();
	}

private:
	static std::string_view kind_name(perf_kind kind)
	{
		switch (kind)
		{
		case perf_kind::step:    return "step";
		case perf_kind::swing:   return "swing";
		case perf_kind::pickup:  return "pickup";
		case perf_kind::precast: return "precast";
		default:                 return "?";
		}
	}

	/// <summary>"min/avg/p95/max" ("none" with no samples), the stored milliseconds times scale.</summary>
	std::string figures(const hb::shared::util::rolling_stats& stats, double scale)
	{
		const hb::shared::util::stats_summary s = stats.summarize(m_scratch);
		if (s.count == 0) return "none";
		return std::format("{:.2f}/{:.2f}/{:.2f}/{:.2f}", s.min * scale, s.avg * scale, s.p95 * scale, s.max * scale);
	}

	void reset_interval()
	{
		for (auto& stats : m_reply) stats.reset_interval();
		m_refused.fill(0);
		m_brain.reset_interval();
		m_update_gap.reset_interval();
		m_decision_gap.reset_interval();
		m_population.reset_interval();
		m_period.reset_interval();
		m_decisions = 0;
		m_over_tick = 0;
	}

	perf_settings m_settings;
	std::array<hb::shared::util::rolling_stats, static_cast<std::size_t>(perf_kind::count)> m_reply;
	std::array<std::size_t, static_cast<std::size_t>(perf_kind::count)> m_refused{};
	hb::shared::util::rolling_stats m_brain;
	hb::shared::util::rolling_stats m_update_gap;
	hb::shared::util::rolling_stats m_decision_gap;
	hb::shared::util::rolling_stats m_population;
	hb::shared::util::rolling_stats m_period;
	std::vector<double> m_scratch;
	clock::time_point m_last_report = clock::now();
	std::size_t m_decisions = 0;
	std::size_t m_over_tick = 0;
};

/// <summary>The one instance the population and the navigators share.</summary>
inline bot_perf& perf()
{
	static bot_perf instance;
	return instance;
}

} // namespace hb::bot_host
