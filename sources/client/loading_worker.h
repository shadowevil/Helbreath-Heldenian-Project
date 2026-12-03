#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

/// <summary>The loading screen's worker thread (HH-0620): runs the CPU half of the load (config parsing, shadow masks, sound
/// decoding) while the main thread keeps drawing the screen and makes the GPU objects.</summary>
/// <tags>loading screen, worker thread, threading, jthread, stop token</tags>
/// <remarks>The jobs run in order, one after another. A job writes only into its own result, which the main thread reads once
/// completed() has passed that job's index (completed() is published with release order and read with acquire). A job never
/// touches CGame, a sprite collection, the renderer or the text renderer. A job that throws ends the run: error() then holds
/// its message and no later job runs. Destroying the worker requests a stop and joins the thread; the jobs check the stop
/// token between their units of work (a sheet, an object, a sound).</remarks>
namespace hb::client
{

class loading_worker
{
public:
	/// <summary>One job: the CPU half of a load step. An empty job is skipped (a step done wholly on the main thread).</summary>
	using job = std::function<void(const std::stop_token&)>;

	/// <summary>Starts the thread on the jobs, in order.</summary>
	explicit loading_worker(std::vector<job> jobs);
	~loading_worker() = default;
	loading_worker(const loading_worker&) = delete;
	loading_worker& operator=(const loading_worker&) = delete;

	/// <summary>How many jobs have finished, from the first; job i's result may be read once this is above i.</summary>
	std::size_t completed() const { return m_completed.load(std::memory_order_acquire); }

	/// <summary>The message of the job that threw, once one has; the run stopped there.</summary>
	std::optional<std::string> error() const;

	/// <summary>Milliseconds the worker spent on job i (0 for an empty job); valid once completed() is above i.</summary>
	double job_ms(std::size_t i) const { return m_job_ms[i]; }

private:
	void run(const std::stop_token& stop);

	std::vector<job> m_jobs;
	std::vector<double> m_job_ms;
	std::atomic<std::size_t> m_completed{0};
	mutable std::mutex m_error_mutex;
	std::optional<std::string> m_error;
	/// <summary>Last, so it is joined before the members above go.</summary>
	std::jthread m_thread;
};

}
