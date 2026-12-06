#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include "net_constants.h"

#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN

	/// <summary>The flags of a chat relay (PacketChatRelayHeader::flags).</summary>
	/// <tags>chat, relay, game master, flags</tags>
	namespace chat_relay_flag
	{
		enum : std::uint8_t
		{
			gm_tag = 0x01   // the sender was a GM in GM mode, not admin-invisible, when the line was sent
		};
	}

	/// <summary>The server's chat relay: header.msg_type is the sender's object id; the NUL-terminated text follows.</summary>
	/// <tags>chat, relay, whisper</tags>
	struct HB_PACKED PacketChatRelayHeader {
		PacketHeader header;
		char name[hb::shared::limits::CharNameLen];
		std::uint8_t chat_type;
		std::uint8_t flags;              // chat_relay_flag
	};

	HB_PACK_END

	static_assert(sizeof(PacketChatRelayHeader) == 19, "PacketChatRelayHeader wire size changed");
}
}
