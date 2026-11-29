#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include "net_constants.h"

#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN

	// Chat message packet header (variable-length message follows)
	struct HB_PACKED PacketChatMsg {
		PacketHeader header;
		std::int16_t reserved1;
		std::int16_t reserved2;
		char name[hb::shared::limits::CharNameLen];
		std::uint8_t chat_type;
	};

	// Protocol 5 (HH-0288): the server's chat relay, built fresh instead of rewriting the request in place.
	// header.msg_type is the sender's object id; the NUL-terminated text follows. x, y and the reserved shorts are gone.
	struct HB_PACKED PacketChatRelayHeader {
		PacketHeader header;
		char name[hb::shared::limits::CharNameLen];
		std::uint8_t chat_type;
	};

	HB_PACK_END

	static_assert(sizeof(PacketChatRelayHeader) == 18, "PacketChatRelayHeader wire size changed");
}
}
