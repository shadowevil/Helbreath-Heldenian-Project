#pragma once

#include "packet_common.h"

#include <cstdint>

namespace hb {
namespace net {

	/// <summary>The empty base of every sendable packet struct: a type-safe send API without void*, and no layout cost (EBO).</summary>
	/// <tags>packet, send, transport</tags>
	struct packet_base {};

	HB_PACK_BEGIN
	struct HB_PACKED PacketHeader
	{
		std::uint32_t msg_id;
		std::uint16_t msg_type;
	};
	HB_PACK_END
}
}
