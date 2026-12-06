// bot_clock.h: the bot host's millisecond clock.

#pragma once

#include <chrono>
#include <cstdint>

namespace hb::bot_host
{

/// <summary>Milliseconds on the steady clock since the process first asked; wraps after about 49 days, like the server's.</summary>
/// <tags>clock, keepalive, timing</tags>
/// <remarks>Steady, so a keepalive stamp never runs ahead of the server's own clock (connection_monitor.cpp check_connection_handler).</remarks>
inline std::uint32_t now_ms()
{
	static const auto start = std::chrono::steady_clock::now();
	return static_cast<std::uint32_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

} // namespace hb::bot_host
