#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include "net_constants.h"

#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN

	/// <summary>The server's chat relay: header.msg_type is the sender's object id; the NUL-terminated text follows.</summary>
	/// <tags>chat, relay, whisper</tags>
	struct HB_PACKED PacketChatRelayHeader {
		PacketHeader header;
		char name[hb::shared::limits::CharNameLen];
		std::uint8_t chat_type;
	};

	HB_PACK_END

	static_assert(sizeof(PacketChatRelayHeader) == 18, "PacketChatRelayHeader wire size changed");
}
}
