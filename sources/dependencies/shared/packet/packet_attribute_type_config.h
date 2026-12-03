#pragma once

#include "packet_common.h"
#include "packet_headers.h"

#include <cstdint>

namespace hb {
namespace net {

	namespace attribute_type_half
	{
		enum type : std::uint8_t
		{
			prefix = 0,
			secondary = 1
		};
	}

	HB_PACK_BEGIN
	/// <summary>The multiplier for one prefix or secondary type in the enclosing half.</summary>
	struct HB_PACKED PacketAttributeTypeEntry
	{
		std::uint8_t type_id;
		std::uint8_t multiplier;
	};
	static_assert(sizeof(PacketAttributeTypeEntry) == 2);

	/// <summary>One whole prefix or secondary table followed by entry_count multiplier entries.</summary>
	struct HB_PACKED PacketAttributeTypeConfigHeader
	{
		PacketHeader header;
		std::uint16_t entry_count;
		std::uint16_t total_entries;
		std::uint16_t packet_index;
		std::uint8_t entry_type;
	};
	static_assert(sizeof(PacketAttributeTypeConfigHeader) == 13);
	HB_PACK_END
}
}
