// sleep_until_precise.cpp: the OS side of sleep_until_precise (HH-0742): one implementation per platform, same behaviour.

#include "sleep_until_precise.h"

#include <chrono>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <thread>

#pragma comment(lib, "winmm.lib")

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace hb::shared::platform
{
	/// <summary>The calling thread's high-resolution waitable timer; handle is nullptr where the OS refuses the flag (before Windows 10 1803).</summary>
	struct thread_timer
	{
		HANDLE handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);

		thread_timer() = default;
		thread_timer(const thread_timer&) = delete;
		thread_timer& operator=(const thread_timer&) = delete;
		~thread_timer() { if (handle != nullptr) CloseHandle(handle); }
	};

	/// <summary>Waits on the timer for the remaining time; false when the timer could not be armed or waited on.</summary>
	static bool wait_on_timer(HANDLE timer, std::chrono::steady_clock::duration remaining)
	{
		// Due time in 100 ns units, negative = relative
		const auto ticks = std::chrono::duration_cast<std::chrono::duration<long long, std::ratio<1, 10000000>>>(remaining).count();
		LARGE_INTEGER due;
		due.QuadPart = -(ticks > 0 ? ticks : 1);
		if (!SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0)) return false;
		return WaitForSingleObject(timer, INFINITE) == WAIT_OBJECT_0;
	}

	void sleep_until_precise(std::chrono::steady_clock::time_point deadline)
	{
		using clock = std::chrono::steady_clock;
		thread_local thread_timer timer;
		const auto remaining = deadline - clock::now();
		if (remaining <= clock::duration::zero()) return;

		if (timer.handle != nullptr && wait_on_timer(timer.handle, remaining)) return;

		// No high-resolution timer: the 1 ms system timer for the length of this wait only
		timeBeginPeriod(1);
		std::this_thread::sleep_until(deadline);
		timeEndPeriod(1);
	}
}

#else

#include <cerrno>
#include <ctime>

namespace hb::shared::platform
{
	void sleep_until_precise(std::chrono::steady_clock::time_point deadline)
	{
		using clock = std::chrono::steady_clock;
		const auto remaining = deadline - clock::now();
		if (remaining <= clock::duration::zero()) return;

		// steady_clock is CLOCK_MONOTONIC on libstdc++; converting through the offset from now does not depend on that
		timespec target{};
		clock_gettime(CLOCK_MONOTONIC, &target);
		const auto offset = std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count();
		const long long total_ns = static_cast<long long>(target.tv_nsec) + offset;
		target.tv_sec += static_cast<time_t>(total_ns / 1000000000LL);
		target.tv_nsec = static_cast<long>(total_ns % 1000000000LL);

		// Any other error returns: EINVAL cannot happen (tv_nsec is normalised and the clock is valid), and EINTR is the only retry
		while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &target, nullptr) == EINTR)
		{
		}
	}
}

#endif
