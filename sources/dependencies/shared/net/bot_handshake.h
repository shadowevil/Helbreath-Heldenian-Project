#pragma once

#include "../packet/packet_common.h"
#include "../packet/packet_headers.h"
#include "../util/hmac.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

/// <summary>The bot host's admission handshake on the server's loopback bot port (HH-0651; d-152, d-153).</summary>
/// <tags>bot host, handshake, security</tags>
/// <remarks>Both frames use the normal wire frame [key:1][size:2][payload] (asio_socket.h encode_frame). On accept the server sends PacketBotChallenge; the peer's first frame must be PacketBotHello, exactly that size, or the connection is closed. After a good hello the same connection carries the normal login or game protocol of its role. Players never see these messages, so protocol_version does not cover them: bot_protocol_version does.</remarks>
namespace hb::shared::net::bot
{
	/// <summary>The version of this handshake and of the bot channel's rules; the server refuses any other.</summary>
	inline constexpr std::uint16_t bot_protocol_version = 1;

	/// <summary>Bytes of the server's random challenge.</summary>
	inline constexpr std::size_t challenge_bytes = 16;

	/// <summary>Bytes of the shared secret in bots/bot_secret.key (written there as hex, twice as many characters).</summary>
	inline constexpr std::size_t secret_bytes = 32;

	/// <summary>The PacketHeader msg_id of each handshake frame; no player message uses them.</summary>
	inline constexpr std::uint32_t challenge_msg_id = 0x0B0710C1;
	inline constexpr std::uint32_t hello_msg_id = 0x0B0710C2;

	/// <summary>Which connection of the normal protocol a bot connection becomes after its hello.</summary>
	namespace role
	{
		enum : std::uint8_t
		{
			login = 1, // one login-server request, as on the login port
			game = 2,  // a game session, as on the game port
		};
	}

	/// <summary>Whether a role byte names a role.</summary>
	[[nodiscard]] constexpr bool is_role(std::uint8_t value)
	{
		return value == role::login || value == role::game;
	}

	/// <summary>The account name prefix of every bot (d-148).</summary>
	inline constexpr std::string_view account_prefix = "bot-";

	/// <summary>Digits after the prefix of a bot account name (d-148).</summary>
	inline constexpr std::size_t account_digits = 6;

	/// <summary>Whether an account name is a bot's: ^bot-[0-9]{6}$, lower case as the server stores names.</summary>
	/// <tags>bot host, account name</tags>
	[[nodiscard]] constexpr bool is_bot_account_name(std::string_view name)
	{
		return name.size() == account_prefix.size() + account_digits && name.starts_with(account_prefix)
			&& std::all_of(name.begin() + account_prefix.size(), name.end(), [](char c) { return c >= '0' && c <= '9'; });
	}

	/// <summary>Whether an account name starts with the bot prefix; such an account is refused on the normal ports (d-158).</summary>
	/// <tags>bot host, account name</tags>
	[[nodiscard]] constexpr bool has_bot_prefix(std::string_view name)
	{
		return name.starts_with(account_prefix);
	}

	HB_PACK_BEGIN
	/// <summary>The server's first frame on the bot port: a fresh random challenge (msg_type 0).</summary>
	struct HB_PACKED PacketBotChallenge
	{
		hb::net::PacketHeader header; // msg_id challenge_msg_id
		std::uint8_t challenge[challenge_bytes];
	};
	HB_PACK_END
	static_assert(sizeof(PacketBotChallenge) == 22);

	HB_PACK_BEGIN
	/// <summary>The peer's first frame on the bot port (msg_type 0); mac is bot_hello_mac of the challenge and role.</summary>
	struct HB_PACKED PacketBotHello
	{
		hb::net::PacketHeader header; // msg_id hello_msg_id
		std::uint16_t bot_protocol_version;
		std::uint8_t role;
		std::uint8_t mac[hb::shared::util::sha256_digest_bytes];
	};
	HB_PACK_END
	static_assert(sizeof(PacketBotHello) == 41);

	/// <summary>HMAC-SHA256 keyed by the secret over the 17 bytes challenge || role.</summary>
	/// <tags>bot host, handshake, hmac</tags>
	[[nodiscard]] inline hb::shared::util::sha256_digest bot_hello_mac(std::span<const std::uint8_t> secret,
		std::span<const std::uint8_t, challenge_bytes> challenge, std::uint8_t role_byte)
	{
		std::array<std::uint8_t, challenge_bytes + 1> message{};
		std::copy(challenge.begin(), challenge.end(), message.begin());
		message.back() = role_byte;
		return hb::shared::util::hmac_sha256(secret, message);
	}
}
