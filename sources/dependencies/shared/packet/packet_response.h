#pragma once

#include "packet_headers.h"
#include "packet_notify.h"
#include "net_constants.h"
#include "appearance.h"
#include "player_status_data.h"

#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN
	struct HB_PACKED PacketResponseInitPlayer {
		PacketHeader header;
	};

	// The server's UTC wall clock in milliseconds since the Unix epoch, with the request's token echoed.
	struct HB_PACKED PacketResponseServerTime {
		PacketHeader header;
		uint32_t token;
		uint64_t server_unix_ms;
	};

	struct HB_PACKED PacketResponseCivilRight {
		PacketHeader header;
		char location[hb::shared::limits::MapNameLen];
	};

	struct HB_PACKED PacketResponseRetrieveItem {
		PacketHeader header;
		int8_t bank_index;
		int8_t item_index;
	};

	struct HB_PACKED PacketResponseNoticementHeader {
		PacketHeader header;
	};

	struct HB_PACKED PacketResponseNoticementText {
		PacketHeader header;
		char text[1];
	};

	struct HB_PACKED PacketResponseChargedTeleport {
		PacketHeader header;
		int16_t reason;
	};

	struct HB_PACKED PacketResponseTeleportListHeader {
		PacketHeader header;
		int32_t count;
	};

	struct HB_PACKED PacketResponseTeleportListEntry {
		int32_t index;
		char map_name[hb::shared::limits::MapNameLen];
		int32_t x;
		int32_t y;
		int32_t cost;
	};

	struct HB_PACKED PacketResponseItemListHeader {
		PacketHeader header;
		uint8_t item_count;
	};

	struct HB_PACKED PacketResponseItemListEntry {
		char name[hb::shared::limits::ItemNameLen];
		uint64_t count;
		uint8_t item_type;
		uint8_t equip_pos;
		uint8_t is_equipped;
		int16_t level_limit;
		uint8_t gender_limit;
		uint16_t cur_durability;
		uint16_t weight;
		uint8_t item_color;
		uint8_t spec_value2;
		uint8_t custom_made;
		uint8_t prefix_type;
		uint8_t prefix_value;
		uint8_t secondary_type;
		uint8_t secondary_value;
		uint8_t enchant_bonus;
		int16_t item_id;           // Item ID for config lookup
		uint16_t max_durability;     // Maximum durability
	};

	struct HB_PACKED PacketResponseBankItemListHeader {
		uint16_t bank_item_count;
	};

	struct HB_PACKED PacketResponseBankItemEntry {
		char name[hb::shared::limits::ItemNameLen];
		uint64_t count;
		uint8_t item_type;
		uint8_t equip_pos;
		int16_t level_limit;
		uint8_t gender_limit;
		uint16_t cur_durability;
		uint16_t weight;
		uint8_t item_color;
		uint8_t spec_value2;
		uint8_t custom_made;
		uint8_t prefix_type;
		uint8_t prefix_value;
		uint8_t secondary_type;
		uint8_t secondary_value;
		uint8_t enchant_bonus;
		int16_t item_id;           // Item ID for config lookup
		uint16_t max_durability;     // Maximum durability
	};

	struct HB_PACKED PacketResponseMasteryData {
		char magic_mastery[hb::shared::limits::MaxMagicType];
		uint8_t skill_mastery[hb::shared::limits::MaxSkillType];
	};

	struct HB_PACKED PacketResponseDynamicObject {
		PacketHeader header;
		int16_t x;
		int16_t y;
		int16_t v1;
		int16_t v2;
		int16_t v3;
	};

	struct HB_PACKED PacketResponsePlayerCharacterContents {
		PacketHeader header;
		int32_t hp;
		int32_t mp;
		int32_t sp;
		int32_t ac;
		int32_t thac0;
		int32_t level;
		int32_t str;
		int32_t intel;
		int32_t vit;
		int32_t dex;
		int32_t mag;
		int32_t chr;
		uint16_t lu_point;
		uint8_t lu_unused[5];
		uint32_t exp;
		int32_t enemy_kills;
		int32_t pk_count;
		uint32_t reward_gold;
		char location[hb::shared::limits::MapNameLen];
		uint8_t super_attack_left;
		int16_t max_stats;
		int32_t max_level;
		int16_t max_bank_items;
	};

	struct HB_PACKED PacketResponseInitDataHeader {
		PacketHeader header;
		int16_t player_object_id;
		int16_t pivot_x;
		int16_t pivot_y;
		int16_t player_type;
		hb::shared::entity::PlayerAppearance appearance;
		hb::shared::entity::PlayerStatus status;
		char map_name[hb::shared::limits::MapNameLen];
		char cur_location[hb::shared::limits::MapNameLen];
		uint8_t sprite_alpha;
		uint8_t weather_status;
		int32_t contribution;
		uint8_t reserved_slot; // was observer_mode (HH-0246): kept so the wire layout is unchanged; sent as 0, ignored on read
		int32_t rating;
		int32_t hp;
		uint8_t discount;
	};

	// Protocol 5 (HH-0288): PlayerItemListContents entries, cut to the instance data like ItemObtained. The framing
	// stays: PacketResponseItemListHeader, the bag entries, PacketResponseBankItemListHeader, the bank entries, then
	// PacketResponseMasteryData.
	struct HB_PACKED PacketItemListEntry {
		PacketItemInstance item;
		uint8_t is_equipped;
	};

	struct HB_PACKED PacketBankListEntry {
		PacketItemInstance item;
	};
	HB_PACK_END

	static_assert(sizeof(PacketItemListEntry) == 24, "PacketItemListEntry wire size changed");
	static_assert(sizeof(PacketBankListEntry) == 23, "PacketBankListEntry wire size changed");
}
}
