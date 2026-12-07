#pragma once

#include "packet_headers.h"
#include "build_flags.h"
#include "net_constants.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace hb {
namespace net {
	HB_PACK_BEGIN
	constexpr std::size_t kMaxItems = 50;
	constexpr std::size_t kMaxMagicType = 100;
	constexpr std::size_t kMaxSkillType = 60;
	struct HB_PACKED PacketNotifyCraftingFail {
		PacketHeader header;
		int32_t reason;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyAngelFailed {
		PacketHeader header;
		int32_t reason;
	};

	struct HB_PACKED PacketNotifyApocGateOpen {
		PacketHeader header;
		int32_t gate_x;
		int32_t gate_y;
		char map_name[hb::shared::limits::MapNameLen];
	};

	struct HB_PACKED PacketNotifyQuestCounter {
		PacketHeader header;
		int32_t current_count;
		uint8_t padding[16];
	};

	struct HB_PACKED PacketNotifyHeldenianCount {
		PacketHeader header;
		int16_t aresden_tower_left;
		int16_t elvine_tower_left;
		int16_t aresden_flags;
		int16_t elvine_flags;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifySpawnEvent {
		PacketHeader header;
		uint8_t monster_id;
		int16_t x;
		int16_t y;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyChangePlayMode {
		PacketHeader header;
		char location[hb::shared::limits::MapNameLen];
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyCurDurability {
		PacketHeader header;
		int32_t item_index;
		int32_t cur_durability;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyLevelUpPoints {
		PacketHeader header;
		uint16_t lu_point;
	};

	struct HB_PACKED PacketNotifyItemUpgradeFail {
		PacketHeader header;
		int16_t reason;
	};

	struct HB_PACKED PacketNotifyGizonItemUpgradeLeft {
		PacketHeader header;
		int16_t left;
		int32_t reason;
	};

	struct HB_PACKED PacketNotifyGizonItemChange {
		PacketHeader header;
		int16_t item_index;
		uint8_t item_type;
		int16_t cur_durability;
		uint8_t item_color;
		uint8_t spec_value2;
		uint8_t custom_made;
		uint8_t prefix_type;
		uint8_t prefix_value;
		uint8_t secondary_type;
		uint8_t secondary_value;
		uint8_t enchant_bonus;
		int16_t item_id;
	};

	struct HB_PACKED PacketNotifyConstructionPoint {
		PacketHeader header;
		int16_t construction_point;
		int16_t war_contribution;
		int16_t notify_type;
	};

	struct HB_PACKED PacketNotifyMeteorStrikeComing {
		PacketHeader header;
		int16_t phase;
	};

	struct HB_PACKED PacketNotifyCannotConstruct {
		PacketHeader header;
		int16_t reason;
	};

	namespace special_ability_status
	{
		enum type : std::int16_t
		{
			activated = 1,
			equipped = 2,
			expired = 3,
			released = 4,
			angel = 5,
			ready = 6
		};
	}

	/// <summary>Ability state followed by the primary and detail localization keys.</summary>
	struct HB_PACKED PacketNotifySpecialAbilityStatus
	{
		PacketHeader header;
		std::int16_t status_type;
		std::int16_t ability_type;
		std::int16_t seconds_left;
		std::int16_t display_amount;
		std::uint8_t primary_key_size;
		std::uint8_t detail_key_size;
	};
	static_assert(sizeof(PacketNotifySpecialAbilityStatus) == 16);

	struct HB_PACKED PacketNotifyDamageMove {
		PacketHeader header;
		uint8_t dir;
		int32_t amount;
		uint8_t weapon;
	};

	struct HB_PACKED PacketNotifyQueryJoinParty {
		PacketHeader header;
		char name[1];
	};

	struct HB_PACKED PacketNotifySuperAttackLeft {
		PacketHeader header;
		int16_t left;
	};

	struct HB_PACKED PacketNotifySafeAttackMode {
		PacketHeader header;
		uint8_t enabled;
	};

	struct HB_PACKED PacketNotifyBuildItemResult {
		PacketHeader header;
		int16_t item_id;
		int16_t item_count;
	};

	struct HB_PACKED PacketNotifyItemPosList {
		PacketHeader header;
		int16_t positions[kMaxItems * 2];
	};

	struct HB_PACKED PacketNotifyEnemyKills {
		PacketHeader header;
		int32_t count;
	};

	struct HB_PACKED PacketNotifyRewardGold {
		PacketHeader header;
		uint32_t gold;
	};

	struct HB_PACKED PacketNotifyFishCanceled {
		PacketHeader header;
		uint16_t reason;
	};

	struct HB_PACKED PacketNotifyNotEnoughGold {
		PacketHeader header;
		int8_t item_index;
	};

	struct HB_PACKED PacketNotifyPlayerNotOnGame {
		PacketHeader header;
		char name[hb::shared::limits::CharNameLen];
		char filler[10];
		uint8_t padding;
	};

	struct HB_PACKED PacketNotifyWhisperMode {
		PacketHeader header;
		char name[hb::shared::limits::CharNameLen];
	};

	struct HB_PACKED PacketNotifyServerChange {
		PacketHeader header;
		char map_name[hb::shared::limits::MapNameLen];
		char log_server_addr[15];
		int32_t log_server_port;
	};

	/// <summary>What a PacketNotifySetItemCount answers, in its notify field.</summary>
	/// <tags>item count, use, refusal</tags>
	namespace item_count_reply
	{
		enum type : uint8_t
		{
			none = 0,        // a plain count change
			released = 1,    // the request for this item is settled: the client unlocks it
			use_refused = 2, // its use would do nothing and it stays (d-131): the client also frees its item use
		};
	}

	struct HB_PACKED PacketNotifySetItemCount {
		PacketHeader header;
		uint16_t item_index;
		uint64_t count;
		uint8_t notify;
	};

	struct HB_PACKED PacketNotifyShowMap {
		PacketHeader header;
		uint16_t map_id;
		uint16_t map_type;
	};

	struct HB_PACKED PacketNotifyMagicEffect {
		PacketHeader header;
		uint16_t magic_type;
		uint32_t effect;
		uint32_t owner;
	};

	/// <summary>Updates spell mastery after successful study.</summary>
	struct HB_PACKED PacketNotifyMagicStudySuccess
	{
		PacketHeader header;
		std::uint8_t magic_id;
	};
	static_assert(sizeof(PacketNotifyMagicStudySuccess) == sizeof(PacketHeader) + 1);

	struct HB_PACKED PacketNotifyMagicStudyFail {
		PacketHeader header;
		uint8_t result;
		uint8_t magic_id;
		char magic_name[30];
		int32_t cost;
		int32_t req_int;
	};

	struct HB_PACKED PacketNotifyQuestContents {
		PacketHeader header;
		int16_t who;
		int16_t quest_type;
		int16_t contribution;
		int16_t target_config_id;
		int16_t target_count;
		int16_t x;
		int16_t y;
		int16_t range;
		int16_t is_completed;
		char target_name[hb::shared::limits::NpcNameLen];
		uint8_t padding[2];
	};

	namespace notice_wire
	{
		constexpr std::size_t max_packet_size = 4096;
		constexpr std::size_t max_key_size = 96;
		constexpr std::size_t max_arguments = 16;
		constexpr std::size_t max_name_size = 40;
		constexpr std::size_t max_text_size = 1024;
		constexpr std::uint8_t counted = 1;
		constexpr std::string_view count_name = "count";
		constexpr std::string_view identifier_characters = "abcdefghijklmnopqrstuvwxyz0123456789_";

		enum class value_type : std::uint8_t
		{
			text = 0,
			integer = 1,
			unsigned_integer = 2,
			item_name = 3,
			localized_name_key = 4,
		};

		/// <summary>Checks the dotted snake_case syntax of a server localization key.</summary>
		constexpr bool valid_key(std::string_view key)
		{
			if (key.empty() || key.size() > max_key_size || key.find('.') == std::string_view::npos) return false;

			while (!key.empty())
			{
				const std::size_t dot = key.find('.');
				const std::string_view part = key.substr(0, dot);
				if (part.empty() || part.find_first_not_of(identifier_characters) != std::string_view::npos) return false;
				if (dot == std::string_view::npos) return true;
				key.remove_prefix(dot + 1);
			}
			return false;
		}

		/// <summary>Checks that a bounded server localization key identifies a display name.</summary>
		constexpr bool valid_localized_name_key(std::string_view key)
		{
			return key.ends_with(".name") && valid_key(key);
		}

		/// <summary>Checks the snake_case name of a template placeholder.</summary>
		constexpr bool valid_name(std::string_view name)
		{
			return !name.empty() && name.size() <= max_name_size
				&& name.find_first_not_of(identifier_characters) == std::string_view::npos;
		}
	}

	/// <summary>Notify::NoticeMsg, followed by key_size bytes and argument_count argument records.</summary>
	/// <remarks>A counted notice carries one integer argument named count and resolves the key's plural variant.</remarks>
	struct HB_PACKED PacketNotifyNoticeMsg
	{
		PacketHeader header;
		std::uint16_t key_size;
		std::uint8_t argument_count;
		std::uint8_t flags;
	};
	static_assert(sizeof(PacketNotifyNoticeMsg) == sizeof(PacketHeader) + 4);

	/// <summary>One notice argument, followed by name_size bytes of name and value_size bytes of value.</summary>
	/// <remarks>Text and localized display-name keys are length-delimited. Integers use 64 bits.</remarks>
	struct HB_PACKED PacketNoticeArgument
	{
		std::uint8_t name_size;
		notice_wire::value_type type;
		std::uint16_t value_size;
	};
	static_assert(sizeof(PacketNoticeArgument) == 4);

	/// <summary>The fields needed to format an item name from the recipient's item cache.</summary>
	struct HB_PACKED PacketNoticeItemName
	{
		std::int16_t item_id;
		std::uint64_t count;
		std::uint8_t custom_made;
		std::uint8_t prefix_type;
		std::uint8_t enchant_bonus;
	};
	static_assert(sizeof(PacketNoticeItemName) == 13);

	struct HB_PACKED PacketNotifyTimeChange {
		PacketHeader header;
		uint8_t sprite_alpha;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyHP {
		PacketHeader header;
		uint32_t hp;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyMP {
		PacketHeader header;
		uint32_t mp;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifySP {
		PacketHeader header;
		uint32_t sp;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyExp {
		PacketHeader header;
		uint32_t exp;
		int32_t rating;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyHunger {
		PacketHeader header;
		uint8_t hunger;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyItemColorChange {
		PacketHeader header;
		int16_t item_index;
		int16_t item_color;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyItemDepletedEraseItem {
		PacketHeader header;
		uint16_t item_index;
		uint16_t use_result;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyItemRepaired {
		PacketHeader header;
		uint32_t item_id;
		uint32_t life;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifySkill {
		PacketHeader header;
		uint16_t skill_index;
		uint16_t skill_value;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifySkillTrainSuccess {
		PacketHeader header;
		uint8_t skill_num;
		uint8_t skill_level;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifySkillUsingEnd {
		PacketHeader header;
		uint16_t result;
		uint8_t padding[2];
	};

	/// <summary>QuestReward: the quest's outcome, which the client shows as the prize and contribution lines.</summary>
	/// <tags>quest, reward, contribution</tags>
	/// <remarks>item_id is set only for quest_reward_kind::item; the client names it from its item config. contribution_change is the server's own gain, not a client diff.</remarks>
	struct HB_PACKED PacketNotifyQuestPrize {
		PacketHeader header;
		uint8_t who;
		uint8_t is_given;
		uint8_t reward_kind;
		int16_t item_id;
		int32_t amount;
		int32_t contribution;
		int32_t contribution_change;
	};

	struct HB_PACKED PacketNotifyRepairAllPricesHeader {
		PacketHeader header;
		int16_t total;
	};

	struct HB_PACKED PacketNotifyRepairAllPricesEntry {
		uint8_t index;
		int16_t price;
	};

	struct HB_PACKED PacketNotifyEnemyKillReward {
		PacketHeader header;
		uint32_t exp;
		uint32_t kill_count;
		char killer_name[hb::shared::limits::CharNameLen];
		int16_t war_contribution;
		std::uint8_t caption_key_sizes[4];
	};
	static_assert(sizeof(PacketNotifyEnemyKillReward) == 31);

	struct HB_PACKED PacketNotifyPKcaptured {
		PacketHeader header;
		uint16_t pk_count;
		uint16_t victim_pk_count;
		char victim_name[hb::shared::limits::CharNameLen];
		uint32_t reward_gold;
		uint32_t exp;
		std::uint8_t caption_key_sizes[3];
	};
	static_assert(sizeof(PacketNotifyPKcaptured) == 32);

	struct HB_PACKED PacketNotifyPKpenalty {
		PacketHeader header;
		uint32_t exp;
		uint32_t str;
		uint32_t vit;
		uint32_t dex;
		uint32_t intel;
		uint32_t mag;
		uint32_t chr;
		uint32_t pk_count;
		std::uint8_t caption_key_sizes[2];
	};
	static_assert(sizeof(PacketNotifyPKpenalty) == 40);

	/// <summary>Death notification with an opaque player name or an NPC localization key.</summary>
	/// <remarks>A nonzero NPC key length selects the key. Only a named attacker has an appended caption key.</remarks>
	struct HB_PACKED PacketNotifyKilled
	{
		PacketHeader header;
		char player_name[hb::shared::limits::CharNameLen];
		std::uint8_t npc_name_key_size;
		char npc_name_key[notice_wire::max_key_size];
		std::uint8_t caption_key_size;
	};

	struct HB_PACKED PacketNotifyForceDisconn {
		PacketHeader header;
		uint16_t seconds;
	};

	struct HB_PACKED PacketNotifySimpleShort {
		PacketHeader header;
		int16_t value;
	};

	struct HB_PACKED PacketNotifySimpleInt {
		PacketHeader header;
		int32_t value;
	};

	struct HB_PACKED PacketNotifyEmpty {
		PacketHeader header;
	};

	struct HB_PACKED PacketNotifyNpcTalk {
		PacketHeader header;
		int16_t type;
		int16_t response;
		int16_t amount;
		int16_t contribution;
		int16_t target_config_id;
		int16_t target_count;
		int16_t x;
		int16_t y;
		int16_t range;
		char target_name[hb::shared::limits::NpcNameLen];
		char text_key[64];
	};
	static_assert(sizeof(PacketNotifyNpcTalk) == 109);

	struct HB_PACKED PacketNotifyMapStatusEntry {
		uint8_t type;
		int16_t x;
		int16_t y;
		uint8_t side;
	};

	struct HB_PACKED PacketNotifyWhetherChange {
		PacketHeader header;
		uint8_t status;
	};

	struct HB_PACKED PacketNotifyFishChance {
		PacketHeader header;
		uint16_t chance;
	};

	/// <summary>Previews the fishable item, including its made-with bonus and half-price value.</summary>
	struct HB_PACKED PacketNotifyEventFishMode
	{
		PacketHeader header;
		std::uint16_t price;
		std::int16_t item_id;
		std::uint8_t made_plus;
	};

	struct HB_PACKED PacketNotifyDownSkillIndexSet {
		PacketHeader header;
		uint16_t skill_index;
	};

	struct HB_PACKED PacketNotifyAdminInfo {
		PacketHeader header;
		int32_t v1;
		int32_t v2;
		int32_t v3;
		int32_t v4;
		int32_t v5;
		int32_t v6;
		int32_t v7;
		int32_t v8;
	};

	struct HB_PACKED PacketNotifyDropItemFinCountChanged {
		PacketHeader header;
		uint16_t item_index;
		int32_t amount;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyDropItemFinEraseItem {
		PacketHeader header;
		uint16_t item_index;
		int32_t amount;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyGiveItemFinCountChanged {
		PacketHeader header;
		uint16_t item_index;
		int32_t amount;
		char name[hb::shared::limits::ItemNameLen];
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyGiveItemFinEraseItem {
		PacketHeader header;
		uint16_t item_index;
		int32_t amount;
		char name[hb::shared::limits::ItemNameLen];
		uint8_t padding[2];
	};

	/// <summary>One item's instance data, the part the client cannot take from its item config.</summary>
	/// <tags>item, instance, attributes</tags>
	/// <remarks>Field names match item_instance_data and CItem::copy_attributes_to / load_attributes_from. Name, type, equip position, limits, weight and max durability come from the config by item_id.</remarks>
	struct HB_PACKED PacketItemInstance {
		int16_t item_id;
		uint64_t count;
		uint16_t cur_durability;
		uint8_t item_color;
		int16_t special_effect_value1;
		int16_t special_effect_value2;
		uint8_t custom_made;
		uint8_t prefix_type;
		uint8_t prefix_value;
		uint8_t secondary_type;
		uint8_t secondary_value;
		uint8_t enchant_bonus;
	};

	/// <summary>ItemObtained: one item added to the bag.</summary>
	/// <tags>item, obtained, inventory</tags>
	struct HB_PACKED PacketNotifyItemGained {
		PacketHeader header;
		uint8_t is_new;
		uint8_t is_equipped;
		PacketItemInstance item;
	};

	/// <summary>ItemObtainedBulk: item_count separate copies of item (item.count is each copy's own count).</summary>
	/// <tags>item, obtained, inventory, bulk</tags>
	struct HB_PACKED PacketNotifyItemsGained {
		PacketHeader header;
		uint16_t item_count;
		PacketItemInstance item;
	};

	/// <summary>ItemPurchased: the bought item and what it cost.</summary>
	/// <tags>item, shop, purchase</tags>
	struct HB_PACKED PacketNotifyItemBought {
		PacketHeader header;
		uint8_t is_new;
		PacketItemInstance item;
		uint32_t cost;
	};

	/// <summary>ItemToBank: an item stored in the bank (is_new 0 = refresh a slot).</summary>
	/// <tags>item, bank, warehouse</tags>
	/// <remarks>bank_index is 16-bit: MaxBankItems is 2000.</remarks>
	struct HB_PACKED PacketNotifyItemBanked {
		PacketHeader header;
		uint16_t bank_index;
		uint8_t is_new;
		PacketItemInstance item;
	};

	/// <summary>OpenExchangeWindow and set_exchange_item: one item offered in a trade, on side mine or theirs.</summary>
	/// <tags>exchange, trade, item</tags>
	/// <remarks>item_index is the sender's own inventory slot for side mine, 0xFF for theirs. The client derives max durability and the "performance" value (special_effect_value2 + 100) itself. Both peers receive the same offer_revision.</remarks>
	struct HB_PACKED PacketNotifyExchangeOffer {
		PacketHeader header;
		uint8_t side;                    // exchange_side
		uint8_t item_index;
		int32_t amount;
		char owner_name[hb::shared::limits::CharNameLen];
		PacketItemInstance item;
		uint32_t offer_revision;
	};

	/// <summary>SellItemPrice: the sell-price quote.</summary>
	/// <tags>shop, sell, quote</tags>
	struct HB_PACKED PacketNotifySellQuote {
		PacketHeader header;
		uint8_t item_index;
		uint16_t cur_durability;
		uint32_t price;
		uint32_t amount;
	};

	/// <summary>RepairItemPrice: the repair-price quote.</summary>
	/// <tags>shop, repair, quote</tags>
	struct HB_PACKED PacketNotifyRepairQuote {
		PacketHeader header;
		uint8_t item_index;
		uint16_t cur_durability;
		uint32_t price;
	};

	/// <summary>CannotSellItem, CannotRepairItem: the refused slot and why; the client names the item from its own copy.</summary>
	/// <tags>shop, sell, repair, refused</tags>
	struct HB_PACKED PacketNotifyItemRefused {
		PacketHeader header;
		uint16_t item_index;
		uint16_t reason;
	};

	/// <summary>CannotGiveItem: the slot that could not be given and the intended recipient's name.</summary>
	/// <tags>item, give, refused</tags>
	struct HB_PACKED PacketNotifyGiveRefused {
		PacketHeader header;
		uint16_t item_index;
		char name[hb::shared::limits::ItemNameLen];
	};

	/// <summary>ItemDurabilityEnd, ItemReleased: the inventory slot concerned.</summary>
	/// <tags>item, durability, release, equipment</tags>
	struct HB_PACKED PacketNotifyItemSlot {
		PacketHeader header;
		uint16_t item_index;
	};

	/// <summary>ItemAttributeChange: an item's new attributes and, for an upgrade, its outcome.</summary>
	/// <tags>item, attributes, upgrade, enchant</tags>
	struct HB_PACKED PacketNotifyItemAttributes {
		PacketHeader header;
		int16_t item_index;
		uint8_t upgrade_result;          // item_upgrade_result
		uint8_t custom_made;
		uint8_t prefix_type;
		uint8_t prefix_value;
		uint8_t secondary_type;
		uint8_t secondary_value;
		uint8_t enchant_bonus;
		int16_t special_effect_value1;
		int16_t special_effect_value2;
	};

	/// <summary>ForceStatRefresh, SettingSuccess, StateChangeSuccess, LevelUp: the server's stats, level-up points and majestic points.</summary>
	/// <tags>stats, level up, majestic points</tags>
	/// <remarks>The client takes these values as they are; it applies no pending deltas of its own.</remarks>
	struct HB_PACKED PacketNotifyStatSnapshot {
		PacketHeader header;
		int32_t level;
		int32_t str;
		int32_t vit;
		int32_t dex;
		int32_t intel;
		int32_t mag;
		int32_t chr;
		uint8_t attack_delay;
		uint16_t levelup_points;
		int32_t majestic_points;
	};

	/// <summary>ForceMasteryRefresh, and after a StateChangeSuccess: the magic and skill mastery.</summary>
	/// <tags>mastery, magic, skill</tags>
	struct HB_PACKED PacketNotifyMasterySnapshot {
		PacketHeader header;
		uint8_t magic_mastery[kMaxMagicType];
		uint8_t skill_mastery[kMaxSkillType];
	};

	/// <summary>TeleportRejected: the teleport auth was refused, and why.</summary>
	/// <tags>teleport, rejected, recall</tags>
	struct HB_PACKED PacketNotifyTeleportRejected {
		PacketHeader header;
		uint8_t reason;                  // teleport_reject_reason
	};

	/// <summary>Party: create_result, disbanded, already_in_party, cleared, with the event's sub-result.</summary>
	/// <tags>party</tags>
	struct HB_PACKED PacketNotifyPartyResult {
		PacketHeader header;
		uint8_t event;                   // party_event
		uint8_t result;
	};

	/// <summary>PartyMember: member_joined or member_left, with the member's name.</summary>
	/// <tags>party, member</tags>
	struct HB_PACKED PacketNotifyPartyMember {
		PacketHeader header;
		uint8_t event;                   // party_event
		uint8_t result;
		char name[hb::shared::limits::CharNameLen];
	};

	/// <summary>PartyMembers: count names of CharNameLen bytes follow (0 resets the list).</summary>
	/// <tags>party, member list</tags>
	struct HB_PACKED PacketNotifyPartyMembers {
		PacketHeader header;
		uint8_t count;
	};

	/// <summary>The flags of a whole OnlineList page (PacketNotifyOnlineList::flags).</summary>
	/// <tags>online list, flags</tags>
	namespace online_list_flag
	{
		enum : uint8_t
		{
			detail = 0x01,      // the entries are PacketOnlineListDetailEntry (a GM in GM mode asked), else PacketOnlineListEntry
			first_page = 0x02,  // the list starts over with this page
			last_page = 0x04,   // the list is complete: the client opens the dialog
			refresh = 0x08      // pushed by the server (the viewer's GM mode or admin invisibility changed): updates the list, never opens it
		};
	}

	/// <summary>The flags of one OnlineList entry (PacketOnlineListEntry::flags).</summary>
	/// <tags>online list, game master, flags</tags>
	namespace online_entry_flag
	{
		enum : uint8_t
		{
			gm_tag = 0x01,           // a GM in GM mode, not admin-invisible: the GM tag is drawn before the name
			admin_invisible = 0x02   // an admin-invisible GM; only a GM viewer (GameMaster or above) is ever sent one
		};
	}

	/// <summary>Entries one OnlineList page carries at most; a longer list goes as several pages.</summary>
	/// <tags>online list, paging</tags>
	constexpr std::size_t online_list_page_entries = 400;

	/// <summary>OnlineList: one page of the /online list, sent to the caller only. count entries follow, each a
	/// PacketOnlineListDetailEntry when flags has online_list_flag::detail, else a PacketOnlineListEntry.</summary>
	/// <tags>online list, notify, paging</tags>
	/// <remarks>The server decides the detail and who is listed (an admin-invisible GM only for a GameMaster or above; the detail only for one in GM mode).</remarks>
	struct HB_PACKED PacketNotifyOnlineList {
		PacketHeader header;
		uint16_t count;
		uint8_t flags;                   // online_list_flag
		uint32_t refresh_ms;             // the server's /online cooldown: the open list re-requests itself no sooner
	};

	/// <summary>One player of the /online list: the name, the side (0 Traveller, 1 Aresden, 2 Elvine) and online_entry_flag bits.</summary>
	/// <tags>online list, entry</tags>
	struct HB_PACKED PacketOnlineListEntry {
		char name[hb::shared::limits::CharNameLen];
		uint8_t side;
		uint8_t flags;                   // online_entry_flag
	};

	/// <summary>What happened to the player of an OnlineListDelta (PacketNotifyOnlineListDelta::op).</summary>
	/// <tags>online list, delta</tags>
	namespace online_delta_op
	{
		enum : uint8_t
		{
			joined = 1,   // now listed for this viewer: logged in, or an admin-invisible GM became visible to a player
			left = 2,     // no longer listed for this viewer: logged out, or a GM went admin-invisible to a player
			changed = 3   // still listed: the side or the GM flags changed
		};
	}

	/// <summary>OnlineListDelta: one change to the open /online list between snapshots, sent to a subscribed viewer only,
	/// under the snapshot's visibility rules for that viewer. Carries no GM detail; the next snapshot brings it.</summary>
	/// <tags>online list, delta, notify</tags>
	struct HB_PACKED PacketNotifyOnlineListDelta {
		PacketHeader header;
		uint8_t op;                      // online_delta_op
		PacketOnlineListEntry entry;
	};

	/// <summary>SpectateBegin: the GM now watches this player (HH-0679), sent before the player's snapshot on every start
	/// and switch. position (1-based) and count place it among the players the GM can cycle through.</summary>
	/// <tags>spectate, game master, notify</tags>
	struct HB_PACKED PacketNotifySpectateBegin {
		PacketHeader header;
		char name[hb::shared::limits::CharNameLen];
		uint8_t side;                    // 0 Traveller, 1 Aresden, 2 Elvine
		int16_t object_id;               // the watched player's object id, the snapshot's player_object_id
		uint16_t position;
		uint16_t count;
	};

	/// <summary>Why a spectate ended or a /spectate was refused (PacketNotifySpectateEnd::reason).</summary>
	/// <tags>spectate, notify</tags>
	namespace spectate_end_reason
	{
		enum : uint8_t
		{
			left = 0,           // the GM left (/spectate leave, the bar's leave button)
			no_players = 1,     // nobody else to watch, or the watched player left with nobody to move on to
			gm_mode_off = 2,    // the GM is no longer a GM in GM mode
			teleported = 3,     // the GM's own body was teleported (/goto)
			not_found = 4,      // refused: no such player online
			usage = 5,          // refused: /spectate [name] | next | prev | leave
			cannot_watch = 6,   // refused: the GM itself, a GM who is spectating, or a player not visible to the GM
			invis_refused = 7   // refused: a start turns on admin invisibility, and the GM may not use /invis (d-180)
		};
	}

	/// <summary>SpectateEnd: ends is 1 when the GM's spectate (if any) is over and its own snapshot follows; 0 when only a
	/// /spectate command was refused and any spectate goes on.</summary>
	/// <tags>spectate, notify</tags>
	struct HB_PACKED PacketNotifySpectateEnd {
		PacketHeader header;
		uint8_t reason;                  // spectate_end_reason
		uint8_t ends;
	};

	/// <summary>One player of the /online list with the GM detail: position, vitals (current and max), level and stats.</summary>
	/// <tags>online list, entry, game master</tags>
	struct HB_PACKED PacketOnlineListDetailEntry {
		PacketOnlineListEntry entry;
		char map_name[hb::shared::limits::MapNameLen];
		int16_t x;
		int16_t y;
		int32_t hp;
		int32_t mp;
		int32_t sp;
		int32_t max_hp;
		int32_t max_mp;
		int32_t max_sp;
		int16_t level;
		int16_t str;
		int16_t intel;
		int16_t vit;
		int16_t dex;
		int16_t mag;
		int16_t charisma;
	};

	/// <summary>Crusade: the crusade state (begin, duty change, end).</summary>
	/// <tags>crusade, duty</tags>
	struct HB_PACKED PacketNotifyCrusadeState {
		PacketHeader header;
		uint8_t active;
		uint8_t duty;
	};

	/// <summary>CrusadeResult: the war ended; winner_side 0 = none, else the side.</summary>
	/// <tags>crusade, result, winner</tags>
	struct HB_PACKED PacketNotifyCrusadeResult {
		PacketHeader header;
		uint8_t winner_side;
	};

	/// <summary>CrusadeContribution: the personal contribution result screen.</summary>
	/// <tags>crusade, contribution</tags>
	/// <remarks>Zero means the crusade played in has finished, with no reward. Only a positive contribution has an appended caption key.</remarks>
	struct HB_PACKED PacketNotifyCrusadeContribution {
		PacketHeader header;
		int32_t contribution;
		std::uint8_t caption_key_size;
	};

	/// <summary>grand_magic_result: the meteor or grand-magic report; structure_hp holds the first four strike points.</summary>
	/// <tags>crusade, meteor, grand magic</tags>
	struct HB_PACKED PacketNotifyGrandMagicReport {
		PacketHeader header;
		char map_name[hb::shared::limits::MapNameLen];
		uint16_t crashed_structures;
		uint16_t structure_damage;
		uint16_t casualties;
		uint16_t active_structures;
		uint8_t strike_point_count;      // how many of structure_hp are set (0-4)
		uint16_t structure_hp[4];
	};

	/// <summary>MapStatusNext: one page of the crusade structure map; count PacketNotifyMapStatusEntry follow.</summary>
	/// <tags>crusade, map status, structures</tags>
	struct HB_PACKED PacketNotifyCrusadeMapPage {
		PacketHeader header;
		char map_name[hb::shared::limits::MapNameLen];
		int16_t first_index;
		uint8_t count;
		uint8_t is_last;
	};

	/// <summary>EnergySphereGoalIn: a sphere reached a goal; contribution is the carrier's resulting contribution.</summary>
	/// <tags>energy sphere, crusade, contribution</tags>
	struct HB_PACKED PacketNotifyEnergySphereGoal {
		PacketHeader header;
		int16_t result;
		int16_t side;
		int16_t goal;
		char name[hb::shared::limits::NpcNameLen];
		int32_t contribution;
	};

#ifdef TESTER_ONLY
	/// <summary>Identifies an item and its tester creation category.</summary>
	struct HB_PACKED TesterItemSearchEntry
	{
		std::int16_t item_id;
		std::int16_t effect_type;
	};

	struct HB_PACKED PacketNotifyTesterItemSearchResult {
		PacketHeader header;
		int16_t count;
		TesterItemSearchEntry entries[50];
	};

	static_assert(sizeof(TesterItemSearchEntry) == 4, "TesterItemSearchEntry wire size changed");
	static_assert(sizeof(PacketNotifyTesterItemSearchResult) == 208, "PacketNotifyTesterItemSearchResult wire size changed");

	struct HB_PACKED TesterMapEntry {
		char name[11];
	};

	struct HB_PACKED PacketNotifyTesterMapListResult {
		PacketHeader header;
		int16_t count;
		TesterMapEntry entries[100];
	};
#endif // TESTER_ONLY
	HB_PACK_END

	// The notify wire sizes: a change here is a protocol change.
	static_assert(sizeof(PacketItemInstance) == 23, "PacketItemInstance wire size changed");
	static_assert(sizeof(PacketNotifyItemGained) == 31, "PacketNotifyItemGained wire size changed");
	static_assert(sizeof(PacketNotifyItemsGained) == 31, "PacketNotifyItemsGained wire size changed");
	static_assert(sizeof(PacketNotifyItemBought) == 34, "PacketNotifyItemBought wire size changed");
	static_assert(sizeof(PacketNotifyItemBanked) == 32, "PacketNotifyItemBanked wire size changed");
	static_assert(sizeof(PacketNotifyExchangeOffer) == 50, "PacketNotifyExchangeOffer wire size changed");
	static_assert(sizeof(PacketNotifySellQuote) == 17, "PacketNotifySellQuote wire size changed");
	static_assert(sizeof(PacketNotifyRepairQuote) == 13, "PacketNotifyRepairQuote wire size changed");
	static_assert(sizeof(PacketNotifyItemRefused) == 10, "PacketNotifyItemRefused wire size changed");
	static_assert(sizeof(PacketNotifyGiveRefused) == 50, "PacketNotifyGiveRefused wire size changed");
	static_assert(sizeof(PacketNotifyItemSlot) == 8, "PacketNotifyItemSlot wire size changed");
	static_assert(sizeof(PacketNotifyItemAttributes) == 19, "PacketNotifyItemAttributes wire size changed");
	static_assert(sizeof(PacketNotifyKilled) == 115, "PacketNotifyKilled wire size changed");
	static_assert(sizeof(PacketNotifyEventFishMode) == 11, "PacketNotifyEventFishMode wire size changed");
	static_assert(sizeof(PacketNotifyGizonItemChange) == 21, "PacketNotifyGizonItemChange wire size changed");
	static_assert(sizeof(PacketNotifyStatSnapshot) == 41, "PacketNotifyStatSnapshot wire size changed");
	static_assert(sizeof(PacketNotifyMasterySnapshot) == 166, "PacketNotifyMasterySnapshot wire size changed");
	static_assert(sizeof(PacketNotifyTeleportRejected) == 7, "PacketNotifyTeleportRejected wire size changed");
	static_assert(sizeof(PacketNotifyPartyResult) == 8, "PacketNotifyPartyResult wire size changed");
	static_assert(sizeof(PacketNotifyPartyMember) == 19, "PacketNotifyPartyMember wire size changed");
	static_assert(sizeof(PacketNotifyPartyMembers) == 7, "PacketNotifyPartyMembers wire size changed");
	static_assert(sizeof(PacketNotifyOnlineList) == 13,"PacketNotifyOnlineList wire size changed");
	static_assert(sizeof(PacketOnlineListEntry) == 13, "PacketOnlineListEntry wire size changed");
	static_assert(sizeof(PacketNotifyOnlineListDelta) == 20, "PacketNotifyOnlineListDelta wire size changed");
	static_assert(sizeof(PacketOnlineListDetailEntry) == 66,"PacketOnlineListDetailEntry wire size changed");
	static_assert(sizeof(PacketNotifySpectateBegin) == 24, "PacketNotifySpectateBegin wire size changed");
	static_assert(sizeof(PacketNotifySpectateEnd) == 8, "PacketNotifySpectateEnd wire size changed");
	static_assert(sizeof(PacketNotifyOnlineList) + online_list_page_entries * sizeof(PacketOnlineListDetailEntry)
		<= static_cast<std::size_t>(hb::shared::limits::MsgBufferSize), "an OnlineList page must fit one message");
	static_assert(sizeof(PacketNotifyCrusadeState) == 8, "PacketNotifyCrusadeState wire size changed");
	static_assert(sizeof(PacketNotifyCrusadeResult) == 7, "PacketNotifyCrusadeResult wire size changed");
	static_assert(sizeof(PacketNotifyCrusadeContribution) == 11, "PacketNotifyCrusadeContribution wire size changed");
	static_assert(sizeof(PacketNotifyGrandMagicReport) == 34, "PacketNotifyGrandMagicReport wire size changed");
	static_assert(sizeof(PacketNotifyCrusadeMapPage) == 21, "PacketNotifyCrusadeMapPage wire size changed");
	static_assert(sizeof(PacketNotifyEnergySphereGoal) == 37, "PacketNotifyEnergySphereGoal wire size changed");
	static_assert(sizeof(PacketNotifyQuestPrize) == 23, "PacketNotifyQuestPrize wire size changed");
}
}
