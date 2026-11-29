// A shared io_context with an optional thread pool: the server runs threadCount 4 for async I/O, threadCount 0 polls
// by hand.

#pragma once

// ASIO standalone configuration (must be before asio.hpp)
#define ASIO_STANDALONE
#define ASIO_NO_DEPRECATED
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601  // Windows 7+
#endif

#include "ASIO/asio.hpp"

#include <vector>
#include <thread>

namespace hb::shared::net {

class IOServicePool {
public:
	explicit IOServicePool(int threadCount);
	~IOServicePool();

	IOServicePool(const IOServicePool&) = delete;
	IOServicePool& operator=(const IOServicePool&) = delete;

	asio::io_context& get_context() { return m_ioContext; }

	/// <summary>Starts the background threads (none when threadCount is 0).</summary>
	/// <tags>asio, worker threads</tags>
	void start();

	/// <summary>Stops the context and joins every thread.</summary>
	/// <tags>asio, worker threads</tags>
	void stop();

private:
	asio::io_context m_ioContext;
	asio::executor_work_guard<asio::io_context::executor_type> m_workGuard;
	std::vector<std::thread> m_threads;
	int m_threadCount;
};

} // namespace hb::shared::net
