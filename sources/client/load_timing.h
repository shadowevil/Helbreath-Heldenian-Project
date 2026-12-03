#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <vector>

/// <summary>Timing helpers for the loading screen's log lines (HH-0620): a stopwatch that sums the spans it is run for, and
/// the max and 95th percentile of a set of frame times.</summary>
/// <tags>loading screen, timing, frame time, performance</tags>
namespace hb::client
{

/// <summary>Sums the time between each start() and its stop(); ms() is the total so far.</summary>
class load_stopwatch
{
public:
	void start() { m_started = clock::now(); }
	void stop() { m_total += clock::now() - m_started; }
	double ms() const { return std::chrono::duration<double, std::milli>(m_total).count(); }

private:
	using clock = std::chrono::steady_clock;
	clock::time_point m_started{};
	clock::duration m_total{};
};

/// <summary>The milliseconds from a time point to now.</summary>
inline double ms_since(std::chrono::steady_clock::time_point from)
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

/// <summary>The largest and the 95th-percentile value of a set of frame times; zero for an empty set.</summary>
struct frame_time_summary
{
	double max_ms = 0.0;
	double p95_ms = 0.0;
};

/// <summary>Summarises frame times (the copy is sorted).</summary>
inline frame_time_summary summarize_frame_times(std::vector<double> frames)
{
	frame_time_summary summary;
	if (frames.empty())
		return summary;
	std::sort(frames.begin(), frames.end());
	summary.max_ms = frames.back();
	summary.p95_ms = frames[std::min(frames.size() - 1, (frames.size() * 95) / 100)];
	return summary;
}

}
