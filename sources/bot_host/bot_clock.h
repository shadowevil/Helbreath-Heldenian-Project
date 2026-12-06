// bot_clock.h: the bot host's millisecond clock.

#pragma once

#include <chrono>
#include <cstdint>

namespace hb::bot_host
{

/// <summary>A time on the bot clock: milliseconds since the process first asked. 64-bit, so it never wraps in a run.</summary>
using bot_time = std::int64_t;

/// <summary>Milliseconds on the steady clock since the process first asked.</summary>
/// <tags>clock, keepalive, timing</tags>
/// <remarks>Steady, so a keepalive stamp never runs ahead of the server's own clock (connection_monitor.cpp check_connection_handler).
/// "Never" is std::optional, not 0: the clock starts at 0.</remarks>
inline bot_time now_ms()
{
	static const auto start = std::chrono::steady_clock::now();
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

/// <summary>Whether now is at or past at.</summary>
inline bool reached(bot_time now, bot_time at)
{
	return now >= at;
}

/// <summary>The 32-bit millisecond stamp the wire carries (keepalives, motion requests): the bot clock, wrapping as the client's does.</summary>
inline std::uint32_t wire_ms(bot_time now)
{
	return static_cast<std::uint32_t>(now);
}

} // namespace hb::bot_host
