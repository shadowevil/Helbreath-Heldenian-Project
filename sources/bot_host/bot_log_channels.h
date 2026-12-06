#pragma once

#include <string_view>

namespace hb {

/// <summary>The bot host's log channels; main also receives every line of the other channels.</summary>
/// <tags>logging, bot host, channels</tags>
/// <remarks>d-157: the bot host uses hb::logger like the client and server; this is its channel set.</remarks>
enum class log_channel : int
{
	main,       // bot_host.log
	network,    // bot_network.log
	sessions,   // bot_sessions.log: one line per login, refusal and logout
	brain,      // bot_brain.log: personalities, brain files, character summaries and every decision (HH-0663)

	count
};

constexpr std::string_view channel_name(log_channel ch)
{
	switch (ch)
	{
	case log_channel::main:     return "main";
	case log_channel::network:  return "network";
	case log_channel::sessions: return "sessions";
	case log_channel::brain:    return "brain";
	default:                    return "unknown";
	}
}

} // namespace hb
