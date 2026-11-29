#pragma once

#include "packet_headers.h"
#include "appearance.h"
#include "net_constants.h"

#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN
	struct HB_PACKED PacketLogCharacterListHeader {
		PacketHeader header;
		std::int32_t total_chars;
	};

	struct HB_PACKED PacketLogCharacterEntry {
		char name[hb::shared::limits::CharNameLen];
		hb::shared::entity::PlayerAppearance appearance;
		std::uint16_t sex;
		std::uint16_t skin;
		std::uint16_t level;
		std::uint32_t exp;
		char map_name[hb::shared::limits::MapNameLen];
	};

	struct HB_PACKED PacketLogNewCharacterCreatedHeader {
		PacketHeader header;
		char character_name[hb::shared::limits::CharNameLen];
		std::int32_t total_chars;
	};

	struct HB_PACKED PacketLogEnterGameConfirm {
		PacketHeader header;
		char game_server_addr[16];
		std::uint16_t game_server_port;
		char game_server_name[20];
	};

	/// <summary>LogResMsg::ClockSkew (msg_id and msg_type both): the login server refused a build token for its clock window and sends its own current window.</summary>
	/// <tags>login, clock skew, build token</tags>
	/// <remarks>The client takes the offset with hb::shared::version::learn_window_offset(server_window) and re-signs once on a new connection.</remarks>
	struct HB_PACKED PacketLogClockSkew {
		PacketHeader header;
		std::uint32_t server_window;
	};

	/// <summary>A login-server reply with no other payload: msg_id MsgId::ResponseLog, msg_type the LogResMsg or EnterGameRes code, and a login_fail_reason (none on success).</summary>
	/// <tags>login, reply, reason</tags>
	/// <remarks>Replies with a payload (the character lists, the enter-game address) keep their structs, framed the same way.</remarks>
	struct HB_PACKED PacketLogResult {
		PacketHeader header;
		std::uint8_t reason;
	};
	HB_PACK_END

	static_assert(sizeof(PacketLogResult) == 7, "PacketLogResult wire size changed");
}
}
