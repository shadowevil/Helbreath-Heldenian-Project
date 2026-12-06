#pragma once

#include "packet_headers.h"
#include "build_flags.h"
#include "net_constants.h"

#include <cstddef>
#include <cstdint>

namespace hb {
namespace net {
	HB_PACK_BEGIN
	/// <summary>A request that is its header alone, among them every CommandCommon sub-type without data, RequestHeldenianTpList and MsgId::CommandChatMsg (the NUL-terminated text follows).</summary>
	/// <tags>request, header only, command common, chat</tags>
	/// <remarks>Header-only CommandCommon sub-types: the toggles, reward money, fish, special ability, cancel quest, occupy flag, cancel exchange, the repair-all pair, hunt mode, quest accepted, magic ability, party leave and party members. Chat and slash commands share one id (d-079); the server builds the relay (PacketChatRelayHeader).</remarks>
	struct HB_PACKED PacketRequestHeaderOnly : packet_base {
		PacketHeader header;
	};

	/// <summary>Confirm exchange terms at the server revision the client displayed.</summary>
	struct HB_PACKED PacketRequestConfirmExchange : packet_base {
		PacketHeader header;
		uint32_t offer_revision;
	};

	/// <summary>MsgId::RequestTeleportList: the teleport NPC whose destinations the client asks for.</summary>
	/// <tags>teleport, teleport list, npc</tags>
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

	/// <summary>Asks the server for its wall clock. The token is echoed back untouched; the client uses its send time.</summary>
	/// <tags>server time, clock</tags>
	struct HB_PACKED PacketRequestServerTime : packet_base {
		PacketHeader header;
		uint32_t token;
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

	struct HB_PACKED PacketRequestRetrieveItem : packet_base {
		PacketHeader header;
		uint16_t item_slot;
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

	/// <summary>The part every CommandMotion request shares; header.msg_type is the action (hb::shared::action::Type).</summary>
	/// <tags>motion, request, seq</tags>
	/// <remarks>seq is the client's request number: every reply to this request (MoveConfirm, MotionConfirm, MotionReject) echoes it.</remarks>
	struct HB_PACKED PacketCommandMotionBase {
		PacketHeader header;
		uint16_t seq;
		int16_t x;       // the tile the client says the player stands on
		int16_t y;
		uint8_t dir;
		uint32_t time_ms; // the client's clock
	};

	/// <summary>A motion without a payload: stop, Move, Run, DamageMove, GetItem.</summary>
	/// <tags>motion, move, run</tags>
	struct HB_PACKED PacketCommandMotion : packet_base {
		PacketCommandMotionBase base;
	};

	/// <summary>Attack and AttackMove: the target tile, the attack type and the target's object id.</summary>
	/// <tags>motion, combat, attack</tags>
	struct HB_PACKED PacketCommandMotionAttack : packet_base {
		PacketCommandMotionBase base;
		int16_t target_x;
		int16_t target_y;
		int16_t attack_type;
		uint16_t target_id; // the target's object id, 0 = none
	};

	/// <summary>Magic: the cast motion, carrying the spell id.</summary>
	/// <tags>motion, magic, spell cast</tags>
	struct HB_PACKED PacketCommandMotionMagic : packet_base {
		PacketCommandMotionBase base;
		int16_t magic_type;
	};

	// The CommandCommon requests below: the envelope is the bare PacketHeader (msg_id CommandCommon, msg_type the
	// CommonType), and the server uses its own player tile. Each sub-type that carries data has one struct, which the
	// server requires whole for that msg_type (HH-0288).

	/// <summary>equip_item, ReleaseItem, UpgradeItem, ReqRepairItemConfirm: an inventory slot (0 to MaxItems - 1).</summary>
	/// <tags>command common, item, inventory slot</tags>
	struct HB_PACKED PacketRequestItemIndex : packet_base {
		PacketHeader header;
		uint8_t item_index;
	};

	/// <summary>ReqUseSkill, ReqSetDownSkillIndex: a skill (0 to MaxSkillType - 1).</summary>
	/// <tags>command common, skill</tags>
	struct HB_PACKED PacketRequestSkillIndex : packet_base {
		PacketHeader header;
		uint8_t skill_index;
	};

	/// <summary>ItemDrop (amount -1 = the whole stack), set_exchange_item, ReqSellItemConfirm.</summary>
	/// <tags>command common, item, drop, exchange, sell</tags>
	struct HB_PACKED PacketRequestItemAmount : packet_base {
		PacketHeader header;
		uint8_t item_index;
		int32_t amount;
	};

	/// <summary>ReqUseItem, both paths: a plain use sends target 0,0 and dest_item_index -1.</summary>
	/// <tags>command common, item, use item</tags>
	struct HB_PACKED PacketRequestUseItem : packet_base {
		PacketHeader header;
		uint8_t item_index;
		int16_t target_x;          // the tile a tool or scroll is used on
		int16_t target_y;
		int16_t dest_item_index;   // the inventory item a dye or similar is used on, -1 = none
	};

	/// <summary>GiveItemToChar, ExchangeItemToChar: the target is found by its object id; the server reads its tile.</summary>
	/// <tags>command common, item, give, exchange</tags>
	struct HB_PACKED PacketRequestGiveItem : packet_base {
		PacketHeader header;
		uint8_t item_index;
		int32_t amount;
		uint16_t target_object_id;
	};

	/// <summary>ReqSellItem: the sell-price quote. The server reads the NPC type from npc_object_id.</summary>
	/// <tags>command common, shop, sell, quote</tags>
	struct HB_PACKED PacketRequestSellQuote : packet_base {
		PacketHeader header;
		uint8_t item_index;
		int32_t amount;
		uint16_t npc_object_id;
	};

	/// <summary>ReqRepairItem: the repair-price quote. The server reads the NPC type from npc_object_id.</summary>
	/// <tags>command common, shop, repair, quote</tags>
	struct HB_PACKED PacketRequestRepairQuote : packet_base {
		PacketHeader header;
		uint8_t item_index;
		uint16_t npc_object_id;
	};

	/// <summary>ReqPurchaseItem: buy quantity of item_id, made with +made_plus, from the shop of npc_object_id.</summary>
	/// <tags>command common, shop, purchase</tags>
	struct HB_PACKED PacketRequestPurchaseItem : packet_base {
		PacketHeader header;
		int16_t item_id;
		int32_t quantity;
		uint16_t npc_object_id;
		uint8_t made_plus;
	};

	/// <summary>ReqStudyMagic: the spell id (0 to MaxMagicType - 1), not its name.</summary>
	/// <tags>command common, magic, study</tags>
	struct HB_PACKED PacketRequestStudyMagic : packet_base {
		PacketHeader header;
		uint8_t magic_id;
	};

	/// <summary>TalkToNpc: the NPC's object id; the server reads the NPC type and checks the range.</summary>
	/// <tags>command common, npc, talk, quest</tags>
	struct HB_PACKED PacketRequestTalkToNpc : packet_base {
		PacketHeader header;
		uint16_t npc_object_id;
	};

	/// <summary>CraftItem, ReqCreatePortion, ReqCreateSlate: up to six inventory slots, 0xFF = empty.</summary>
	/// <tags>command common, crafting, potion, slate</tags>
	struct HB_PACKED PacketRequestItemSlots : packet_base {
		PacketHeader header;
		uint8_t item_ids[6];
	};

	/// <summary>BuildItem: the recipe name and up to six inventory slots, 0xFF = empty.</summary>
	/// <tags>command common, manufacture, build item</tags>
	struct HB_PACKED PacketRequestBuildItem : packet_base {
		PacketHeader header;
		char name[hb::shared::limits::ItemNameLen];
		uint8_t item_ids[6];
	};

	/// <summary>Magic: the spell release after the cast motion: the tile aimed at, the spell id (0-99) and the object under the cursor at the click (0 = none).</summary>
	/// <tags>command common, magic, spell cast</tags>
	/// <remarks>The server snaps the aim to target_object_id (lag compensation).</remarks>
	struct HB_PACKED PacketRequestCastMagic : packet_base {
		PacketHeader header;
		int16_t target_x;
		int16_t target_y;
		int16_t magic_type;
		uint16_t target_object_id;
	};

	/// <summary>RequestPartyInvite: invite (or ask to join) the named player.</summary>
	/// <tags>command common, party, invite</tags>
	struct HB_PACKED PacketRequestPartyInvite : packet_base {
		PacketHeader header;
		char name[hb::shared::limits::CharNameLen];
	};

	/// <summary>RequestAcceptJoinParty (CommandCommon) and MsgId::RequestResurrectAnswer: 1 = yes, 0 = no.</summary>
	/// <tags>party, resurrect, answer</tags>
	struct HB_PACKED PacketRequestAnswer : packet_base {
		PacketHeader header;
		uint8_t accept;
	};

	/// <summary>RequestSelectCrusadeDuty: the duty the player picks.</summary>
	/// <tags>command common, crusade, duty</tags>
	struct HB_PACKED PacketRequestCrusadeDuty : packet_base {
		PacketHeader header;
		uint8_t duty;
	};

	/// <summary>RequestMapStatus: the crusade structure map of map_name.</summary>
	/// <tags>command common, crusade, map status</tags>
	struct HB_PACKED PacketRequestCrusadeMap : packet_base {
		PacketHeader header;
		char map_name[hb::shared::limits::MapNameLen];
	};

	/// <summary>SummonWarUnit: one unit, placed at the server's own player tile.</summary>
	/// <tags>command common, crusade, summon, war unit</tags>
	struct HB_PACKED PacketRequestSummonWarUnit : packet_base {
		PacketHeader header;
		int16_t unit_type;     // the NPC type
		uint8_t guard_mode;    // 0 = follow, 1 = guard
	};

	/// <summary>ReqGetHeroMantle: the hero item to take.</summary>
	/// <tags>command common, hero item</tags>
	struct HB_PACKED PacketRequestHeroMantle : packet_base {
		PacketHeader header;
		int16_t item_id;
	};

#ifdef TESTER_ONLY
	/// <summary>TesterAction, TesterItemSearch, TesterCreateItem, TesterMapList: three values and a text.</summary>
	/// <tags>tester, command common</tags>
	/// <remarks>Tester menu only; the per-command split is out of scope (d-073).</remarks>
	struct HB_PACKED PacketRequestTesterCommand : packet_base {
		PacketHeader header;
		int32_t v1;
		int32_t v2;
		int32_t v3;
		char text[hb::shared::limits::ItemNameLen];
	};
#endif // TESTER_ONLY

	/// <summary>MsgId::RequestAngel: angel_id 1-4 = STR, DEX, INT, MAG.</summary>
	/// <tags>angel, tutelary angel, pendant</tags>
	struct HB_PACKED PacketRequestAngelPendant : packet_base {
		PacketHeader header;
		uint8_t angel_id;
	};

	/// <summary>MsgId::RequestHeldenianScroll: the summon scroll (item 875-880) a player buys with construction points at the command hall.</summary>
	/// <tags>heldenian, summon scroll, command hall</tags>
	/// <remarks>3.82 also sent the NPC's name ("Gail"), which its server never read; it is dropped.</remarks>
	struct HB_PACKED PacketRequestHeldenianScroll : packet_base {
		PacketHeader header;
		uint16_t item_id;
	};

	/// <summary>MsgId::RequestInitPlayer: binds the game connection to the character.</summary>
	/// <tags>login, enter game, bind</tags>
	/// <remarks>The password stays: it binds the game-entry record.</remarks>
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

	// The other request wire sizes: the server refuses a request shorter than its struct (HH-0211).
	static_assert(sizeof(PacketRequestSetItemPos) == 11, "PacketRequestSetItemPos wire size changed");
	static_assert(sizeof(PacketCommandCheckConnection) == 17, "PacketCommandCheckConnection wire size changed");
	static_assert(sizeof(PacketRequestLevelUpSettings) == 18, "PacketRequestLevelUpSettings wire size changed");
	static_assert(sizeof(PacketRequestStateChange) == 18, "PacketRequestStateChange wire size changed");
	static_assert(sizeof(PacketRequestSellItemListEntry) == 5, "PacketRequestSellItemListEntry wire size changed");
	static_assert(sizeof(PacketRequestSellItemList) == 70, "PacketRequestSellItemList wire size changed");
	static_assert(sizeof(PacketRequestRetrieveItem) == 8, "PacketRequestRetrieveItem wire size changed");

	// The CommandCommon request wire sizes: the server requires the whole struct for its msg_type.
	static_assert(sizeof(PacketHeader) == 6, "PacketHeader wire size changed");
	static_assert(sizeof(PacketRequestHeaderOnly) == 6, "PacketRequestHeaderOnly wire size changed");
	static_assert(sizeof(PacketRequestConfirmExchange) == 10, "PacketRequestConfirmExchange wire size changed");
	static_assert(sizeof(PacketRequestItemIndex) == 7, "PacketRequestItemIndex wire size changed");
	static_assert(sizeof(PacketRequestSkillIndex) == 7, "PacketRequestSkillIndex wire size changed");
	static_assert(sizeof(PacketRequestItemAmount) == 11, "PacketRequestItemAmount wire size changed");
	static_assert(sizeof(PacketRequestUseItem) == 13, "PacketRequestUseItem wire size changed");
	static_assert(sizeof(PacketRequestGiveItem) == 13, "PacketRequestGiveItem wire size changed");
	static_assert(sizeof(PacketRequestSellQuote) == 13, "PacketRequestSellQuote wire size changed");
	static_assert(sizeof(PacketRequestRepairQuote) == 9, "PacketRequestRepairQuote wire size changed");
	static_assert(sizeof(PacketRequestPurchaseItem) == 15, "PacketRequestPurchaseItem wire size changed");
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
	static_assert(sizeof(PacketRequestHeldenianScroll) == 8, "PacketRequestHeldenianScroll wire size changed");
	static_assert(sizeof(PacketRequestPlayerBind) == 39, "PacketRequestPlayerBind wire size changed");
}
}
