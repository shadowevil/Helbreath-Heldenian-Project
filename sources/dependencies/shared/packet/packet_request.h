#pragma once

#include "packet_headers.h"
#include "net_constants.h"

#include <cstddef>
#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN
	struct HB_PACKED PacketRequestHeaderOnly : packet_base {
		PacketHeader header;
	};

	struct HB_PACKED PacketRequestAngel : packet_base {
		PacketHeader header;
		char name[hb::shared::limits::NpcNameLen];
		int32_t angel_id;
	};

	struct HB_PACKED PacketRequestHeldenianScroll : packet_base {
		PacketHeader header;
		char name[hb::shared::limits::ItemNameLen];
		uint16_t item_id;
	};

	struct HB_PACKED PacketRequestName20 : packet_base {
		PacketHeader header;
		char name[hb::shared::limits::NpcNameLen];
	};

	struct HB_PACKED PacketRequestTeleportId : packet_base {
		PacketHeader header;
		int32_t teleport_id;
	};

	struct HB_PACKED PacketRequestPanning : packet_base {
		PacketHeader header;
		uint8_t dir;
	};

	struct HB_PACKED PacketRequestSetItemPos : packet_base {
		PacketHeader header;
		uint8_t dir;
		int16_t x;
		int16_t y;
	};

	struct HB_PACKED PacketCommandCheckConnection : packet_base {
		PacketHeader header;
		uint32_t time_ms;
		uint8_t client_major;
		uint8_t client_minor;
		uint8_t client_patch;
		// Build ID halves. A difference is a notice only: this message carries no proof.
		uint16_t build_id_high;
		uint16_t build_id_low;
	};

	// Asks the server for its wall clock. The token is echoed back untouched; the client uses its send time.
	struct HB_PACKED PacketRequestServerTime : packet_base {
		PacketHeader header;
		uint32_t token;
	};

	struct HB_PACKED PacketRequestInitPlayer : packet_base {
		PacketHeader header;
		char player[hb::shared::limits::CharNameLen];
		char account[hb::shared::limits::AccountNameLen];
		char password[hb::shared::limits::AccountPassLen];
		uint8_t is_observer;
		char server[20];
		uint8_t padding;
	};

	struct HB_PACKED PacketRequestLevelUpSettings : packet_base {
		PacketHeader header;
		int16_t str;
		int16_t vit;
		int16_t dex;
		int16_t intel;
		int16_t mag;
		int16_t chr;
	};

	struct HB_PACKED PacketRequestSellItemListEntry {
		uint8_t index;
		int32_t amount;
	};

	struct HB_PACKED PacketRequestSellItemList : packet_base {
		PacketHeader header;
		PacketRequestSellItemListEntry entries[12];
		uint8_t padding[4];
	};

	struct HB_PACKED PacketCommandChatMsgHeader : packet_base {
		PacketHeader header;
		int16_t x;
		int16_t y;
		char name[hb::shared::limits::CharNameLen];
		uint8_t chat_type;
	};

	struct HB_PACKED PacketCommandCommonBase {
		PacketHeader header;
		int16_t x;
		int16_t y;
		uint8_t dir;
	};

	struct HB_PACKED PacketCommandCommonWithTime : packet_base {
		PacketCommandCommonBase base;
		int32_t v1;
		int32_t v2;
		int32_t v3;
		uint32_t time_ms;
	};

	struct HB_PACKED PacketCommandCommonWithString : packet_base {
		PacketCommandCommonBase base;
		int32_t v1;
		int32_t v2;
		int32_t v3;
		char text[hb::shared::limits::ItemNameLen];
		int32_t v4;
	};

	struct HB_PACKED PacketCommandCommonItems : packet_base {
		PacketCommandCommonBase base;
		uint8_t item_ids[6];
		uint8_t padding;
	};

	struct HB_PACKED PacketCommandCommonBuild : packet_base {
		PacketCommandCommonBase base;
		char name[hb::shared::limits::ItemNameLen];
		uint8_t item_ids[6];
	};

	// The spell release (CommandCommon, msg_type CommonType::Magic), sent after the cast motion: base.x/y is the
	// player's tile, target_x/y the tile aimed at, magic_type the spell id (raw, 0-99), target_object_id the object
	// under the cursor when the player clicked (0 = none), which the server snaps the aim to (lag compensation).
	struct HB_PACKED PacketCommandCastMagic : packet_base {
		PacketCommandCommonBase base;
		int16_t target_x;
		int16_t target_y;
		int16_t magic_type;
		uint16_t target_object_id;
	};

	struct HB_PACKED PacketRequestRetrieveItem : packet_base {
		PacketHeader header;
		uint8_t item_slot;
	};

	struct HB_PACKED PacketRequestNoticement : packet_base {
		PacketHeader header;
		int32_t value;
	};

	struct HB_PACKED PacketRequestStateChange : packet_base {
		PacketHeader header;
		int16_t str;
		int16_t vit;
		int16_t dex;
		int16_t intel;
		int16_t mag;
		int16_t chr;
	};

	// A CommandMotion request; header.msg_type is the action (hb::shared::action::Type). seq is the client's
	// request number: every reply to this request (MoveConfirm, MotionConfirm, MotionReject) echoes it.
	struct HB_PACKED PacketCommandMotionBase {
		PacketHeader header;
		uint16_t seq;
		int16_t x;       // the tile the client says the player stands on
		int16_t y;
		uint8_t dir;
		uint32_t time_ms; // the client's clock
	};

	// stop, Move, Run, DamageMove, GetItem.
	struct HB_PACKED PacketCommandMotion : packet_base {
		PacketCommandMotionBase base;
	};

	// Attack, AttackMove.
	struct HB_PACKED PacketCommandMotionAttack : packet_base {
		PacketCommandMotionBase base;
		int16_t target_x;
		int16_t target_y;
		int16_t attack_type;
		uint16_t target_id; // the target's object id, 0 = none
	};

	// Magic: the cast motion.
	struct HB_PACKED PacketCommandMotionMagic : packet_base {
		PacketCommandMotionBase base;
		int16_t magic_type;
	};
	HB_PACK_END

	// The motion request wire sizes: the server refuses a CommandMotion shorter than its struct.
	static_assert(sizeof(PacketCommandMotionBase) == 17, "PacketCommandMotionBase wire size changed");
	static_assert(sizeof(PacketCommandMotion) == 17, "PacketCommandMotion wire size changed");
	static_assert(sizeof(PacketCommandMotionAttack) == 25, "PacketCommandMotionAttack wire size changed");
	static_assert(sizeof(PacketCommandMotionMagic) == 19, "PacketCommandMotionMagic wire size changed");

	// The CommandCommon layouts: the server requires the base and reads v1-v3 from any layout long enough, and the
	// text and v4 only from a whole WithString (client_common_handler), so WithTime and WithString must agree up to
	// the text. Items, Build and CastMagic are read whole by their own handlers.
	static_assert(sizeof(PacketCommandCommonBase) == 11, "PacketCommandCommonBase wire size changed");
	static_assert(sizeof(PacketCommandCommonWithTime) == 27, "PacketCommandCommonWithTime wire size changed");
	static_assert(sizeof(PacketCommandCommonWithString) == 69, "PacketCommandCommonWithString wire size changed");
	static_assert(sizeof(PacketCommandCommonItems) == 18, "PacketCommandCommonItems wire size changed");
	static_assert(sizeof(PacketCommandCommonBuild) == 59, "PacketCommandCommonBuild wire size changed");
	static_assert(sizeof(PacketCommandCastMagic) == 19, "PacketCommandCastMagic wire size changed");
	static_assert(offsetof(PacketCommandCommonWithTime, time_ms) == offsetof(PacketCommandCommonWithString, text),
		"WithTime and WithString must share the base and v1-v3");

	// The other request wire sizes: the server refuses a request shorter than its struct (HH-0211).
	static_assert(sizeof(PacketRequestPanning) == 7, "PacketRequestPanning wire size changed");
	static_assert(sizeof(PacketRequestSetItemPos) == 11, "PacketRequestSetItemPos wire size changed");
	static_assert(sizeof(PacketCommandCheckConnection) == 17, "PacketCommandCheckConnection wire size changed");
	static_assert(sizeof(PacketRequestLevelUpSettings) == 18, "PacketRequestLevelUpSettings wire size changed");
	static_assert(sizeof(PacketRequestStateChange) == 18, "PacketRequestStateChange wire size changed");
	static_assert(sizeof(PacketRequestSellItemListEntry) == 5, "PacketRequestSellItemListEntry wire size changed");
	static_assert(sizeof(PacketRequestSellItemList) == 70, "PacketRequestSellItemList wire size changed");
	static_assert(sizeof(PacketRequestRetrieveItem) == 7, "PacketRequestRetrieveItem wire size changed");
	static_assert(sizeof(PacketRequestAngel) == sizeof(PacketHeader) + hb::shared::limits::NpcNameLen + 4,
		"PacketRequestAngel wire size changed");
	static_assert(sizeof(PacketRequestInitPlayer) == sizeof(PacketHeader) + hb::shared::limits::CharNameLen + hb::shared::limits::AccountNameLen
		+ hb::shared::limits::AccountPassLen + 22, "PacketRequestInitPlayer wire size changed");
	static_assert(sizeof(PacketCommandChatMsgHeader) == sizeof(PacketHeader) + 4 + hb::shared::limits::CharNameLen + 1,
		"PacketCommandChatMsgHeader wire size changed");
}
}
