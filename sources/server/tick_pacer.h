// tick_pacer.h: the main loop's fixed-period tick schedule (HH-0721), kept against a steady_clock deadline.

#pragma once

#include <chrono>

namespace hb::server::loop
{
	/// <summary>Says when the main loop's next tick is due. Each tick moves the deadline on by one period from the last deadline,
	/// not from when the tick ran, so a late wake-up does not slow the rate.</summary>
	/// <tags>tick, main loop, timing, late tick</tags>
	/// <remarks>Windows stretches a short sleep to its timer granularity, about 15.6 ms by default (measured 2026-12-07). The old
	/// "20 ms since the last tick" test therefore ran a tick every second wake-up, about every 31 ms (1923 ticks a minute instead of
	/// 3000). On the deadline the rate stays at one tick a period; the loop waits with sleep_until_precise (HH-0742), which
	/// does not stretch to the OS timer tick, so the gaps stay at one period. At most one tick runs
	/// per call, and the loop skips its sleep while a tick is due, so a tick longer than the granularity still keeps the rate. When
	/// the loop falls more than max_catch_up_ticks periods behind (a stall), the missed ticks are dropped and the schedule restarts
	/// from now, so a backlog replays as at most max_catch_up_ticks + 1 back-to-back ticks. Main thread only.</remarks>
	class tick_pacer
	{
	public:
		using clock = std::chrono::steady_clock;

		/// <summary>Starts the schedule: the first tick is due one period after now.</summary>
		void start(clock::time_point now, clock::duration period)
		{
			m_period = period;
			m_next = now + period;
		}

		/// <summary>True when a tick is due at now: the deadline moves on one period. When the loop is still more than
		/// max_catch_up_ticks periods behind after that, the backlog is dropped and the next tick is due one period from now.</summary>
		[[nodiscard]] bool take_tick(clock::time_point now, int max_catch_up_ticks)
		{
			if (now < m_next) return false;
			m_next += m_period;
			if (now - m_next >= m_period * max_catch_up_ticks) m_next = now + m_period;
			return true;
		}

		/// <summary>True when the next tick is already due at now: the loop should not sleep before its next pass.</summary>
		[[nodiscard]] bool tick_due(clock::time_point now) const { return now >= m_next; }

		/// <summary>When the next tick is due.</summary>
		[[nodiscard]] clock::time_point next_due() const { return m_next; }

	private:
		clock::duration m_period{};
		clock::time_point m_next{};
	};
}
