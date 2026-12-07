// sleep_until_precise.h: a thread wait that ends on a steady_clock deadline to within about a millisecond on Windows and Linux (HH-0742).

#pragma once

#include <chrono>

namespace hb::shared::platform
{
	/// <summary>Blocks the calling thread until the steady_clock deadline, returning at once when it has passed. The wake-up is not
	/// stretched to the OS timer tick (about 15.6 ms on Windows): the tick loops of the server and the bot host rely on it for 20 ms gaps.</summary>
	/// <tags>sleep, tick, timing, platform</tags>
	/// <remarks>Windows waits on a per-thread high-resolution waitable timer, created on the thread's first call and reused; no
	/// machine-wide timer setting changes. Where the OS refuses that timer it raises the system timer to 1 ms around the wait.
	/// Linux uses clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME), retried on EINTR. The OS code lives in sleep_until_precise.cpp.</remarks>
	void sleep_until_precise(std::chrono::steady_clock::time_point deadline);
}
