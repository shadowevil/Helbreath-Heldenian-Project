#pragma once

// rolling_stats.h: min, average, 95th percentile and max of a stream of timings (HH-0716), standard library only.
// Shared code never logs (d-157): the caller formats the summary.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace hb::shared::util
{
	/// <summary>The figures of one report: count, min, avg and max exact over the interval; p95 over the last window samples.</summary>
	/// <tags>performance, timing, percentile</tags>
	struct stats_summary
	{
		std::size_t count = 0;   // samples since the last reset_interval
		double min = 0.0;
		double avg = 0.0;
		double p95 = 0.0;        // nearest rank over the ring (the last window samples), 0 with none
		double max = 0.0;
	};

	/// <summary>Keeps the last window samples in a preallocated ring and the exact min, sum and max since the last reset_interval.</summary>
	/// <tags>performance, timing, percentile, ring</tags>
	/// <remarks>add() is O(1) and never allocates (the ring is sized in the constructor or set_window). The percentile sorts a copy of
	/// the ring, only in summarize(). Units are the caller's: the server and bot host pass milliseconds.</remarks>
	class rolling_stats
	{
	public:
		explicit rolling_stats(std::size_t window = 1000)
		{
			set_window(window);
		}

		/// <summary>Resizes the ring (at least 1) and forgets its samples; the interval figures stay.</summary>
		void set_window(std::size_t window)
		{
			m_ring.assign(window < 1 ? 1 : window, 0.0);   // no std::max: windows.h defines max as a macro
			m_next = 0;
			m_filled = 0;
		}

		void add(double value)
		{
			m_ring[m_next] = value;
			m_next = (m_next + 1) % m_ring.size();
			if (m_filled < m_ring.size()) ++m_filled;
			++m_count;
			m_sum += value;
			if (value < m_min) m_min = value;
			if (value > m_max) m_max = value;
		}

		/// <summary>Adds the duration in milliseconds.</summary>
		void add(std::chrono::steady_clock::duration elapsed)
		{
			add(std::chrono::duration<double, std::milli>(elapsed).count());
		}

		/// <summary>The figures now; scratch is the vector the percentile sorts in (reused between calls, so only a report allocates).</summary>
		[[nodiscard]] stats_summary summarize(std::vector<double>& scratch) const
		{
			stats_summary result;
			result.count = m_count;
			if (m_count == 0) return result;
			result.min = m_min;
			result.max = m_max;
			result.avg = m_sum / static_cast<double>(m_count);
			scratch.assign(m_ring.begin(), m_ring.begin() + static_cast<std::ptrdiff_t>(m_filled));   // before the ring wraps, the filled slots are the first ones
			std::sort(scratch.begin(), scratch.end());
			const auto rank = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(scratch.size())));
			result.p95 = scratch[std::clamp<std::size_t>(rank, 1, scratch.size()) - 1];
			return result;
		}

		/// <summary>Starts a new interval: count, min, avg and max restart; the ring's samples stay for the next percentile.</summary>
		void reset_interval()
		{
			m_count = 0;
			m_sum = 0.0;
			m_min = std::numeric_limits<double>::infinity();
			m_max = -std::numeric_limits<double>::infinity();
		}

		[[nodiscard]] std::size_t interval_count() const { return m_count; }

	private:
		std::vector<double> m_ring;
		std::size_t m_next = 0;
		std::size_t m_filled = 0;
		std::size_t m_count = 0;
		double m_sum = 0.0;
		double m_min = std::numeric_limits<double>::infinity();
		double m_max = -std::numeric_limits<double>::infinity();
	};
}
