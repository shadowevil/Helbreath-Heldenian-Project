#pragma once

#include "packet_headers.h"
#include "build_flags.h"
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

	struct HB_PACKED PacketRequestName20 : packet_base {
		PacketHeader header;
		char name[hb::shared::limits::NpcNameLen];
	};

	struct HB_PACKED PacketRequestTeleportId : packet_base {
		PacketHeader header;
		int32_t teleport_id;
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
		uint8_t reserved_slot; // was is_observer (HH-0246): kept so the wire layout is unchanged; sent as 0, ignored on read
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

	// ---- Protocol 5 (HH-0288): the typed CommandCommon requests ----
	// The envelope is the bare PacketHeader (msg_id CommandCommon, msg_type the CommonType): the player tile, dir and
	// time of PacketCommandCommonBase are gone, since the server uses its own. Each sub-type that carries data has
	// one struct, read whole; the server requires exactly that struct for that msg_type. Spec and field mapping:
	// .claude/design/plans/protocol-authority-audit/w3-structs.md. The old layouts above go in package F.

	// Every header-only sub-type (toggles, reward money, fish, special ability, cancel quest, occupy flag, cancel and
	// confirm exchange, repair-all pair, hunt mode, quest accepted, magic ability, party leave and members) is a
	// PacketRequestHeaderOnly.

	// equip_item, ReleaseItem, UpgradeItem, ReqRepairItemConfirm: an inventory slot (0 to MaxItems - 1).
	struct HB_PACKED PacketRequestItemIndex : packet_base {
		PacketHeader header;
		uint8_t item_index;
	};

	// ReqUseSkill, ReqSetDownSkillIndex: a skill (0 to MaxSkillType - 1).
	struct HB_PACKED PacketRequestSkillIndex : packet_base {
		PacketHeader header;
		uint8_t skill_index;
	};

	// ItemDrop (amount -1 = the whole stack), set_exchange_item, ReqSellItemConfirm.
	struct HB_PACKED PacketRequestItemAmount : packet_base {
		PacketHeader header;
		uint8_t item_index;
		int32_t amount;
	};

	// ReqUseItem, both paths: a plain use sends target 0,0 and dest_item_index -1.
	struct HB_PACKED PacketRequestUseItem : packet_base {
		PacketHeader header;
		uint8_t item_index;
		int16_t target_x;          // the tile a tool or scroll is used on
		int16_t target_y;
		int16_t dest_item_index;   // the inventory item a dye or similar is used on, -1 = none
	};

	// GiveItemToChar, ExchangeItemToChar: the target is found by its object id; the server reads its tile.
	struct HB_PACKED PacketRequestGiveItem : packet_base {
		PacketHeader header;
		uint8_t item_index;
		int32_t amount;
		uint16_t target_object_id;
	};

	// ReqSellItem: the sell-price quote. The server reads the NPC type from npc_object_id.
	struct HB_PACKED PacketRequestSellQuote : packet_base {
		PacketHeader header;
		uint8_t item_index;
		int32_t amount;
		uint16_t npc_object_id;
	};

	// ReqRepairItem: the repair-price quote. The server reads the NPC type from npc_object_id.
	struct HB_PACKED PacketRequestRepairQuote : packet_base {
		PacketHeader header;
		uint8_t item_index;
		uint16_t npc_object_id;
	};

	// ReqPurchaseItem: buy quantity of item_id from the shop of npc_object_id.
	struct HB_PACKED PacketRequestPurchaseItem : packet_base {
		PacketHeader header;
		int16_t item_id;
		int32_t quantity;
		uint16_t npc_object_id;
	};

	// ReqStudyMagic: the spell id (0 to MaxMagicType - 1), not its name.
	struct HB_PACKED PacketRequestStudyMagic : packet_base {
		PacketHeader header;
		uint8_t magic_id;
	};

	// TalkToNpc: the NPC's object id; the server reads the NPC type and checks the range.
	struct HB_PACKED PacketRequestTalkToNpc : packet_base {
		PacketHeader header;
		uint16_t npc_object_id;
	};

	// CraftItem, ReqCreatePortion, ReqCreateSlate: up to six inventory slots, 0xFF = empty.
	struct HB_PACKED PacketRequestItemSlots : packet_base {
		PacketHeader header;
		uint8_t item_ids[6];
	};

	// BuildItem: the recipe name and up to six inventory slots, 0xFF = empty.
	struct HB_PACKED PacketRequestBuildItem : packet_base {
		PacketHeader header;
		char name[hb::shared::limits::ItemNameLen];
		uint8_t item_ids[6];
	};

	// Magic: the spell release, PacketCommandCastMagic without the base. magic_type is the spell id (0-99),
	// target_object_id the object under the cursor at the click (0 = none).
	struct HB_PACKED PacketRequestCastMagic : packet_base {
		PacketHeader header;
		int16_t target_x;
		int16_t target_y;
		int16_t magic_type;
		uint16_t target_object_id;
	};

	// RequestPartyInvite: invite (or ask to join) the named player.
	struct HB_PACKED PacketRequestPartyInvite : packet_base {
		PacketHeader header;
		char name[hb::shared::limits::CharNameLen];
	};

	// RequestAcceptJoinParty (CommandCommon) and MsgId::RequestResurrectAnswer: 1 = yes, 0 = no.
	struct HB_PACKED PacketRequestAnswer : packet_base {
		PacketHeader header;
		uint8_t accept;
	};

	// RequestSelectCrusadeDuty.
	struct HB_PACKED PacketRequestCrusadeDuty : packet_base {
		PacketHeader header;
		uint8_t duty;
	};

	// RequestMapStatus: the crusade structure map of map_name (mode 1 is gone; mode 3 was the only live one).
	struct HB_PACKED PacketRequestCrusadeMap : packet_base {
		PacketHeader header;
		char map_name[hb::shared::limits::MapNameLen];
	};

	// SummonWarUnit: the unit is placed at the server's own player tile; the count is always 1.
	struct HB_PACKED PacketRequestSummonWarUnit : packet_base {
		PacketHeader header;
		int16_t unit_type;     // the NPC type
		uint8_t guard_mode;    // 0 = follow, 1 = guard
	};

	// ReqGetHeroMantle.
	struct HB_PACKED PacketRequestHeroMantle : packet_base {
		PacketHeader header;
		int16_t item_id;
	};

#ifdef TESTER_ONLY
	// TesterAction, TesterItemSearch, TesterCreateItem, TesterMapList: the old v1-v3 and text without the base
	// (the per-command split is out of scope, d-073).
	struct HB_PACKED PacketRequestTesterCommand : packet_base {
		PacketHeader header;
		int32_t v1;
		int32_t v2;
		int32_t v3;
		char text[hb::shared::limits::ItemNameLen];
	};
#endif // TESTER_ONLY

	// ---- Protocol 5 (HH-0288): the other new requests ----

	// MsgId::RequestAngel: angel_id 1-4 = STR, DEX, INT, MAG (the NPC name is gone).
	struct HB_PACKED PacketRequestAngelPendant : packet_base {
		PacketHeader header;
		uint8_t angel_id;
	};

	// MsgId::CommandChatMsg is a PacketRequestHeaderOnly, then the NUL-terminated text (one id for chat and slash
	// commands, d-079). The server builds the relay (PacketChatRelayHeader) instead of rewriting the request.

	// MsgId::RequestInitPlayer: bind the game connection (server[20] and reserved_slot are gone).
	struct HB_PACKED PacketRequestPlayerBind : packet_base {
		PacketHeader header;
		char player[hb::shared::limits::CharNameLen];
		char account[hb::shared::limits::AccountNameLen];
		char password[hb::shared::limits::AccountPassLen];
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

	// Protocol 5 (HH-0288) request wire sizes: the server requires the whole struct for its msg_type.
	static_assert(sizeof(PacketHeader) == 6, "PacketHeader wire size changed");
	static_assert(sizeof(PacketRequestHeaderOnly) == 6, "PacketRequestHeaderOnly wire size changed");
	static_assert(sizeof(PacketRequestItemIndex) == 7, "PacketRequestItemIndex wire size changed");
	static_assert(sizeof(PacketRequestSkillIndex) == 7, "PacketRequestSkillIndex wire size changed");
	static_assert(sizeof(PacketRequestItemAmount) == 11, "PacketRequestItemAmount wire size changed");
	static_assert(sizeof(PacketRequestUseItem) == 13, "PacketRequestUseItem wire size changed");
	static_assert(sizeof(PacketRequestGiveItem) == 13, "PacketRequestGiveItem wire size changed");
	static_assert(sizeof(PacketRequestSellQuote) == 13, "PacketRequestSellQuote wire size changed");
	static_assert(sizeof(PacketRequestRepairQuote) == 9, "PacketRequestRepairQuote wire size changed");
	static_assert(sizeof(PacketRequestPurchaseItem) == 14, "PacketRequestPurchaseItem wire size changed");
	static_assert(sizeof(PacketRequestStudyMagic) == 7, "PacketRequestStudyMagic wire size changed");
	static_assert(sizeof(PacketRequestTalkToNpc) == 8, "PacketRequestTalkToNpc wire size changed");
	static_assert(sizeof(PacketRequestItemSlots) == 12, "PacketRequestItemSlots wire size changed");
	static_assert(sizeof(PacketRequestBuildItem) == 54, "PacketRequestBuildItem wire size changed");
	static_assert(sizeof(PacketRequestCastMagic) == 14, "PacketRequestCastMagic wire size changed");
	static_assert(sizeof(PacketRequestPartyInvite) == 17, "PacketRequestPartyInvite wire size changed");
	static_assert(sizeof(PacketRequestAnswer) == 7, "PacketRequestAnswer wire size changed");
	static_assert(sizeof(PacketRequestCrusadeDuty) == 7, "PacketRequestCrusadeDuty wire size changed");
	static_assert(sizeof(PacketRequestCrusadeMap) == 17, "PacketRequestCrusadeMap wire size changed");
	static_assert(sizeof(PacketRequestSummonWarUnit) == 9, "PacketRequestSummonWarUnit wire size changed");
	static_assert(sizeof(PacketRequestHeroMantle) == 8, "PacketRequestHeroMantle wire size changed");
#ifdef TESTER_ONLY
	static_assert(sizeof(PacketRequestTesterCommand) == 60, "PacketRequestTesterCommand wire size changed");
#endif // TESTER_ONLY
	static_assert(sizeof(PacketRequestAngelPendant) == 7, "PacketRequestAngelPendant wire size changed");
	static_assert(sizeof(PacketRequestPlayerBind) == 39, "PacketRequestPlayerBind wire size changed");
}
}
