// bot_handshake.h: the client half of the bot socket handshake (d-152), run on every bot connection before any
// login or game message.

#pragma once

#include "bot_credentials.h"
#include "net/bot_handshake.h"
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace hb::bot_host
{

/// <summary>What a bot connection is for; the server learns it from the hello. The values are the wire's (net/bot_handshake.h).</summary>
/// <tags>handshake, role</tags>
enum class bot_role : std::uint8_t
{
	login = hb::shared::net::bot::role::login,
	game = hb::shared::net::bot::role::game,
};

/// <summary>What the connection does after the handshake has read one server frame.</summary>
/// <tags>handshake, state</tags>
struct handshake_step
{
	enum class outcome : std::uint8_t
	{
		wait,       // send reply (if any) and wait for the next server frame
		done,       // send reply (if any); the connection is admitted and normal traffic may start
		failed,     // close the connection; error says why (never the secret or a MAC)
	};

	outcome result = outcome::failed;
	std::vector<char> reply;   // a payload to frame and send, empty for none
	std::string error;
	bool probes_allowed = false;   // done: the server's challenge carried challenge_flag::allow_probes (HH-0757)
};

/// <summary>The bot side of one connection's handshake: the server sends PacketBotChallenge, the bot answers with PacketBotHello.</summary>
/// <tags>handshake, challenge, hmac, network thread</tags>
/// <remarks>Runs on the network thread between connect and the first application frame; it does no I/O itself. It fails closed: anything but one well-formed challenge ends the connection, a flag this version does not know included. The server sends no confirmation: after the hello the connection carries its role's normal protocol (HH-0651). The hello's MAC covers the challenge's flags, so the server admits the connection only when the bot host read the flags it sent (HH-0757).</remarks>
class bot_handshake_client
{
public:
	bot_handshake_client(bot_role role, std::shared_ptr<const bot_secret> secret);

	/// <summary>Takes one decrypted server frame of the handshake and says what to do next.</summary>
	/// <tags>handshake, challenge</tags>
	handshake_step on_server_frame(std::span<const char> payload);

	bot_role role() const { return m_role; }

private:
	bot_role m_role;
	std::shared_ptr<const bot_secret> m_secret;
	bool m_answered = false;
};

} // namespace hb::bot_host
