#include "game.h"
#include "login_session.h"
#include "build_flags.h"
#include "network_message_manager.h"
#include "teleport_manager.h"
#include "login_version.h"
#include "screen_on_game.h"
#include "packet/shared_packets.h"
#include "lan_eng.h"
#include "game_mode_manager.h"
#include "game_screen.h"
#include "agent_journal.h"
#include "map_names.h"
#include "client_items.h"
#include "client_magic.h"
#include "client_npc_config.h"
#include "client_skills.h"
#include "config_sync.h"
#include "game_timer.h"
#include "local_cache_manager.h"
#include <cstdio>
#include <cstring>
#include <cmath>

using namespace hb::shared::net;
namespace NetworkMessageHandlers {
	// Stats
	void HandleHP(CGame* game, char* data, uint32_t msg_size);
	void HandleMP(CGame* game, char* data, uint32_t msg_size);
	void HandleSP(CGame* game, char* data, uint32_t msg_size);
	void HandleExp(CGame* game, char* data, uint32_t msg_size);
	void HandleLevelUp(CGame* game, char* data, uint32_t msg_size);
	void HandleLevelUpPoints(CGame* game, char* data, uint32_t msg_size);
	void HandleForceStatRefresh(CGame* game, char* data, uint32_t msg_size);

	// Exchange
	void HandleExchangeItemComplete(CGame* game, char* data, uint32_t msg_size);
	void HandleCancelExchangeItem(CGame* game, char* data, uint32_t msg_size);

	// Bank
	void HandleItemToBank(CGame* game, char* data, uint32_t msg_size);
	void HandleCannotItemToBank(CGame* game, char* data, uint32_t msg_size);

	// Slates
	void HandleSlateCreateSuccess(CGame* game, char* data, uint32_t msg_size);
	void HandleSlateCreateFail(CGame* game, char* data, uint32_t msg_size);
	void HandleSlateInvincible(CGame* game, char* data, uint32_t msg_size);
	void HandleSlateMana(CGame* game, char* data, uint32_t msg_size);
	void HandleSlateExp(CGame* game, char* data, uint32_t msg_size);
	void HandleSlateStatus(CGame* game, char* data, uint32_t msg_size);

	// Map
	void HandleMapStatusNext(CGame* game, char* data, uint32_t msg_size);
	void HandleLockedMap(CGame* game, char* data, uint32_t msg_size);
	void HandleShowMap(CGame* game, char* data, uint32_t msg_size);

	// Events
	void HandleSpawnEvent(CGame* game, char* data, uint32_t msg_size);
	void HandleResurrectPlayer(CGame* game, char* data, uint32_t msg_size);

	// Agriculture
	void HandleAgricultureNoArea(CGame* game, char* data, uint32_t msg_size);
	void HandleAgricultureSkillLimit(CGame* game, char* data, uint32_t msg_size);
	void HandleNoMoreAgriculture(CGame* game, char* data, uint32_t msg_size);

	// Angels
	void HandleAngelFailed(CGame* game, char* data, uint32_t msg_size);

	// Party
	void HandleParty(CGame* game, char* data, uint32_t msg_size);
	void HandlePartyMember(CGame* game, char* data, uint32_t msg_size);
	void HandlePartyMembers(CGame* game, char* data, uint32_t msg_size);
	void HandleQueryJoinParty(CGame* game, char* data, uint32_t msg_size);

	// Quest
	void handle_quest_contents(CGame* game, char* data, uint32_t msg_size);
	void handle_quest_reward(CGame* game, char* data, uint32_t msg_size);
	void handle_quest_completed(CGame* game, char* data, uint32_t msg_size);
	void handle_quest_aborted(CGame* game, char* data, uint32_t msg_size);
	void handle_quest_counter(CGame* game, char* data, uint32_t msg_size);

	// Fish
	void handle_fish_chance(CGame* game, char* data, uint32_t msg_size);
	void handle_event_fish_mode(CGame* game, char* data, uint32_t msg_size);
	void handle_fish_canceled(CGame* game, char* data, uint32_t msg_size);
	void handle_fish_success(CGame* game, char* data, uint32_t msg_size);
	void handle_fish_fail(CGame* game, char* data, uint32_t msg_size);

	// Items
	void HandleItemPurchased(CGame* game, char* data, uint32_t msg_size);
	void HandleItemObtained(CGame* game, char* data, uint32_t msg_size);
	void HandleItemObtainedBulk(CGame* game, char* data, uint32_t msg_size);
	void HandleItemDurabilityEnd(CGame* game, char* data, uint32_t msg_size);
	void HandleItemReleased(CGame* game, char* data, uint32_t msg_size);
	void HandleSetItemCount(CGame* game, char* data, uint32_t msg_size);
	void HandleItemDepleted_EraseItem(CGame* game, char* data, uint32_t msg_size);
	void HandleDropItemFin_EraseItem(CGame* game, char* data, uint32_t msg_size);
	void HandleGiveItemFin_EraseItem(CGame* game, char* data, uint32_t msg_size);
	void HandleDropItemFin_CountChanged(CGame* game, char* data, uint32_t msg_size);
	void HandleGiveItemFin_CountChanged(CGame* game, char* data, uint32_t msg_size);
	void HandleItemRepaired(CGame* game, char* data, uint32_t msg_size);
	void HandleRepairItemPrice(CGame* game, char* data, uint32_t msg_size);
	void HandleRepairAllPrices(CGame* game, char* data, uint32_t msg_size);
	void HandleSellItemPrice(CGame* game, char* data, uint32_t msg_size);
	void HandleCannotRepairItem(CGame* game, char* data, uint32_t msg_size);
	void HandleCannotSellItem(CGame* game, char* data, uint32_t msg_size);
	void HandleCannotGiveItem(CGame* game, char* data, uint32_t msg_size);
	void HandleItemColorChange(CGame* game, char* data, uint32_t msg_size);
	void HandleSetExchangeItem(CGame* game, char* data, uint32_t msg_size);
	void HandleOpenExchangeWindow(CGame* game, char* data, uint32_t msg_size);
	void HandleCurDurability(CGame* game, char* data, uint32_t msg_size);
	void HandleNotEnoughGold(CGame* game, char* data, uint32_t msg_size);
	void HandleCannotCarryMoreItem(CGame* game, char* data, uint32_t msg_size);
	void HandleItemAttributeChange(CGame* game, char* data, uint32_t msg_size);
	void HandleItemUpgradeFail(CGame* game, char* data, uint32_t msg_size);
	void HandleGizonItemUpgradeLeft(CGame* game, char* data, uint32_t msg_size);
	void HandleGizonItemChange(CGame* game, char* data, uint32_t msg_size);
	void HandleItemPosList(CGame* game, char* data, uint32_t msg_size);
	void HandleItemSold(CGame* game, char* data, uint32_t msg_size);

	// Apocalypse
	void HandleApocGateStart(CGame* game, char* data, uint32_t msg_size);
	void HandleApocGateEnd(CGame* game, char* data, uint32_t msg_size);
	void HandleApocGateOpen(CGame* game, char* data, uint32_t msg_size);
	void HandleApocForceRecall(CGame* game, char* data, uint32_t msg_size);
	void HandleAbaddonKilled(CGame* game, char* data, uint32_t msg_size);

	// Heldenian
	void HandleHeldenianTeleport(CGame* game, char* data, uint32_t msg_size);
	void HandleHeldenianEnd(CGame* game, char* data, uint32_t msg_size);
	void HandleHeldenianStart(CGame* game, char* data, uint32_t msg_size);
	void HandleHeldenianCount(CGame* game, char* data, uint32_t msg_size);
	void HandleHeldenianRecall(CGame* game, char* data, uint32_t msg_size);


	void HandleRewardGold(CGame* game, char* data, uint32_t msg_size);
	void HandleServerShutdown(CGame* game, char* data, uint32_t msg_size);
	// Crafting
	void handle_crafting_success(CGame* game, char* data, uint32_t msg_size);
	void handle_crafting_fail(CGame* game, char* data, uint32_t msg_size);
	void handle_build_item_success(CGame* game, char* data, uint32_t msg_size);
	void handle_build_item_fail(CGame* game, char* data, uint32_t msg_size);
	void handle_portion_success(CGame* game, char* data, uint32_t msg_size);
	void handle_portion_fail(CGame* game, char* data, uint32_t msg_size);
	void handle_low_portion_skill(CGame* game, char* data, uint32_t msg_size);
	void handle_no_matching_portion(CGame* game, char* data, uint32_t msg_size);

	// Combat
	void HandleSpellInterrupted(CGame* game, char* data, uint32_t msg_size);
	void HandleKilled(CGame* game, char* data, uint32_t msg_size);
	void HandlePKcaptured(CGame* game, char* data, uint32_t msg_size);
	void HandlePKpenalty(CGame* game, char* data, uint32_t msg_size);
	void HandleEnemyKills(CGame* game, char* data, uint32_t msg_size);
	void HandleContribution(CGame* game, char* data, uint32_t msg_size);
#ifdef TESTER_ONLY
	// TESTER MENU — notification handlers (tester builds only)
	void HandleTesterItemSearchResult(CGame* game, char* data, uint32_t msg_size);
	void HandleTesterMapListResult(CGame* game, char* data, uint32_t msg_size);
#endif // TESTER_ONLY
	void HandleEnemyKillReward(CGame* game, char* data, uint32_t msg_size);
	void HandleDamageMove(CGame* game, char* data, uint32_t msg_size);
	void HandleSuperAttackLeft(CGame* game, char* data, uint32_t msg_size);
	void HandleSafeAttackMode(CGame* game, char* data, uint32_t msg_size);
	// Skills
	void HandleSkillTrainSuccess(CGame* game, char* data, uint32_t msg_size);
	void HandleMagicStudySuccess(CGame* game, char* data, uint32_t msg_size);
	void HandleMagicStudyFail(CGame* game, char* data, uint32_t msg_size);
	void HandleDownSkillIndexSet(CGame* game, char* data, uint32_t msg_size);
	void HandleSkill(CGame* game, char* data, uint32_t msg_size);
	void HandleSkillUsingEnd(CGame* game, char* data, uint32_t msg_size);
	void HandleMagicEffectOn(CGame* game, char* data, uint32_t msg_size);
	void HandleMagicEffectOff(CGame* game, char* data, uint32_t msg_size);
	void HandleStateChangeSuccess(CGame* game, char* data, uint32_t msg_size);
	void HandleStateChangeFailed(CGame* game, char* data, uint32_t msg_size);
	void HandleForceMasteryRefresh(CGame* game, char* data, uint32_t msg_size);
	void HandleSettingFailed(CGame* game, char* data, uint32_t msg_size);
	void HandleSpecialAbilityStatus(CGame* game, char* data, uint32_t msg_size);
	void HandleSpecialAbilityEnabled(CGame* game, char* data, uint32_t msg_size);

	// Player
	void HandleHunger(CGame* game, char* data, uint32_t msg_size);
	void HandlePlayerNotOnGame(CGame* game, char* data, uint32_t msg_size);
	void HandleWhisperMode(CGame* game, bool active, char* data, uint32_t msg_size);

	// Crusade
	void HandleCrusade(CGame* game, char* data, uint32_t msg_size);
	void HandleCrusadeResult(CGame* game, char* data, uint32_t msg_size);
	void HandleCrusadeContribution(CGame* game, char* data, uint32_t msg_size);
	void HandleGrandMagicResult(CGame* game, char* data, uint32_t msg_size);
	void HandleNoMoreCrusadeStructure(CGame* game, char* data, uint32_t msg_size);
	void HandleEnergySphereGoalIn(CGame* game, char* data, uint32_t msg_size);
	void HandleEnergySphereCreated(CGame* game, char* data, uint32_t msg_size);
	void HandleMeteorStrikeComing(CGame* game, char* data, uint32_t msg_size);
	void HandleMeteorStrikeHit(CGame* game, char* data, uint32_t msg_size);
	void HandleCannotConstruct(CGame* game, char* data, uint32_t msg_size);
	void HandleConstructionPoint(CGame* game, char* data, uint32_t msg_size);

	// System
	void HandleWeatherChange(CGame* game, char* data, uint32_t msg_size);
	void HandleTimeChange(CGame* game, char* data, uint32_t msg_size);
	void HandleNoticeMsg(CGame* game, char* data, uint32_t msg_size);
	void HandleForceDisconn(CGame* game, char* data, uint32_t msg_size);
	void HandleSettingSuccess(CGame* game, char* data, uint32_t msg_size);
	void HandleServerChange(CGame* game, char* data, uint32_t msg_size);
	void HandleChangePlayMode(CGame* game, char* data, uint32_t msg_size);
	void HandleForceRecallTime(CGame* game, char* data, uint32_t msg_size);
	void HandleNoRecall(CGame* game, char* data, uint32_t msg_size);
	void HandleTeleportRejected(CGame* game, char* data, uint32_t msg_size);
	void HandleNotFlagSpot(CGame* game, char* data, uint32_t msg_size);
	void HandleNpcTalk(CGame* game, char* data, uint32_t msg_size);
	void HandleTravelerLimitedLevel(CGame* game, char* data, uint32_t msg_size);
	void HandleToBeRecalled(CGame* game, char* data, uint32_t msg_size);
}

NetworkMessageManager::NetworkMessageManager(CGame* game)
	: m_game(game)
{
}

bool NetworkMessageManager::process_message(uint32_t msg_id, char* data, uint32_t msg_size)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
	if (!header) return false;

	if (msg_id == MsgId::Notify)
	{
		switch (header->msg_type)
		{
		// Stats
		case Notify::Hp: NetworkMessageHandlers::HandleHP(m_game, data, msg_size); return true;
		case Notify::Mp: NetworkMessageHandlers::HandleMP(m_game, data, msg_size); return true;
		case Notify::Sp: NetworkMessageHandlers::HandleSP(m_game, data, msg_size); return true;
		case Notify::Exp: NetworkMessageHandlers::HandleExp(m_game, data, msg_size); return true;
		case Notify::LevelUp: NetworkMessageHandlers::HandleLevelUp(m_game, data, msg_size); return true;
		case Notify::LevelUpPoints: NetworkMessageHandlers::HandleLevelUpPoints(m_game, data, msg_size); return true;
		case Notify::ForceStatRefresh: NetworkMessageHandlers::HandleForceStatRefresh(m_game, data, msg_size); return true;

		// Items - Purchased/Obtained
		case Notify::ItemPurchased: NetworkMessageHandlers::HandleItemPurchased(m_game, data, msg_size); return true;
		case Notify::ItemObtained: NetworkMessageHandlers::HandleItemObtained(m_game, data, msg_size); return true;
		case Notify::ItemObtainedBulk: NetworkMessageHandlers::HandleItemObtainedBulk(m_game, data, msg_size); return true;

		// Items - Durability/Released
		case Notify::ItemDurabilityEnd: NetworkMessageHandlers::HandleItemDurabilityEnd(m_game, data, msg_size); return true;
		case Notify::ItemReleased: NetworkMessageHandlers::HandleItemReleased(m_game, data, msg_size); return true;

		// Items - Count/Depleted
		case Notify::set_item_count: NetworkMessageHandlers::HandleSetItemCount(m_game, data, msg_size); return true;
		case Notify::ItemDepletedEraseItem: NetworkMessageHandlers::HandleItemDepleted_EraseItem(m_game, data, msg_size); return true;

		// Items - Drop/Give
		case Notify::DropItemFinEraseItem: NetworkMessageHandlers::HandleDropItemFin_EraseItem(m_game, data, msg_size); return true;
		case Notify::GiveItemFinEraseItem: NetworkMessageHandlers::HandleGiveItemFin_EraseItem(m_game, data, msg_size); return true;
		case Notify::DropItemFinCountChanged: NetworkMessageHandlers::HandleDropItemFin_CountChanged(m_game, data, msg_size); return true;
		case Notify::GiveItemFinCountChanged: NetworkMessageHandlers::HandleGiveItemFin_CountChanged(m_game, data, msg_size); return true;

		// Items - Repair/Sell
		case Notify::ItemRepaired: NetworkMessageHandlers::HandleItemRepaired(m_game, data, msg_size); return true;
		case Notify::RepairItemPrice: NetworkMessageHandlers::HandleRepairItemPrice(m_game, data, msg_size); return true;
		case Notify::RepairAllPrices: NetworkMessageHandlers::HandleRepairAllPrices(m_game, data, msg_size); return true;
		case Notify::SellItemPrice: NetworkMessageHandlers::HandleSellItemPrice(m_game, data, msg_size); return true;
		case Notify::CannotRepairItem: NetworkMessageHandlers::HandleCannotRepairItem(m_game, data, msg_size); return true;
		case Notify::CannotSellItem: NetworkMessageHandlers::HandleCannotSellItem(m_game, data, msg_size); return true;

		// Items - Give/Cannot
		case Notify::CannotGiveItem: NetworkMessageHandlers::HandleCannotGiveItem(m_game, data, msg_size); return true;

		// Items - Color/Exchange
		case Notify::ItemColorChange: NetworkMessageHandlers::HandleItemColorChange(m_game, data, msg_size); return true;
		case Notify::set_exchange_item: NetworkMessageHandlers::HandleSetExchangeItem(m_game, data, msg_size); return true;
		case Notify::OpenExchangeWindow: NetworkMessageHandlers::HandleOpenExchangeWindow(m_game, data, msg_size); return true;
		case Notify::CurDurability: NetworkMessageHandlers::HandleCurDurability(m_game, data, msg_size); return true;

		// Items - Upgrade/Attribute/Errors
		case Notify::NotEnoughGold: NetworkMessageHandlers::HandleNotEnoughGold(m_game, data, msg_size); return true;
		case Notify::CannotCarryMoreItem: NetworkMessageHandlers::HandleCannotCarryMoreItem(m_game, data, msg_size); return true;
		case Notify::ItemAttributeChange: NetworkMessageHandlers::HandleItemAttributeChange(m_game, data, msg_size); return true;
		case Notify::ItemUpgradeFail: NetworkMessageHandlers::HandleItemUpgradeFail(m_game, data, msg_size); return true;
		case Notify::GizonItemUpgradeLeft: NetworkMessageHandlers::HandleGizonItemUpgradeLeft(m_game, data, msg_size); return true;
		case Notify::GizoneItemChange: NetworkMessageHandlers::HandleGizonItemChange(m_game, data, msg_size); return true;
		case Notify::ItemPosList: NetworkMessageHandlers::HandleItemPosList(m_game, data, msg_size); return true;
		case Notify::ItemSold: NetworkMessageHandlers::HandleItemSold(m_game, data, msg_size); return true;

		// Bank
		case Notify::ItemToBank: NetworkMessageHandlers::HandleItemToBank(m_game, data, msg_size); return true;
		case Notify::CannotItemToBank: NetworkMessageHandlers::HandleCannotItemToBank(m_game, data, msg_size); return true;

		// Exchange
		case Notify::ExchangeItemComplete: NetworkMessageHandlers::HandleExchangeItemComplete(m_game, data, msg_size); return true;
		case Notify::cancel_exchange_item: NetworkMessageHandlers::HandleCancelExchangeItem(m_game, data, msg_size); return true;

		// Combat
		case Notify::Killed: NetworkMessageHandlers::HandleKilled(m_game, data, msg_size); return true;
		case Notify::PkCaptured: NetworkMessageHandlers::HandlePKcaptured(m_game, data, msg_size); return true;
		case Notify::PkPenalty: NetworkMessageHandlers::HandlePKpenalty(m_game, data, msg_size); return true;
		case Notify::EnemyKills: NetworkMessageHandlers::HandleEnemyKills(m_game, data, msg_size); return true;
		case Notify::Contribution: NetworkMessageHandlers::HandleContribution(m_game, data, msg_size); return true;
		case Notify::EnemyKillReward: NetworkMessageHandlers::HandleEnemyKillReward(m_game, data, msg_size); return true;
		case Notify::DamageMove: NetworkMessageHandlers::HandleDamageMove(m_game, data, msg_size); return true;
		case Notify::SuperAttackLeft: NetworkMessageHandlers::HandleSuperAttackLeft(m_game, data, msg_size); return true;
		case Notify::SafeAttackMode: NetworkMessageHandlers::HandleSafeAttackMode(m_game, data, msg_size); return true;
		// Skills
		case Notify::SkillTrainSuccess: NetworkMessageHandlers::HandleSkillTrainSuccess(m_game, data, msg_size); return true;
		case Notify::MagicStudySuccess: NetworkMessageHandlers::HandleMagicStudySuccess(m_game, data, msg_size); return true;
		case Notify::MagicStudyFail: NetworkMessageHandlers::HandleMagicStudyFail(m_game, data, msg_size); return true;
		case Notify::DownSkillIndexSet: NetworkMessageHandlers::HandleDownSkillIndexSet(m_game, data, msg_size); return true;
		case Notify::Skill: NetworkMessageHandlers::HandleSkill(m_game, data, msg_size); return true;
		case Notify::SkillUsingEnd: NetworkMessageHandlers::HandleSkillUsingEnd(m_game, data, msg_size); return true;
		case Notify::MagicEffectOn: NetworkMessageHandlers::HandleMagicEffectOn(m_game, data, msg_size); return true;
		case Notify::MagicEffectOff: NetworkMessageHandlers::HandleMagicEffectOff(m_game, data, msg_size); return true;
		case Notify::SpellInterrupted: NetworkMessageHandlers::HandleSpellInterrupted(m_game, data, msg_size); return true;
		case Notify::StateChangeSuccess: NetworkMessageHandlers::HandleStateChangeSuccess(m_game, data, msg_size); return true;
		case Notify::ForceMasteryRefresh: NetworkMessageHandlers::HandleForceMasteryRefresh(m_game, data, msg_size); return true;
		case Notify::StateChangeFailed: NetworkMessageHandlers::HandleStateChangeFailed(m_game, data, msg_size); return true;
		case Notify::SettingFailed: NetworkMessageHandlers::HandleSettingFailed(m_game, data, msg_size); return true;
		case Notify::SpecialAbilityStatus: NetworkMessageHandlers::HandleSpecialAbilityStatus(m_game, data, msg_size); return true;
		case Notify::SpecialAbilityEnabled: NetworkMessageHandlers::HandleSpecialAbilityEnabled(m_game, data, msg_size); return true;

		// Player
		case Notify::Hunger: NetworkMessageHandlers::HandleHunger(m_game, data, msg_size); return true;
		case Notify::PlayerNotOnGame: NetworkMessageHandlers::HandlePlayerNotOnGame(m_game, data, msg_size); return true;
		case Notify::WhisperModeOn: NetworkMessageHandlers::HandleWhisperMode(m_game, true, data, msg_size); return true;
		case Notify::WhisperModeOff: NetworkMessageHandlers::HandleWhisperMode(m_game, false, data, msg_size); return true;
		case Notify::ChangePlayMode: NetworkMessageHandlers::HandleChangePlayMode(m_game, data, msg_size); return true;

		// Quest
		case Notify::QuestContents: NetworkMessageHandlers::handle_quest_contents(m_game, data, msg_size); return true;
		case Notify::QuestReward: NetworkMessageHandlers::handle_quest_reward(m_game, data, msg_size); return true;
		case Notify::QuestCounter: NetworkMessageHandlers::handle_quest_counter(m_game, data, msg_size); return true;
		case Notify::QuestCompleted: NetworkMessageHandlers::handle_quest_completed(m_game, data, msg_size); return true;
		case Notify::QuestAborted: NetworkMessageHandlers::handle_quest_aborted(m_game, data, msg_size); return true;

		// Party
		case Notify::Party: NetworkMessageHandlers::HandleParty(m_game, data, msg_size); return true;
		case Notify::PartyMember: NetworkMessageHandlers::HandlePartyMember(m_game, data, msg_size); return true;
		case Notify::PartyMembers: NetworkMessageHandlers::HandlePartyMembers(m_game, data, msg_size); return true;
		case Notify::QueryJoinParty: NetworkMessageHandlers::HandleQueryJoinParty(m_game, data, msg_size); return true;

		// Apocalypse
		case Notify::ApocGateStartMsg: NetworkMessageHandlers::HandleApocGateStart(m_game, data, msg_size); return true;
		case Notify::ApocGateEndMsg: NetworkMessageHandlers::HandleApocGateEnd(m_game, data, msg_size); return true;
		case Notify::ApocGateOpen: NetworkMessageHandlers::HandleApocGateOpen(m_game, data, msg_size); return true;
		case Notify::ApocForceRecallPlayers: NetworkMessageHandlers::HandleApocForceRecall(m_game, data, msg_size); return true;
		case Notify::AbaddonKilled: NetworkMessageHandlers::HandleAbaddonKilled(m_game, data, msg_size); return true;

		// Heldenian
		case Notify::HeldenianTeleport: NetworkMessageHandlers::HandleHeldenianTeleport(m_game, data, msg_size); return true;
		case Notify::HeldenianEnd: NetworkMessageHandlers::HandleHeldenianEnd(m_game, data, msg_size); return true;
		case Notify::HeldenianStart: NetworkMessageHandlers::HandleHeldenianStart(m_game, data, msg_size); return true;
		case Notify::HeldenianCount: NetworkMessageHandlers::HandleHeldenianCount(m_game, data, msg_size); return true;
		case Notify::Unknown0BE8: NetworkMessageHandlers::HandleHeldenianRecall(m_game, data, msg_size); return true;

		// Slates
		case Notify::SlateCreateSuccess: NetworkMessageHandlers::HandleSlateCreateSuccess(m_game, data, msg_size); return true;
		case Notify::SlateCreateFail: NetworkMessageHandlers::HandleSlateCreateFail(m_game, data, msg_size); return true;
		case Notify::SlateInvincible: NetworkMessageHandlers::HandleSlateInvincible(m_game, data, msg_size); return true;
		case Notify::SlateMana: NetworkMessageHandlers::HandleSlateMana(m_game, data, msg_size); return true;
		case Notify::SlateExp: NetworkMessageHandlers::HandleSlateExp(m_game, data, msg_size); return true;
		case Notify::SlateStatus: NetworkMessageHandlers::HandleSlateStatus(m_game, data, msg_size); return true;

		// Events (Generic)
		case Notify::SpawnEvent: NetworkMessageHandlers::HandleSpawnEvent(m_game, data, msg_size); return true;
		case Notify::ResurrectPlayer: NetworkMessageHandlers::HandleResurrectPlayer(m_game, data, msg_size); return true;

		// Crusade
		case Notify::Crusade: NetworkMessageHandlers::HandleCrusade(m_game, data, msg_size); return true;
		case Notify::CrusadeResult: NetworkMessageHandlers::HandleCrusadeResult(m_game, data, msg_size); return true;
		case Notify::CrusadeContribution: NetworkMessageHandlers::HandleCrusadeContribution(m_game, data, msg_size); return true;
		case Notify::grand_magic_result: NetworkMessageHandlers::HandleGrandMagicResult(m_game, data, msg_size); return true;
		case Notify::NoMoreCrusadeStructure: NetworkMessageHandlers::HandleNoMoreCrusadeStructure(m_game, data, msg_size); return true;
		case Notify::EnergySphereGoalIn: NetworkMessageHandlers::HandleEnergySphereGoalIn(m_game, data, msg_size); return true;
		case Notify::EnergySphereCreated: NetworkMessageHandlers::HandleEnergySphereCreated(m_game, data, msg_size); return true;
		case Notify::meteor_strike_coming: NetworkMessageHandlers::HandleMeteorStrikeComing(m_game, data, msg_size); return true;
		case Notify::MeteorStrikeHit: NetworkMessageHandlers::HandleMeteorStrikeHit(m_game, data, msg_size); return true;
		case Notify::cannot_construct: NetworkMessageHandlers::HandleCannotConstruct(m_game, data, msg_size); return true;
		case Notify::ConstructionPoint: NetworkMessageHandlers::HandleConstructionPoint(m_game, data, msg_size); return true;

		// Map
		case Notify::MapStatusNext: NetworkMessageHandlers::HandleMapStatusNext(m_game, data, msg_size); return true;
		case Notify::LockedMap: NetworkMessageHandlers::HandleLockedMap(m_game, data, msg_size); return true;
		case Notify::ShowMap: NetworkMessageHandlers::HandleShowMap(m_game, data, msg_size); return true;

		// Crafting
		case Notify::CraftingSuccess: NetworkMessageHandlers::handle_crafting_success(m_game, data, msg_size); return true;
		case Notify::CraftingFail: NetworkMessageHandlers::handle_crafting_fail(m_game, data, msg_size); return true;
		case Notify::BuildItemSuccess: NetworkMessageHandlers::handle_build_item_success(m_game, data, msg_size); return true;
		case Notify::BuildItemFail: NetworkMessageHandlers::handle_build_item_fail(m_game, data, msg_size); return true;
		case Notify::PortionSuccess: NetworkMessageHandlers::handle_portion_success(m_game, data, msg_size); return true;
		case Notify::PortionFail: NetworkMessageHandlers::handle_portion_fail(m_game, data, msg_size); return true;
		case Notify::LowPortionSkill: NetworkMessageHandlers::handle_low_portion_skill(m_game, data, msg_size); return true;
		case Notify::NoMatchingPortion: NetworkMessageHandlers::handle_no_matching_portion(m_game, data, msg_size); return true;

		// Fish
		case Notify::FishChance: NetworkMessageHandlers::handle_fish_chance(m_game, data, msg_size); return true;
		case Notify::EventFishMode: NetworkMessageHandlers::handle_event_fish_mode(m_game, data, msg_size); return true;
		case Notify::FishCanceled: NetworkMessageHandlers::handle_fish_canceled(m_game, data, msg_size); return true;
		case Notify::FishSuccess: NetworkMessageHandlers::handle_fish_success(m_game, data, msg_size); return true;
		case Notify::FishFail: NetworkMessageHandlers::handle_fish_fail(m_game, data, msg_size); return true;

		// Agriculture
		case Notify::AgricultureNoArea: NetworkMessageHandlers::HandleAgricultureNoArea(m_game, data, msg_size); return true;
		case Notify::AgricultureSkillLimit: NetworkMessageHandlers::HandleAgricultureSkillLimit(m_game, data, msg_size); return true;
		case Notify::NoMoreAgriculture: NetworkMessageHandlers::HandleNoMoreAgriculture(m_game, data, msg_size); return true;
		
		// Angels
		case Notify::AngelFailed: NetworkMessageHandlers::HandleAngelFailed(m_game, data, msg_size); return true;

		case Notify::RewardGold: NetworkMessageHandlers::HandleRewardGold(m_game, data, msg_size); return true;
		case Notify::ServerShutdown: NetworkMessageHandlers::HandleServerShutdown(m_game, data, msg_size); return true;

		// System (Generic)
		case Notify::WhetherChange: NetworkMessageHandlers::HandleWeatherChange(m_game, data, msg_size); return true;
		case Notify::TimeChange: NetworkMessageHandlers::HandleTimeChange(m_game, data, msg_size); return true;
		case Notify::NoticeMsg: NetworkMessageHandlers::HandleNoticeMsg(m_game, data, msg_size); return true;
		case Notify::ForceDisconn: NetworkMessageHandlers::HandleForceDisconn(m_game, data, msg_size); return true;
		case Notify::SettingSuccess: NetworkMessageHandlers::HandleSettingSuccess(m_game, data, msg_size); return true;
		case Notify::ServerChange: NetworkMessageHandlers::HandleServerChange(m_game, data, msg_size); return true;
		case Notify::ForceRecallTime: NetworkMessageHandlers::HandleForceRecallTime(m_game, data, msg_size); return true;
		case Notify::NoRecall: NetworkMessageHandlers::HandleNoRecall(m_game, data, msg_size); return true;
		case Notify::TeleportRejected: NetworkMessageHandlers::HandleTeleportRejected(m_game, data, msg_size); return true;
		case Notify::TeleportApproved: teleport_manager::get().on_auth_approved(); return true;
		case Notify::NotFlagSpot: NetworkMessageHandlers::HandleNotFlagSpot(m_game, data, msg_size); return true;
		case Notify::NpcTalk: NetworkMessageHandlers::HandleNpcTalk(m_game, data, msg_size); return true;
		case Notify::TravelerLimitedLevel: NetworkMessageHandlers::HandleTravelerLimitedLevel(m_game, data, msg_size); return true;
		case Notify::ToBeRecalled: NetworkMessageHandlers::HandleToBeRecalled(m_game, data, msg_size); return true;

#ifdef TESTER_ONLY
		// TESTER MENU — notification handlers (tester builds only)
		case Notify::TesterItemSearchResult: NetworkMessageHandlers::HandleTesterItemSearchResult(m_game, data, msg_size); return true;
		case Notify::TesterMapListResult: NetworkMessageHandlers::HandleTesterMapListResult(m_game, data, msg_size); return true;
#endif // TESTER_ONLY

		}
		return false;
	}

	return false;
}

namespace NetworkMessageHandlers
{
	void apply_item_instance(CItem& item, const hb::net::PacketItemInstance& instance)
	{
		item.m_instance.count = instance.count;
		item.m_instance.cur_durability = instance.cur_durability;
		item.m_instance.item_color = static_cast<int8_t>(instance.item_color);
		item.m_instance.special_effect_value1 = instance.special_effect_value1;
		item.m_instance.special_effect_value2 = instance.special_effect_value2;
		item.load_attributes_from(instance);
	}

	hb::shared::item::item_instance_data to_instance_data(const hb::net::PacketItemInstance& instance)
	{
		hb::shared::item::item_instance_data data;
		data.count = instance.count;
		data.cur_durability = instance.cur_durability;
		data.item_color = static_cast<int8_t>(instance.item_color);
		data.special_effect_value1 = instance.special_effect_value1;
		data.special_effect_value2 = instance.special_effect_value2;
		data.custom_made = instance.custom_made;
		data.prefix_type = instance.prefix_type;
		data.prefix_value = instance.prefix_value;
		data.secondary_type = instance.secondary_type;
		data.secondary_value = instance.secondary_value;
		data.enchant_bonus = instance.enchant_bonus;
		return data;
	}

	void apply_stat_snapshot(CGame* game, const hb::net::PacketNotifyStatSnapshot& snapshot)
	{
		auto& player = *game->m_player;
		player.m_level = snapshot.level;
		player.m_str = snapshot.str;
		player.m_vit = snapshot.vit;
		player.m_dex = snapshot.dex;
		player.m_int = snapshot.intel;
		player.m_mag = snapshot.mag;
		player.m_charisma = snapshot.chr;
		player.m_playerStatus.attack_delay = snapshot.attack_delay;
		player.m_lu_point = snapshot.levelup_points;
		player.m_lu_str = player.m_lu_vit = player.m_lu_dex = player.m_lu_int = player.m_lu_mag = player.m_lu_char = 0;
		game->on_game()->m_gizon_item_upgrade_left = snapshot.majestic_points;
	}

	void queue_enter_game_request(CGame* game, bool force_login, int connect_port)
	{
		hb::net::PacketRequestEnterGame req{};
		req.header.msg_id = MsgId::request_enter_game;
		req.header.msg_type = static_cast<uint16_t>(game->m_enter_game_type);
		std::snprintf(req.character_name, sizeof(req.character_name), "%s", game->m_selected_char_name.c_str());
		std::snprintf(req.account_name, sizeof(req.account_name), "%s", game->m_account_name.c_str());
		std::snprintf(req.password, sizeof(req.password), "%s", game->m_account_password.c_str());
		std::snprintf(req.world_name, sizeof(req.world_name), "%s", game->m_world_server_name.c_str());
		req.force_login = force_login ? 1 : 0;
		hb::client::fill_login_version(req, game->m_build_window_offset);
		hb::client::set_pending_login_packet(game, req, connect_port);
	}

	void game_recv_msg_handler(CGame* game, uint32_t msg_size, char* data)
	{
		// A message shorter than its header (an empty body included) is ignored (HH-0210).
		const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
		if (!header) return;
		game->m_last_net_msg_id = header->msg_id;
		game->m_last_net_msg_time = GameClock::get_time_ms();
		game->m_last_net_msg_size = msg_size;
#ifdef DEF_CLAUDE_TESTING
		hb::client::journal_note_packet("packet_in", "game", data, msg_size);
#endif

		IGameScreen* screen = GameModeManager::get_active_screen();
		if (screen && screen->on_game_msg(header->msg_id, header->msg_type, data, msg_size))
			return;

		switch (header->msg_id) {
		case MSGID_RESPONSE_CONFIGCACHESTATUS:
		{
			const auto* cachePkt = hb::net::PacketCast<hb::net::PacketResponseConfigCacheStatus>(data, msg_size);
			if (!cachePkt) break;

			struct ReplayCtx { CGame* game; };
			ReplayCtx ctx{ game };
			bool need_items = false, need_magic = false, need_skills = false, need_npcs = false;

			// Entries left from a previous login would make the replay verification report false positives
			for (auto& item : game->m_item_config_list) item.reset();
			for (auto& magic : game->m_magic_cfg_list) magic.reset();
			for (auto& skill : game->m_skill_cfg_list) skill.reset();

			if (cachePkt->itemCacheValid) {
				bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Items,
					[](char* p, uint32_t s, void* c) -> bool {
						return hb::client::cache_process_item_config(static_cast<ReplayCtx*>(c)->game, p, s);
					}, &ctx);
				bool has_items = false;
				if (replay_ok) {
					for (int i = 1; i < 5000; i++) { if (game->m_item_config_list[i]) { has_items = true; break; } }
				}
				if (replay_ok && has_items) {
					game->m_config_retry[0] = CGame::ConfigRetryLevel::None;
				}
				else {
					LocalCacheManager::get().reset_accumulator(ConfigCacheType::Items);
					game->m_config_retry[0] = CGame::ConfigRetryLevel::ServerRequested;
					need_items = true;
				}
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Items);
				game->m_config_retry[0] = CGame::ConfigRetryLevel::ServerRequested;
				need_items = true;
			}

			if (cachePkt->magicCacheValid) {
				bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Magic,
					[](char* p, uint32_t s, void* c) -> bool {
						return hb::client::cache_process_magic_config(static_cast<ReplayCtx*>(c)->game, p, s);
					}, &ctx);
				bool has_magic = false;
				if (replay_ok) {
					for (int i = 0; i < hb::shared::limits::MaxMagicType; i++) { if (game->m_magic_cfg_list[i]) { has_magic = true; break; } }
				}
				if (replay_ok && has_magic) {
					game->m_config_retry[1] = CGame::ConfigRetryLevel::None;
				}
				else {
					LocalCacheManager::get().reset_accumulator(ConfigCacheType::Magic);
					game->m_config_retry[1] = CGame::ConfigRetryLevel::ServerRequested;
					need_magic = true;
				}
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Magic);
				game->m_config_retry[1] = CGame::ConfigRetryLevel::ServerRequested;
				need_magic = true;
			}

			if (cachePkt->skillCacheValid) {
				bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Skills,
					[](char* p, uint32_t s, void* c) -> bool {
						return hb::client::cache_process_skill_config(static_cast<ReplayCtx*>(c)->game, p, s);
					}, &ctx);
				bool has_skills = false;
				if (replay_ok) {
					for (int i = 0; i < hb::shared::limits::MaxSkillType; i++) { if (game->m_skill_cfg_list[i]) { has_skills = true; break; } }
				}
				if (replay_ok && has_skills) {
					game->m_config_retry[2] = CGame::ConfigRetryLevel::None;
				}
				else {
					LocalCacheManager::get().reset_accumulator(ConfigCacheType::Skills);
					game->m_config_retry[2] = CGame::ConfigRetryLevel::ServerRequested;
					need_skills = true;
				}
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Skills);
				game->m_config_retry[2] = CGame::ConfigRetryLevel::ServerRequested;
				need_skills = true;
			}

			if (cachePkt->npcCacheValid) {
				bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Npcs,
					[](char* p, uint32_t s, void* c) -> bool {
						return hb::client::cache_process_npc_config(static_cast<ReplayCtx*>(c)->game, p, s);
					}, &ctx);
				bool has_npcs = false;
				if (replay_ok) {
					for (int i = 0; i < hb::shared::limits::MaxNpcConfigs; i++) { if (game->m_npc_config_list[i].valid) { has_npcs = true; break; } }
				}
				if (replay_ok && has_npcs) {
					game->m_config_retry[3] = CGame::ConfigRetryLevel::None;
				}
				else {
					LocalCacheManager::get().reset_accumulator(ConfigCacheType::Npcs);
					game->m_config_retry[3] = CGame::ConfigRetryLevel::ServerRequested;
					need_npcs = true;
				}
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Npcs);
				game->m_config_retry[3] = CGame::ConfigRetryLevel::ServerRequested;
				need_npcs = true;
			}

			bool need_maps = false;
			game->m_map_display_names.clear();
			if (cachePkt->mapCacheValid) {
				bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Maps,
					[](char* p, uint32_t s, void* c) -> bool {
						return hb::client::map_names::cache_process_map_config(static_cast<ReplayCtx*>(c)->game, p, s);
					}, &ctx);
				if (replay_ok && !game->m_map_display_names.empty()) {
					game->m_config_retry[4] = CGame::ConfigRetryLevel::None;
				}
				else {
					LocalCacheManager::get().reset_accumulator(ConfigCacheType::Maps);
					game->m_config_retry[4] = CGame::ConfigRetryLevel::ServerRequested;
					need_maps = true;
				}
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Maps);
				game->m_config_retry[4] = CGame::ConfigRetryLevel::ServerRequested;
				need_maps = true;
			}

			bool need_balance = false;
			if (cachePkt->balanceCacheValid) {
				bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::BalanceConfig,
					[](char* p, uint32_t s, void* c) -> bool {
						return hb::client::cache_process_balance_config(static_cast<ReplayCtx*>(c)->game, p, s);
					}, &ctx);
				if (!replay_ok || game->m_formula_engine.formula_count() == 0) {
					LocalCacheManager::get().reset_accumulator(ConfigCacheType::BalanceConfig);
					need_balance = true;
				}
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::BalanceConfig);
				need_balance = true;
			}

			bool need_color_palette = false;
			if (cachePkt->colorPaletteCacheValid) {
				bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::ColorPalette,
					[](char* p, uint32_t s, void* c) -> bool {
						return hb::client::cache_process_color_palette(static_cast<ReplayCtx*>(c)->game, p, s);
					}, &ctx);
				if (!replay_ok || !game->m_color_palette_loaded) {
					LocalCacheManager::get().reset_accumulator(ConfigCacheType::ColorPalette);
					need_color_palette = true;
				}
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::ColorPalette);
				need_color_palette = true;
			}

			bool need_attribute_types = false;
			if (cachePkt->attributeTypeCacheValid) {
				bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::AttributeTypes,
					[](char* p, uint32_t s, void* c) -> bool {
						return hb::client::cache_process_attribute_types(static_cast<ReplayCtx*>(c)->game, p, s);
					}, &ctx);
				if (!replay_ok || !game->m_attribute_types_loaded) {
					LocalCacheManager::get().reset_accumulator(ConfigCacheType::AttributeTypes);
					need_attribute_types = true;
				}
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::AttributeTypes);
				need_attribute_types = true;
			}

			if (need_items || need_magic || need_skills || need_npcs || need_maps || need_balance || need_color_palette || need_attribute_types) {
				hb::client::request_configs_from_server(game, need_items, need_magic, need_skills, need_npcs, need_maps, need_balance, need_color_palette, need_attribute_types);
				game->m_config_request_time = GameClock::get_time_ms();
			}
			else {
				game->m_configs_ready = true;
				if (game->m_init_data_ready) {
					GameModeManager::clear_overlay();
				}
			}
		}
		break;

		case MsgId::NotifyConfigReload:
		{
			const auto* reloadPkt = hb::net::PacketCast<hb::net::PacketNotifyConfigReload>(data, msg_size);
			if (!reloadPkt) break;

			if (reloadPkt->reloadItems)
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Items);
			if (reloadPkt->reloadMagic)
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Magic);
			if (reloadPkt->reloadSkills)
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Skills);
			if (reloadPkt->reloadNpcs) {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Npcs);
				game->m_npc_config_list.fill({});
				game->m_npc_configs_received = 0;
			}
			if (reloadPkt->reloadMaps) {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Maps);
				game->m_map_display_names.clear();
			}
			if (reloadPkt->reloadBalance) {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::BalanceConfig);
				game->m_formula_engine.clear();
			}
			if (reloadPkt->reloadColorPalette) {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::ColorPalette);
				game->m_color_palette_loaded = false;
			}
			if (reloadPkt->reloadAttributeTypes) {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::AttributeTypes);
				game->m_attribute_types_loaded = false;
			}

			hb::client::set_top_msg(game, "Administration kicked off a config reload, some lag may occur.", 5);
		}
		break;

		case MsgId::ItemConfigContents:
			hb::client::cache_process_item_config(game, data, msg_size);
			game->m_config_retry[0] = CGame::ConfigRetryLevel::None;
			hb::client::check_configs_ready_and_enter_game(game);
			break;
		case MsgId::MagicConfigContents:
			hb::client::cache_process_magic_config(game, data, msg_size);
			game->m_config_retry[1] = CGame::ConfigRetryLevel::None;
			hb::client::check_configs_ready_and_enter_game(game);
			break;
		case MsgId::SkillConfigContents:
			hb::client::cache_process_skill_config(game, data, msg_size);
			game->m_config_retry[2] = CGame::ConfigRetryLevel::None;
			hb::client::check_configs_ready_and_enter_game(game);
			break;
		case MsgId::NpcConfigContents:
			hb::client::cache_process_npc_config(game, data, msg_size);
			game->m_config_retry[3] = CGame::ConfigRetryLevel::None;
			hb::client::check_configs_ready_and_enter_game(game);
			break;
		case MsgId::MapConfigContents:
			hb::client::map_names::cache_process_map_config(game, data, msg_size);
			game->m_config_retry[4] = CGame::ConfigRetryLevel::None;
			hb::client::check_configs_ready_and_enter_game(game);
			break;
		case MsgId::BalanceConfigContents:
			hb::client::cache_process_balance_config(game, data, msg_size);
			break;
		case MsgId::ColorPaletteConfigContents:
			hb::client::cache_process_color_palette(game, data, msg_size);
			hb::client::check_configs_ready_and_enter_game(game);
			break;
		case MsgId::AttributeTypeConfigContents:
			hb::client::cache_process_attribute_types(game, data, msg_size);
			break;
		case MsgId::ResponseInitPlayer:
			NetworkMessageHandlers::init_player_response_handler(game, data, msg_size);
			break;

		case MsgId::ResponseInitData:
			NetworkMessageHandlers::init_data_response_handler(game, data, msg_size);
			break;

		case MsgId::CommandCheckConnection:
		{
			const auto* pkt = hb::net::PacketCast<hb::net::PacketCommandCheckConnection>(data, msg_size);
			if (!pkt) return;
			uint32_t recv_time = game->m_last_net_recv_time;   // this packet's arrival, stamped on the network thread
			if (recv_time == 0) recv_time = GameClock::get_time_ms();
			if (recv_time >= pkt->time_ms)
			{
				game->m_latency_ms = static_cast<int>(recv_time - pkt->time_ms);
			}
		}
		break;

		case MsgId::ResponseServerTime:
		{
			const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseServerTime>(data, msg_size);
			if (!pkt) return;
			uint32_t recv_time = game->m_last_net_recv_time;   // the same receive stamp the ping uses
			if (recv_time == 0) recv_time = GameClock::get_time_ms();
			const uint32_t sent_time = pkt->token;
			const uint64_t server_unix_ms = pkt->server_unix_ms;
			game->m_server_clock.on_sample(server_unix_ms, sent_time, recv_time);
		}
		break;
		}
	}
}
