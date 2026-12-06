#pragma once

#include <cstdint>
#include <string_view>

class CGame;

/// <summary>The bot host's admission port (HH-0651; d-152, d-153): a loopback-only listener whose peers must answer a random challenge with an HMAC keyed by the secret in bots/bot_secret.key before they become a normal login or game connection.</summary>
/// <tags>bot host, handshake, security, listener</tags>
/// <remarks>Game thread only, except the listener's accept callback, which only queues the socket. The wire format is shared/net/bot_handshake.h.</remarks>
namespace hb::server::bot_admission
{
	/// <summary>The only address the bot port listens on; an enter-game reply to a bot names it.</summary>
	inline constexpr std::string_view listen_ip = "127.0.0.1";

	/// <summary>Opens the bot port on 127.0.0.1:port when enabled, first writing bots/bot_secret.key when it is missing.</summary>
	/// <remarks>Does nothing when not enabled. Refuses (logged) to open with an unreadable or malformed secret file, which it never overwrites. Needs the IO pool; call before it starts.</remarks>
	void start(bool enabled, int port);

	/// <summary>Takes the accepted peers, advances their handshakes and hands each admitted one to the login or game accept path with the bot flag.</summary>
	void poll(CGame& game);

	/// <summary>Closes the waiting handshakes and the listener; call after the IO pool stops and before it is deleted.</summary>
	void stop();

	/// <summary>The bot port, or 0 while it is closed.</summary>
	[[nodiscard]] std::uint16_t listen_port();
}
