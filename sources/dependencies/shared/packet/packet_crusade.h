#pragma once

#include "packet_common.h"
#include "net_constants.h"

#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN

	/// <summary>The head of a meteor strike's structure HP data: one uint16 HP per strike point follows.</summary>
	/// <tags>crusade, meteor, strike points</tags>
	struct HB_PACKED MeteorStrikeHeader {
		std::uint16_t total_points;
	};

	/// <summary>The Heldenian teleport reply's payload (30 bytes), after the PacketHeader.</summary>
	/// <tags>heldenian, teleport</tags>
	/// <remarks>The original wrote each short with cp += 4, so every value has an int32 slot.</remarks>
	struct HB_PACKED HeldenianTeleportResponse {
		std::int32_t count;       // always 4
		std::int32_t location;    // 1-4
		char map_name[hb::shared::limits::MapNameLen];
		std::int32_t x;
		std::int32_t y;
		std::int32_t why_return;
	};

	HB_PACK_END
}
}
