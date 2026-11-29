#pragma once

#include "packet_headers.h"
#include "net_constants.h"
#include "appearance.h"
#include "player_status_data.h"

#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN
	struct HB_PACKED PacketEventCommonBase {
		PacketHeader header;
		std::int16_t x;
		std::int16_t y;
		std::int16_t v1;
		std::int16_t v2;
		std::int16_t v3;
	};

	struct HB_PACKED PacketEventCommonItem {
		PacketEventCommonBase base;
		std::uint32_t v4;
	};

	struct HB_PACKED PacketEventCommonMagic {
		PacketEventCommonBase base;
		std::int16_t v4;
	};

	/// <summary>Protocol 5 (HH-0288) EventCommon Magic: a spell visual from the caster's tile to its target tile.</summary>
	/// <tags>magic, spell, effect, event, protocol</tags>
	/// <remarks>effect_type is the magic id + 100, or 10 for the scan visual. caster_type is the caster's owner type; the client indexes its attacker height by it.</remarks>
	struct HB_PACKED PacketEventMagicEffect {
		PacketHeader header;
		std::int16_t x;
		std::int16_t y;
		std::int16_t dest_x;
		std::int16_t dest_y;
		std::int16_t effect_type;
		std::int16_t caster_type;
	};

	/// <summary>Protocol 5 (HH-0288) DynamicObject: a dynamic object appears (msg_type Confirm) or is removed (Reject) on a tile.</summary>
	/// <tags>dynamic object, map, event, protocol</tags>
	struct HB_PACKED PacketEventDynamicObject {
		PacketHeader header;
		std::int16_t x;
		std::int16_t y;
		std::uint16_t object_id;
		std::int16_t type;
	};

	struct HB_PACKED PacketEventNearTypeBShort {
		PacketHeader header;
		std::int16_t x;
		std::int16_t y;
		std::int16_t v1;
		std::int16_t v2;
		std::int16_t v3;
		std::int16_t v4;
	};

	struct HB_PACKED PacketEventNearTypeBDword {
		PacketHeader header;
		std::int16_t x;
		std::int16_t y;
		std::int16_t v1;
		std::int16_t v2;
		std::int16_t v3;
		std::uint32_t v4;
	};

	struct HB_PACKED PacketEventGroundItem {
		PacketHeader header;
		std::int16_t x;
		std::int16_t y;
		std::int16_t item_id;
		std::int16_t count;
		std::int16_t item_color;
		std::int16_t touch_effect_type;
		std::int16_t touch_effect_value1;
		std::int16_t touch_effect_value2;
		std::int16_t touch_effect_value3;
		std::int16_t special_effect_value1;
		std::int16_t special_effect_value2;
		std::int16_t special_effect_value3;
		std::uint16_t cur_durability;
		std::uint8_t custom_made;
		std::uint8_t prefix_type;
		std::uint8_t prefix_value;
		std::uint8_t secondary_type;
		std::uint8_t secondary_value;
		std::uint8_t enchant_bonus;
	};
	HB_PACK_END

	static_assert(sizeof(PacketEventMagicEffect) == 18, "PacketEventMagicEffect wire size changed");
	static_assert(sizeof(PacketEventDynamicObject) == 14, "PacketEventDynamicObject wire size changed");
}
}
