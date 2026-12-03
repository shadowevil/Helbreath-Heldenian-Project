#pragma once

// precise_sleep.h: sleep until a steady_clock deadline to within a few microseconds (HH-0239), standard library only.
//
// An OS sleep wakes late by its timer granularity: about 1 ms on Windows at the 1 ms timer resolution the window
// requests through hb::platform::set_timer_resolution, well under 1 ms on Linux. So the wait sleeps in one call until
// spin_window before the deadline, then yields the rest away on the CPU. The window is fixed: where the OS ignores the
// 1 ms resolution (a hidden or minimized window on Windows, a 15.6 ms tick) the sleep wakes late instead of the wait
// spinning whole frames on a core.
#include <chrono>
#include <thread>

namespace hb::shared::util
{
	inline constexpr std::chrono::microseconds spin_window{2000};

	/// <summary>Returns the time spent spinning (zero when the sleep itself overshot the deadline).</summary>
	/// <tags>frame pacing, cpu spin, fps cap</tags>
	inline std::chrono::steady_clock::duration precise_sleep_until(std::chrono::steady_clock::time_point deadline)
	{
		using clock = std::chrono::steady_clock;
		const auto now = clock::now();
		if (deadline - now > spin_window)
		{
			std::this_thread::sleep_for(deadline - now - spin_window);
		}
		const auto spin_start = clock::now();
		while (clock::now() < deadline)
		{
			std::this_thread::yield();
		}
		return spin_start < deadline ? deadline - spin_start : clock::duration::zero();
	}
}
