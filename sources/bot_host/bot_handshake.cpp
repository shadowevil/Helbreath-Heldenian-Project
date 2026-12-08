// bot_handshake.cpp: the client half of the bot socket handshake (d-152, HH-0651).

#include "bot_handshake.h"
#include <cstring>
#include <utility>

namespace hb::bot_host
{

namespace wire = hb::shared::net::bot;

bot_handshake_client::bot_handshake_client(bot_role role, std::shared_ptr<const bot_secret> secret)
	: m_role(role)
	, m_secret(std::move(secret))
{
}

handshake_step bot_handshake_client::on_server_frame(std::span<const char> payload)
{
	handshake_step step;
	step.result = handshake_step::outcome::failed;

	if (m_answered)
	{
		step.error = "a second handshake frame";
		return step;
	}
	if (payload.size() != sizeof(wire::PacketBotChallenge))
	{
		step.error = "the challenge has the wrong size";
		return step;
	}
	wire::PacketBotChallenge challenge{};
	std::memcpy(&challenge, payload.data(), sizeof(challenge));
	if (challenge.header.msg_id != wire::challenge_msg_id)
	{
		step.error = "the first frame is not a challenge";
		return step;
	}
	const std::uint8_t flags = challenge.flags;
	if ((flags & ~wire::known_challenge_flags) != 0)
	{
		step.error = "the challenge has a flag this build does not know";
		return step;
	}
	if (!m_secret || m_secret->bytes.size() != wire::secret_bytes)
	{
		step.error = "no usable secret";
		return step;
	}

	wire::PacketBotHello hello{};
	hello.header.msg_id = wire::hello_msg_id;
	hello.header.msg_type = 0;
	hello.bot_protocol_version = wire::bot_protocol_version;
	hello.role = static_cast<std::uint8_t>(m_role);
	const auto mac = wire::bot_hello_mac(m_secret->bytes,
		std::span<const std::uint8_t, wire::challenge_bytes>(challenge.challenge), hello.role, flags);
	std::memcpy(hello.mac, mac.data(), sizeof(hello.mac));

	const char* bytes = reinterpret_cast<const char*>(&hello);
	step.reply.assign(bytes, bytes + sizeof(hello));
	step.result = handshake_step::outcome::done;
	step.probes_allowed = (flags & wire::challenge_flag::allow_probes) != 0;
	m_answered = true;
	return step;
}

} // namespace hb::bot_host
