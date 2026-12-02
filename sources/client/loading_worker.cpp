#include "loading_worker.h"

#include "load_timing.h"

#include <chrono>
#include <exception>
#include <utility>

namespace hb::client
{

loading_worker::loading_worker(std::vector<job> jobs)
	: m_jobs(std::move(jobs))
	, m_job_ms(m_jobs.size(), 0.0)
	, m_thread([this](std::stop_token stop) { run(stop); })
{
}

std::optional<std::string> loading_worker::error() const
{
	const std::lock_guard lock(m_error_mutex);
	return m_error;
}

void loading_worker::run(const std::stop_token& stop)
{
	for (std::size_t i = 0; i < m_jobs.size(); i++)
	{
		if (stop.stop_requested())
			return;
		if (m_jobs[i])
		{
			const auto started = std::chrono::steady_clock::now();
			try
			{
				m_jobs[i](stop);
			}
			catch (const std::exception& ex)
			{
				const std::lock_guard lock(m_error_mutex);
				m_error = ex.what();
				return;
			}
			catch (...)
			{
				const std::lock_guard lock(m_error_mutex);
				m_error = "unknown error";
				return;
			}
			// A stopped job may have left its result half made: never publish it
			if (stop.stop_requested())
				return;
			m_job_ms[i] = ms_since(started);
		}
		m_completed.store(i + 1, std::memory_order_release);
	}
}

}
