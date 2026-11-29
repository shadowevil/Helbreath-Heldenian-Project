#pragma once

#include "packet_headers.h"
#include "build_flags.h"
#include "net_constants.h"

#include <cstddef>
#include <cstdint>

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

	struct HB_PACKED PacketNotifyAbaddonKilled {
		PacketHeader header;
		char killer_name[hb::shared::limits::CharNameLen];
		uint8_t padding[10];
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

	struct HB_PACKED PacketNotifyForceRecallTime {
		PacketHeader header;
		uint16_t seconds_left;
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

	struct HB_PACKED PacketNotifyItemAttributeChange {
		PacketHeader header;
		int16_t item_index;
		uint8_t custom_made;
		uint8_t prefix_type;
		uint8_t prefix_value;
		uint8_t secondary_type;
		uint8_t secondary_value;
		uint8_t enchant_bonus;
		uint32_t spec_value1;
		uint32_t spec_value2;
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
		char item_name[hb::shared::limits::ItemNameLen];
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

	struct HB_PACKED PacketNotifyLockedMap {
		PacketHeader header;
		int16_t seconds_left;
		char map_name[hb::shared::limits::MapNameLen];
	};

	struct HB_PACKED PacketNotifyCannotConstruct {
		PacketHeader header;
		int16_t reason;
	};

	struct HB_PACKED PacketNotifySpecialAbilityStatus {
		PacketHeader header;
		int16_t status_type;
		int16_t ability_type;
		int16_t seconds_left;
	};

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

	struct HB_PACKED PacketNotifyEnergySphereCreated {
		PacketHeader header;
		int16_t x;
		int16_t y;
	};

	struct HB_PACKED PacketNotifyEnergySphereGoalIn {
		PacketHeader header;
		int16_t result;
		int16_t side;
		int16_t goal;
		char name[hb::shared::limits::NpcNameLen];
	};

	struct HB_PACKED PacketNotifySuperAttackLeft {
		PacketHeader header;
		int16_t left;
	};

	struct HB_PACKED PacketNotifySafeAttackMode {
		PacketHeader header;
		uint8_t enabled;
	};

	struct HB_PACKED PacketNotifyCrusade {
		PacketHeader header;
		int32_t crusade_mode;
		int32_t crusade_duty;
		int32_t v3;
		int32_t v4;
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

	struct HB_PACKED PacketNotifyServerShutdown {
		PacketHeader header;
		uint8_t mode;
		uint16_t seconds;
		char message[128];
	};

	struct HB_PACKED PacketNotifyFishCanceled {
		PacketHeader header;
		uint16_t reason;
	};

	struct HB_PACKED PacketNotifyNotEnoughGold {
		PacketHeader header;
		int8_t item_index;
	};

	struct HB_PACKED PacketNotifyStateChangeSuccess {
		PacketHeader header;
		uint8_t magic_mastery[kMaxMagicType];
		uint8_t skill_mastery[kMaxSkillType];
	};

	struct HB_PACKED PacketNotifyPartyBasic {
		PacketHeader header;
		int16_t type;
		int16_t v2;
		int16_t v3;
		int16_t v4;
	};

	struct HB_PACKED PacketNotifyPartyName {
		PacketHeader header;
		int16_t type;
		int16_t v2;
		int16_t v3;
		char name[hb::shared::limits::CharNameLen];
	};

	struct HB_PACKED PacketNotifyPartyList {
		PacketHeader header;
		int16_t type;
		int16_t v2;
		int16_t count;
		char names[1];
	};

	struct HB_PACKED PacketNotifyGrandMagicResult {
		PacketHeader header;
		uint16_t crashed_structures;
		uint16_t structure_damage;
		uint16_t casualities;
		char map_name[hb::shared::limits::MapNameLen];
		uint16_t active_structure;
		uint16_t value_count;
		uint16_t values[1];
	};

	struct HB_PACKED PacketNotifyGrandMagicResultHeader {
		PacketHeader header;
		uint16_t crashed_structures;
		uint16_t structure_damage;
		uint16_t casualities;
		char map_name[hb::shared::limits::MapNameLen];
		uint16_t active_structure;
		uint16_t value_count;
	};

	struct HB_PACKED PacketNotifyItemObtained {
		PacketHeader header;
		uint8_t is_new;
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
		uint16_t max_durability;

	};

	struct HB_PACKED PacketNotifyItemPurchased {
		PacketHeader header;
		uint8_t is_new;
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
		uint16_t cost;
		int16_t item_id;           // Item ID for config lookup
		uint16_t max_durability;
	};

	struct HB_PACKED PacketNotifyItemToBank {
		PacketHeader header;
		uint8_t bank_index;
		uint8_t is_new;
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
		int16_t item_effect_value2;
		uint8_t custom_made;
		uint8_t prefix_type;
		uint8_t prefix_value;
		uint8_t secondary_type;
		uint8_t secondary_value;
		uint8_t enchant_bonus;
		uint8_t spec_effect_value2;
		uint8_t padding;
		int16_t item_id;           // Item ID for config lookup
		uint16_t max_durability;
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

	struct HB_PACKED PacketNotifyMagicStudySuccess {
		PacketHeader header;
		uint8_t magic_id;
		char magic_name[30];
	};

	struct HB_PACKED PacketNotifyMagicStudyFail {
		PacketHeader header;
		uint8_t result;
		uint8_t magic_id;
		char magic_name[30];
		int32_t cost;
		int32_t req_int;
	};

	struct HB_PACKED PacketNotifyRepairItemPrice {
		PacketHeader header;
		uint32_t v1;
		uint32_t v2;
		uint32_t v3;
		uint32_t v4;
		char item_name[hb::shared::limits::ItemNameLen];
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifySellItemPrice {
		PacketHeader header;
		uint32_t v1;
		uint32_t v2;
		uint32_t v3;
		uint32_t v4;
		char item_name[hb::shared::limits::ItemNameLen];
		uint8_t padding[2];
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

	struct HB_PACKED PacketNotifyNoticeMsg {
		PacketHeader header;
		char text[1];
	};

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

	struct HB_PACKED PacketNotifyItemDurabilityEnd {
		PacketHeader header;
		int16_t equip_pos;
		int16_t item_index;
		uint8_t padding[2];
	};

	struct HB_PACKED PacketNotifyItemReleased {
		PacketHeader header;
		int16_t equip_pos;
		int16_t item_index;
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

	struct HB_PACKED PacketNotifyLevelUp {
		PacketHeader header;
		int32_t level;
		int32_t str;
		int32_t vit;
		int32_t dex;
		int32_t intel;
		int32_t mag;
		int32_t chr;
		uint8_t attack_delay;
	};

	struct HB_PACKED PacketNotifyQuestReward {
		PacketHeader header;
		int16_t who;
		int16_t flag;
		int32_t amount;
		char reward_name[hb::shared::limits::ItemNameLen];
		int32_t contribution;
	};

	/// <summary>Protocol 5 (HH-0288) QuestReward: the quest's outcome, which the client shows as the prize and contribution lines.</summary>
	/// <tags>quest, reward, contribution, protocol</tags>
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

	struct HB_PACKED PacketNotifyExchangeItem {
		PacketHeader header;
		int16_t dir;
		int32_t amount;
		uint8_t color;
		int16_t cur_durability;
		int16_t max_durability;
		int16_t performance;
		char item_name[hb::shared::limits::ItemNameLen];
		char char_name[hb::shared::limits::CharNameLen];
		uint8_t custom_made;
		uint8_t prefix_type;
		uint8_t prefix_value;
		uint8_t secondary_type;
		uint8_t secondary_value;
		uint8_t enchant_bonus;
		int16_t item_id;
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
	};

	struct HB_PACKED PacketNotifyPKcaptured {
		PacketHeader header;
		uint16_t pk_count;
		uint16_t victim_pk_count;
		char victim_name[hb::shared::limits::CharNameLen];
		uint32_t reward_gold;
		uint32_t exp;
	};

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
	};

	struct HB_PACKED PacketNotifyKilled {
		PacketHeader header;
		char attacker_name[hb::shared::limits::NpcNameLen];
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
		char reward_name[hb::shared::limits::ItemNameLen];
		char target_name[hb::shared::limits::NpcNameLen];
	};

	struct HB_PACKED PacketNotifyMapStatusHeader {
		PacketHeader header;
		char map_name[hb::shared::limits::MapNameLen];
		int16_t index;
		uint8_t total;
	};

	struct HB_PACKED PacketNotifyMapStatusEntry {
		uint8_t type;
		int16_t x;
		int16_t y;
		uint8_t side;
	};

	struct HB_PACKED PacketNotifyCannotGiveItem {
		PacketHeader header;
		uint16_t item_index;
		int32_t amount;
		char name[hb::shared::limits::ItemNameLen];
	};

	struct HB_PACKED PacketNotifyWhetherChange {
		PacketHeader header;
		uint8_t status;
	};

	struct HB_PACKED PacketNotifyFishChance {
		PacketHeader header;
		uint16_t chance;
	};

	struct HB_PACKED PacketNotifyEventFishMode {
		PacketHeader header;
		uint16_t price;
		char name[hb::shared::limits::NpcNameLen];
	};

	struct HB_PACKED PacketNotifyCannotRepairItem {
		PacketHeader header;
		uint16_t item_index;
		uint16_t reason;
		char name[hb::shared::limits::ItemNameLen];
	};

	struct HB_PACKED PacketNotifyCannotSellItem {
		PacketHeader header;
		uint16_t item_index;
		uint16_t reason;
		char name[hb::shared::limits::ItemNameLen];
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

	// ---- Protocol 5 (HH-0288): the new notifies. Spec and field mapping:
	// .claude/design/plans/protocol-authority-audit/w3-structs.md. The old layouts go in package F. ----

	// One item's instance data, the part the client cannot take from its item config. Field names match
	// item_instance_data and CItem::copy_attributes_to / load_attributes_from. Name, type, equip position, limits,
	// weight and max durability come from the config by item_id.
	struct HB_PACKED PacketItemInstance {
		int16_t item_id;
		uint64_t count;
		uint16_t cur_durability;
		uint8_t item_color;
		int16_t special_effect_value1;
		int16_t special_effect_value2;   // full width (the old payloads cut it to uint8)
		uint8_t custom_made;
		uint8_t prefix_type;
		uint8_t prefix_value;
		uint8_t secondary_type;
		uint8_t secondary_value;
		uint8_t enchant_bonus;
	};

	// ItemObtained.
	struct HB_PACKED PacketNotifyItemGained {
		PacketHeader header;
		uint8_t is_new;
		uint8_t is_equipped;
		PacketItemInstance item;
	};

	// ItemObtainedBulk: item_count separate copies of item (item.count is each copy's own count).
	struct HB_PACKED PacketNotifyItemsGained {
		PacketHeader header;
		uint16_t item_count;
		PacketItemInstance item;
	};

	// ItemPurchased.
	struct HB_PACKED PacketNotifyItemBought {
		PacketHeader header;
		uint8_t is_new;
		PacketItemInstance item;
		uint32_t cost;
	};

	// ItemToBank (is_new 0 = refresh a slot). bank_index is 16-bit: MaxBankItems is 1000.
	struct HB_PACKED PacketNotifyItemBanked {
		PacketHeader header;
		uint16_t bank_index;
		uint8_t is_new;
		PacketItemInstance item;
	};

	// OpenExchangeWindow and set_exchange_item: side replaces the old item_index + 1000. item_index is the
	// sender's own inventory slot for side mine, 0xFF for theirs. The client derives max durability and the old
	// "performance" (special_effect_value2 + 100) itself.
	struct HB_PACKED PacketNotifyExchangeOffer {
		PacketHeader header;
		uint8_t side;                    // exchange_side
		uint8_t item_index;
		int32_t amount;
		char owner_name[hb::shared::limits::CharNameLen];
		PacketItemInstance item;
	};

	// SellItemPrice: the sell-price quote.
	struct HB_PACKED PacketNotifySellQuote {
		PacketHeader header;
		uint8_t item_index;
		uint16_t cur_durability;
		uint32_t price;
		uint32_t amount;
	};

	// RepairItemPrice: the repair-price quote.
	struct HB_PACKED PacketNotifyRepairQuote {
		PacketHeader header;
		uint8_t item_index;
		uint16_t cur_durability;
		uint32_t price;
	};

	// CannotSellItem, CannotRepairItem: the item name is gone (the client formats it from its own copy).
	struct HB_PACKED PacketNotifyItemRefused {
		PacketHeader header;
		uint16_t item_index;
		uint16_t reason;
	};

	// CannotGiveItem: the ignored amount is gone.
	struct HB_PACKED PacketNotifyGiveRefused {
		PacketHeader header;
		uint16_t item_index;
		char name[hb::shared::limits::ItemNameLen];
	};

	// ItemDurabilityEnd, ItemReleased: the ignored equip_pos is gone.
	struct HB_PACKED PacketNotifyItemSlot {
		PacketHeader header;
		uint16_t item_index;
	};

	// ItemAttributeChange: upgrade_result is the outcome the client used to infer from an enchant diff.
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

	// ForceStatRefresh, SettingSuccess, StateChangeSuccess, LevelUp: the server's stats, level-up points and
	// majestic points (the client no longer applies its own pending deltas or charges majestic points).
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

	// ForceMasteryRefresh, and after a StateChangeSuccess: the magic and skill mastery (PacketNotifyStateChangeSuccess
	// under its own name).
	struct HB_PACKED PacketNotifyMasterySnapshot {
		PacketHeader header;
		uint8_t magic_mastery[kMaxMagicType];
		uint8_t skill_mastery[kMaxSkillType];
	};

	// TeleportRejected: the teleport auth was refused.
	struct HB_PACKED PacketNotifyTeleportRejected {
		PacketHeader header;
		uint8_t reason;                  // teleport_reject_reason
	};

	// Party: create_result, disbanded, already_in_party, cleared. result is the old v2 sub-result.
	struct HB_PACKED PacketNotifyPartyResult {
		PacketHeader header;
		uint8_t event;                   // party_event
		uint8_t result;
	};

	// PartyMember: member_joined or member_left, with the member's name.
	struct HB_PACKED PacketNotifyPartyMember {
		PacketHeader header;
		uint8_t event;                   // party_event
		uint8_t result;
		char name[hb::shared::limits::CharNameLen];
	};

	// PartyMembers: count names of CharNameLen bytes follow (0 resets the list).
	struct HB_PACKED PacketNotifyPartyMembers {
		PacketHeader header;
		uint8_t count;
	};

	// Crusade: the crusade state (begin, duty change, end).
	struct HB_PACKED PacketNotifyCrusadeState {
		PacketHeader header;
		uint8_t active;
		uint8_t duty;
	};

	// CrusadeResult: the war ended; winner_side 0 = none, else the side.
	struct HB_PACKED PacketNotifyCrusadeResult {
		PacketHeader header;
		uint8_t winner_side;
	};

	// CrusadeContribution: the personal contribution result screen (0 = the crusade played in has finished,
	// with no reward; was the v4 = -1 sentinel).
	struct HB_PACKED PacketNotifyCrusadeContribution {
		PacketHeader header;
		int32_t contribution;
	};

	// grand_magic_result: the named meteor or grand-magic report. structure_hp holds the first four strike points.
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

	// MapStatusNext: one page of the crusade structure map; is_last replaces MapStatusLast. count
	// PacketNotifyMapStatusEntry follow.
	struct HB_PACKED PacketNotifyCrusadeMapPage {
		PacketHeader header;
		char map_name[hb::shared::limits::MapNameLen];
		int16_t first_index;
		uint8_t count;
		uint8_t is_last;
	};

	// EnergySphereGoalIn: contribution is the carrier's resulting contribution (the client no longer adds to its own).
	struct HB_PACKED PacketNotifyEnergySphereGoal {
		PacketHeader header;
		int16_t result;
		int16_t side;
		int16_t goal;
		char name[hb::shared::limits::NpcNameLen];
		int32_t contribution;
	};

#ifdef TESTER_ONLY
	// TESTER MENU — tester-only packet structs
	struct HB_PACKED TesterItemSearchEntry {
		int16_t item_id;
		int16_t effect_type;  // ItemEffectType — determines valid prefixes
		char name[hb::shared::limits::ItemNameLen];
	};

	struct HB_PACKED PacketNotifyTesterItemSearchResult {
		PacketHeader header;
		int16_t count;
		TesterItemSearchEntry entries[50];
	};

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

	// Protocol 5 (HH-0288) notify wire sizes.
	static_assert(sizeof(PacketItemInstance) == 23, "PacketItemInstance wire size changed");
	static_assert(sizeof(PacketNotifyItemGained) == 31, "PacketNotifyItemGained wire size changed");
	static_assert(sizeof(PacketNotifyItemsGained) == 31, "PacketNotifyItemsGained wire size changed");
	static_assert(sizeof(PacketNotifyItemBought) == 34, "PacketNotifyItemBought wire size changed");
	static_assert(sizeof(PacketNotifyItemBanked) == 32, "PacketNotifyItemBanked wire size changed");
	static_assert(sizeof(PacketNotifyExchangeOffer) == 46, "PacketNotifyExchangeOffer wire size changed");
	static_assert(sizeof(PacketNotifySellQuote) == 17, "PacketNotifySellQuote wire size changed");
	static_assert(sizeof(PacketNotifyRepairQuote) == 13, "PacketNotifyRepairQuote wire size changed");
	static_assert(sizeof(PacketNotifyItemRefused) == 10, "PacketNotifyItemRefused wire size changed");
	static_assert(sizeof(PacketNotifyGiveRefused) == 50, "PacketNotifyGiveRefused wire size changed");
	static_assert(sizeof(PacketNotifyItemSlot) == 8, "PacketNotifyItemSlot wire size changed");
	static_assert(sizeof(PacketNotifyItemAttributes) == 19, "PacketNotifyItemAttributes wire size changed");
	static_assert(sizeof(PacketNotifyStatSnapshot) == 41, "PacketNotifyStatSnapshot wire size changed");
	static_assert(sizeof(PacketNotifyMasterySnapshot) == 166, "PacketNotifyMasterySnapshot wire size changed");
	static_assert(sizeof(PacketNotifyTeleportRejected) == 7, "PacketNotifyTeleportRejected wire size changed");
	static_assert(sizeof(PacketNotifyPartyResult) == 8, "PacketNotifyPartyResult wire size changed");
	static_assert(sizeof(PacketNotifyPartyMember) == 19, "PacketNotifyPartyMember wire size changed");
	static_assert(sizeof(PacketNotifyPartyMembers) == 7, "PacketNotifyPartyMembers wire size changed");
	static_assert(sizeof(PacketNotifyCrusadeState) == 8, "PacketNotifyCrusadeState wire size changed");
	static_assert(sizeof(PacketNotifyCrusadeResult) == 7, "PacketNotifyCrusadeResult wire size changed");
	static_assert(sizeof(PacketNotifyCrusadeContribution) == 10, "PacketNotifyCrusadeContribution wire size changed");
	static_assert(sizeof(PacketNotifyGrandMagicReport) == 34, "PacketNotifyGrandMagicReport wire size changed");
	static_assert(sizeof(PacketNotifyCrusadeMapPage) == 21, "PacketNotifyCrusadeMapPage wire size changed");
	static_assert(sizeof(PacketNotifyEnergySphereGoal) == 37, "PacketNotifyEnergySphereGoal wire size changed");
	static_assert(sizeof(PacketNotifyQuestPrize) == 23, "PacketNotifyQuestPrize wire size changed");
}
}
