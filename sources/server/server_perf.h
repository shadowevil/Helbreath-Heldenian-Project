// server_perf.h: the server's performance log line (HH-0716): tick time, whole-pass time, late ticks and the split of a tick.

#pragma once

#include "log.h"
#include "util/rolling_stats.h"
#include <chrono>
#include <algorithm>
#include <cstddef>
#include <format>
#include <string>
#include <vector>

namespace hb::server::perf
{
	/// <summary>Rolling timings of the main loop: a tick (on_timer and game_process), each pass of the loop and its socket poll, and npc_process (one slice of the NPC pass), msg_process and force_recall_process inside a tick; plus NPC visits.</summary>
	/// <tags>performance, tick, late tick, log</tags>
	/// <remarks>Main thread only. A tick is late when it starts more than two tick periods after the last one. min, avg and max cover the
	/// interval since the last line; the 95th percentile covers the last window_ticks ticks (the pass: that many ticks' worth of passes).
	/// Nothing allocates per tick: the rings are sized in configure(), and only the line itself allocates, once per interval.</remarks>
	class tick_perf
	{
	public:
		using clock = std::chrono::steady_clock;

		/// <summary>The most passes the pass percentile is taken over, so a report's sort stays short at any window_ticks.</summary>
		static constexpr std::size_t max_pass_window = 100000;

		/// <summary>Sizes the windows and sets the tick period the late test uses; call before the loop starts.</summary>
		void configure(int window_ticks, std::chrono::milliseconds tick_period)
		{
			const auto ticks = static_cast<std::size_t>(window_ticks);
			m_tick_period = tick_period;
			m_tick.set_window(ticks);
			m_npc.set_window(ticks);
			m_msg.set_window(ticks);
			m_recall.set_window(ticks);
			// The loop sleeps 1 ms a pass, which Windows may stretch to about 15 ms, so passes per tick vary; the p95 covers recent passes only
			m_pass.set_window((std::min)(ticks * static_cast<std::size_t>(tick_period.count()), max_pass_window));
			m_socket_poll.set_window((std::min)(ticks * static_cast<std::size_t>(tick_period.count()), max_pass_window));
			m_last_report = clock::now();
			reset_interval();
		}

		/// <summary>A tick starts at start: counts it late when the gap to the last tick start is over two periods.</summary>
		void tick_started(clock::time_point start)
		{
			if (m_have_last_tick)
			{
				const auto gap = start - m_last_tick_start;
				if (gap > 2 * m_tick_period) ++m_late_ticks;
				if (gap > m_max_gap) m_max_gap = gap;
			}
			m_have_last_tick = true;
			m_last_tick_start = start;
		}

		void add_tick(clock::duration elapsed) { m_tick.add(elapsed); }
		void add_pass(clock::duration elapsed) { m_pass.add(elapsed); }
		void add_npc(clock::duration elapsed) { m_npc.add(elapsed); }
		void add_msg(clock::duration elapsed) { m_msg.add(elapsed); }
		void add_recall(clock::duration elapsed) { m_recall.add(elapsed); }
		/// <summary>One pass's socket polling (accept and error queues, login clients), the main loop's only poll (HH-0741).</summary>
		void add_socket_poll(clock::duration elapsed) { m_socket_poll.add(elapsed); }

		/// <summary>Counts the NPCs a tick's slices visited; live is the NPC count now. visits/s should be live x 1000 / npc_process_interval_ms.</summary>
		void add_npc_visits(int visited, int live)
		{
			m_npc_visits += visited;
			m_npcs_live = live;
		}

		/// <summary>Logs the line and starts a new interval when seconds have passed since the last one (0: never).</summary>
		void report_if_due(clock::time_point now, int seconds)
		{
			if (seconds <= 0)
			{
				// Off: keep the interval empty, so turning it on again reports only what follows
				m_last_report = now;
				reset_interval();
				return;
			}
			if (now - m_last_report < std::chrono::seconds(seconds)) return;
			const double elapsed = std::chrono::duration<double>(now - m_last_report).count();
			m_last_report = now;
			if (m_tick.interval_count() == 0) return;
			hb::logger::log("Perf: {} ticks in {:.0f} s ({} ms period); tick ms {}; pass ms {}; late ticks {} (gap over {} ms, longest gap {:.1f} ms); "
				"npc_process ms {}; msg_process ms {}; force_recall_process ms {}; socket_poll ms {}; npcs {} live, {:.0f} visits/s",
				m_tick.interval_count(), elapsed, m_tick_period.count(), figures(m_tick), figures(m_pass), m_late_ticks,
				2 * m_tick_period.count(), std::chrono::duration<double, std::milli>(m_max_gap).count(), figures(m_npc), figures(m_msg),
				figures(m_recall), figures(m_socket_poll), m_npcs_live, static_cast<double>(m_npc_visits) / elapsed);
			reset_interval();
		}

	private:
		/// <summary>"min/avg/p95/max" in milliseconds.</summary>
		std::string figures(const hb::shared::util::rolling_stats& stats)
		{
			const hb::shared::util::stats_summary s = stats.summarize(m_scratch);
			if (s.count == 0) return "none";
			return std::format("{:.2f}/{:.2f}/{:.2f}/{:.2f}", s.min, s.avg, s.p95, s.max);
		}

		void reset_interval()
		{
			m_tick.reset_interval();
			m_pass.reset_interval();
			m_npc.reset_interval();
			m_msg.reset_interval();
			m_recall.reset_interval();
			m_socket_poll.reset_interval();
			m_npc_visits = 0;
			m_late_ticks = 0;
			m_max_gap = clock::duration::zero();
		}

		hb::shared::util::rolling_stats m_tick;
		hb::shared::util::rolling_stats m_pass;
		hb::shared::util::rolling_stats m_npc;
		hb::shared::util::rolling_stats m_msg;
		hb::shared::util::rolling_stats m_recall;
		hb::shared::util::rolling_stats m_socket_poll;
		std::vector<double> m_scratch;
		long long m_npc_visits = 0;
		int m_npcs_live = 0;
		std::chrono::milliseconds m_tick_period{20};
		clock::time_point m_last_report = clock::now();
		clock::time_point m_last_tick_start;
		bool m_have_last_tick = false;
		clock::duration m_max_gap = clock::duration::zero();
		int m_late_ticks = 0;
	};

	/// <summary>The one instance the main loop and game_process share.</summary>
	inline tick_perf& server_tick_perf()
	{
		static tick_perf instance;
		return instance;
	}
}
