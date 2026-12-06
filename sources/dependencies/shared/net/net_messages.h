#pragma once

#include <cstdint>
#include "build_flags.h"

// The network message ids, action types, notification codes and protocol constants client and server share.

namespace hb::shared::net
{

/// <summary>The basic confirm and reject msg_type values.</summary>
/// <tags>protocol, confirm, reject</tags>
namespace MsgType
{
	enum : uint16_t
	{
		Confirm                                 = 0x0F14,
		Reject                                  = 0x0F15,
	};
}

/// <summary>The top-level message ids (PacketHeader.msg_id).</summary>
/// <tags>protocol, message id</tags>
namespace MsgId
{
	enum : uint32_t
	{
		RequestInitPlayer                       = 0x05040205,
		ResponseInitPlayer                      = 0x05040206,
		RequestInitData                         = 0x05080404,
		ResponseInitData                        = 0x05080405,
		CommandMotion                           = 0x0FA314D5,
		ResponseMotion                          = 0x0FA314D6,
		EntityUpdates                           = 0x0FA314DA, // every player and creature update, batched (packet_entity.h)
		EventCommon                             = 0x0FA314DB,
		CommandCommon                           = 0x0FA314DC,
		Notify                                  = 0x0FA314D0,
		ItemConfigContents                      = 0x0FA314D9,
		MagicConfigContents                     = 0x0FA314E0,
		SkillConfigContents                     = 0x0FA314E1,
		NpcConfigContents                       = 0x0FA314E4,
		BalanceConfigContents                   = 0x0FA314E7,
		ColorPaletteConfigContents              = 0x0FA314E9,
		AttributeTypeConfigContents             = 0x0FA314EA,
		RecipeConfigContents                    = 0x0FA314EB,
		LocalizationConfigContents              = 0x0FA314EC,
		RequestConfigData                       = 0x0FA314E3,
		NotifyConfigReload                      = 0x0FA314E5,
		ServerConfigUpdate                      = 0x0FA314E8,
		PlayerItemListContents                  = 0x0FA314DD,
		PlayerCharacterContents                 = 0x0FA40000,
		CommandCheckConnection                  = 0x03203203,
		CommandChatMsg                          = 0x03203204,
		RequestServerTime                       = 0x03203205,
		ResponseServerTime                      = 0x03203206,
		request_login                            = 0x0FC94201,
		RequestCreateNewAccount                 = 0x0FC94202,
		RequestCreateNewCharacter               = 0x0FC94204,
		request_enter_game                        = 0x0FC94205,
		RequestDeleteCharacter                  = 0x0FC94207,
		RequestCivilRight                       = 0x0FC9420E,
		ResponseCivilRight                      = 0x0FC9420F,
		RequestChangePassword                   = 0x0FC94210,
		RequestResurrectAnswer                  = 0x0FC94216, // PacketRequestAnswer: the answer to a resurrection offer
		// Every login-server reply but VersionMismatch and ClockSkew, whose framing a protocol 4 client still reads;
		// msg_type is the LogResMsg or EnterGameRes code.
		ResponseLog                             = 0x0FC94203,
		RequestAngel                            = 0x0FC9421E,
		RequestRetrieveItem                     = 0x0DF30751,
		ResponseRetrieveItem                    = 0x0DF30752,
		// The teleport ids, one name per direction. 0x0EA03203 is RequestTeleportAuth (client to server) and
		// ResponseTeleportList (server to client).
		RequestTeleport                         = 0x0EA03201, // client to server
		RequestTeleportList                     = 0x0EA03202, // client to server
		RequestTeleportAuth                     = 0x0EA03203, // client to server
		ResponseTeleportList                    = 0x0EA03203, // server to client (same value as RequestTeleportAuth)
		RequestChargedTeleport                  = 0x0EA03204, // client to server
		ResponseChargedTeleport                 = 0x0EA03205, // server to client
		RequestHeldenianTpList                  = 0x0EA03206, // client to server
		ResponseHeldenianTpList                 = 0x0EA03207, // server to client
		RequestHeldenianTp                      = 0x0EA03208, // client to server: PacketRequestTeleportId, the list entry's index
		RequestHeldenianScroll                  = 0x3D001244, // client to server: PacketRequestHeldenianScroll
		LevelUpSettings                        = 0x11A01000,
		DynamicObject                           = 0x12A01001,
		RequestSetItemPos                       = 0x180ACE0A,
		ResponseNoticement                      = 0x220B2F01,
		RequestRestart                          = 0x28010EEE,
		RequestSellItemList                     = 0x2900AD30,
		StateChangePoint                        = 0x11A01001,
	};
}

/// <summary>The msg_type of the server's EventCommon messages (server to client).</summary>
/// <tags>protocol, event common</tags>
namespace CommonEvent
{
	enum : uint16_t
	{
		ItemDrop                                = 0x0A01, // also a request type (CommonType::ItemDrop), same value
		SetItem                                 = 0x0A0C, // event only
		Magic                                   = 0x0A0D, // also a request type (CommonType::Magic), same value
	};
}

/// <summary>The msg_type of the client's CommandCommon requests (client to server); the server's EventCommon types are in CommonEvent.</summary>
/// <tags>protocol, command common, request</tags>
namespace CommonType
{
	enum : uint16_t
	{
		ItemDrop                                = 0x0A01, // also an event type (CommonEvent::ItemDrop), same value
		equip_item                               = 0x0A02,
		ReqPurchaseItem                         = 0x0A04,
		GiveItemToChar                          = 0x0A05,
		ReleaseItem                             = 0x0A0A,
		ToggleCombatMode                        = 0x0A0B,
		Magic                                   = 0x0A0D, // also an event type (CommonEvent::Magic), same value
		ReqStudyMagic                           = 0x0A0E,
		ReqGetRewardMoney                       = 0x0A10,
		ReqUseItem                              = 0x0A11,
		ReqUseSkill                             = 0x0A12,
		ReqSellItem                             = 0x0A13,
		ReqRepairItem                           = 0x0A14,
		ReqSellItemConfirm                      = 0x0A15,
		ReqRepairItemConfirm                    = 0x0A16,
		ReqGetFishThisTime                      = 0x0A17,
		ToggleSafeAttackMode                    = 0x0A18,
		ReqCreatePortion                        = 0x0A19,
		TalkToNpc                               = 0x0A1A,
		ReqSetDownSkillIndex                    = 0x0A1B,
		ReqGetOccupyFlag                        = 0x0A1C,
		ReqGetHeroMantle                        = 0x0A1D,
		ExchangeItemToChar                      = 0x0A1E,
		set_exchange_item                         = 0x0A1F,
		confirm_exchange_item                     = 0x0A20,
		cancel_exchange_item                      = 0x0A21,
		QuestAccepted                           = 0x0A22,
		BuildItem                               = 0x0A23,
		GetMagicAbility                         = 0x0A24,
		CraftItem                               = 0x0A28,
		RequestAcceptJoinParty                  = 0x0A30,
		RequestPartyInvite                      = 0x0A32, // PacketRequestPartyInvite
		RequestPartyLeave                       = 0x0A33, // header-only
		RequestPartyMembers                     = 0x0A34, // header-only
		RequestActivateSpecAbility              = 0x0A40,
		RequestCancelQuest                      = 0x0A50,
		RequestSelectCrusadeDuty                = 0x0A51,
		RequestMapStatus                        = 0x0A52,
		SummonWarUnit                           = 0x0A56,
		UpgradeItem                             = 0x0A58,
		RequestHuntMode                         = 0x0A60,
		ReqCreateSlate                          = 0x0A61,
#ifdef TESTER_ONLY
		TesterAction                            = 0x0A76,
		TesterItemSearch                        = 0x0A77,
		TesterCreateItem                        = 0x0A78,
		TesterMapList                           = 0x0A79,
#endif // TESTER_ONLY
		ReqRepairAll                            = 0x0F10,
		ReqRepairAllConfirm                     = 0x0F13,
	};
}

/// <summary>The msg_type of the server's Notify messages (server to client).</summary>
/// <tags>protocol, notify</tags>
namespace Notify
{
	enum : uint16_t
	{
		ItemObtained                            = 0x0B01,
		CannotCarryMoreItem                     = 0x0B05,
		ItemPurchased                           = 0x0B06,
		Hp                                      = 0x0B07,
		NotEnoughGold                           = 0x0B08,
		Killed                                  = 0x0B09,
		Exp                                     = 0x0B0A,
		MagicStudySuccess                       = 0x0B10,
		MagicStudyFail                          = 0x0B11,
		SkillTrainSuccess                       = 0x0B12,
		Mp                                      = 0x0B14,
		Sp                                      = 0x0B15,
		LevelUp                                 = 0x0B16,
		ItemDurabilityEnd                       = 0x0B17,
		ItemToBank                              = 0x0B19,
		PkPenalty                               = 0x0B1A,
		PkCaptured                              = 0x0B1B,
		EnemyKillReward                         = 0x0B1C,
		GiveItemFinEraseItem                    = 0x0B1D,
		DropItemFinEraseItem                    = 0x0B1F,
		ItemDepletedEraseItem                   = 0x0B20,
		Skill                                   = 0x0B23,
		ServerChange                            = 0x0B24,
		set_item_count                            = 0x0B25,
		CannotItemToBank                        = 0x0B26, // Reserved since protocol 11
		MagicEffectOn                           = 0x0B27,
		MagicEffectOff                          = 0x0B28,
		SkillUsingEnd                           = 0x0B2A,
		ShowMap                                 = 0x0B2B,
		CannotSellItem                          = 0x0B2C,
		SellItemPrice                           = 0x0B2D,
		CannotRepairItem                        = 0x0B2E,
		RepairItemPrice                         = 0x0B2F,
		ItemRepaired                            = 0x0B30,
		ItemSold                                = 0x0B31,
		PlayerNotOnGame                         = 0x0B34,
		WhisperModeOn                           = 0x0B35,
		WhisperModeOff                          = 0x0B36,
		TravelerLimitedLevel                    = 0x0B38,
		Hunger                                  = 0x0B39,
		ToBeRecalled                            = 0x0B40, // Server dispatch only; sent as keyed NoticeMsg.
		TimeChange                              = 0x0B41,
		NoticeMsg                               = 0x0B46,
		EventFishMode                           = 0x0B47,
		FishChance                              = 0x0B48,
		FishSuccess                             = 0x0B4A,
		FishFail                                = 0x0B4B,
		FishCanceled                            = 0x0B4C,
		WhetherChange                           = 0x0B4D,
		// 0x0B4E reserved (former shutdown dialog packet).
		RewardGold                              = 0x0B4F,
		SafeAttackMode                          = 0x0B51,
		SuperAttackLeft                         = 0x0B52,
		NoMatchingPortion                       = 0x0B53,
		LowPortionSkill                         = 0x0B54,
		PortionFail                             = 0x0B55,
		PortionSuccess                          = 0x0B56,
		NpcTalk                                 = 0x0B57,
		DownSkillIndexSet                       = 0x0B59,
		EnemyKills                              = 0x0B5A,
		ItemPosList                             = 0x0B5B,
		ItemReleased                            = 0x0B5C,
		NotFlagSpot                             = 0x0B5D,
		OpenExchangeWindow                      = 0x0B5E,
		set_exchange_item                         = 0x0B5F,
		cancel_exchange_item                      = 0x0B60,
		ExchangeItemComplete                    = 0x0B61,
		CannotGiveItem                          = 0x0B62,
		GiveItemFinCountChanged                 = 0x0B63, // Reserved since protocol 11
		DropItemFinCountChanged                 = 0x0B64, // Reserved since protocol 11
		ItemColorChange                         = 0x0B65,
		QuestContents                           = 0x0B66,
		QuestAborted                            = 0x0B67,
		QuestCompleted                          = 0x0B68,
		QuestReward                             = 0x0B69,
		BuildItemSuccess                        = 0x0B70,
		BuildItemFail                           = 0x0B71,
		DamageMove                              = 0x0B74,
		ForceDisconn                            = 0x0B75,
		QueryJoinParty                          = 0x0B81,
		EnergySphereCreated                     = 0x0B90, // Server dispatch only; sent as keyed NoticeMsg.
		EnergySphereGoalIn                      = 0x0B91,
		SpecialAbilityStatus                    = 0x0B93,
		Crusade                                 = 0x0B94,
		CrusadeResult                           = 0x0B96, // PacketNotifyCrusadeResult
		CrusadeContribution                     = 0x0B99, // PacketNotifyCrusadeContribution
		MapStatusNext                           = 0x0B97, // PacketNotifyCrusadeMapPage, every page (is_last marks the final one)
		meteor_strike_coming                      = 0x0B9B,
		MeteorStrikeHit                         = 0x0B9C,
		grand_magic_result                        = 0x0B9D,
		NoMoreCrusadeStructure                  = 0x0B9E,
		ConstructionPoint                       = 0x0B9F,
		cannot_construct                         = 0x0BA1,
		Party                                   = 0x0BA2, // PacketNotifyPartyResult
		ItemAttributeChange                     = 0x0BA3,
		GizonItemUpgradeLeft                    = 0x0BA4,
		GizoneItemChange                        = 0x0BA5,
		ItemUpgradeFail                         = 0x0BA8,
		ChangePlayMode                          = 0x0BA9,
		SpawnEvent                              = 0x0BAA,
		PartyMember                             = 0x0BAB, // PacketNotifyPartyMember
		PartyMembers                            = 0x0BAC, // PacketNotifyPartyMembers + names
		NoMoreAgriculture                       = 0x0BB0,
		AgricultureSkillLimit                   = 0x0BB1,
		AgricultureNoArea                       = 0x0BB2,
		SettingSuccess                          = 0x0BB3,
		SettingFailed                           = 0x0BB4,
		StateChangeSuccess                      = 0x0BB5,
		StateChangeFailed                       = 0x0BB6,
		SlateCreateSuccess                      = 0x0BC1,
		SlateCreateFail                         = 0x0BC2,
		NoRecall                                = 0x0BD1, // Server dispatch only; sent as keyed NoticeMsg.
		ApocGateStartMsg                        = 0x0BD2, // Server dispatch only; sent as keyed NoticeMsg.
		ApocGateEndMsg                          = 0x0BD3, // Server dispatch only; sent as keyed NoticeMsg.
		ApocGateOpen                            = 0x0BD4,
		AbaddonKilled                           = 0x0BD6, // Server dispatch only; sent as keyed NoticeMsg.
		ApocForceRecallPlayers                  = 0x0BD7,
		SlateInvincible                         = 0x0BD8,
		SlateMana                               = 0x0BD9,
		SlateExp                                = 0x0BE0,
		SlateStatus                             = 0x0BE1,
		QuestCounter                            = 0x0BE2,
		HeldenianTeleport                       = 0x0BE6,
		HeldenianEnd                            = 0x0BE7,
		Unknown0BE8                             = 0x0BE8,
		ResurrectPlayer                         = 0x0BE9,
		HeldenianStart                          = 0x0BEA,
		HeldenianCount                          = 0x0BEC,
		CraftingSuccess                         = 0x0BF0,
		CraftingFail                            = 0x0BF1,
		CurDurability                           = 0x0BF3,
		AngelFailed                             = 0x0BF4,
		SpellInterrupted                        = 0x0BF7,
		ItemObtainedBulk                        = 0x0BF8,
		TeleportApproved                        = 0x0BF9,
		LevelUpPoints                           = 0x0BFA,
		ForceStatRefresh                        = 0x0BFB,
		ForceMasteryRefresh                     = 0x0BFC,
		TeleportRejected                        = 0x0BFD, // PacketNotifyTeleportRejected: a refused teleport auth
		OnlineList                              = 0x0BFE, // PacketNotifyOnlineList + entries: one page of the /online list
		OnlineListDelta                         = 0x0BFF, // PacketNotifyOnlineListDelta: one player joined, left or changed
		SpectateBegin                           = 0x0C00, // PacketNotifySpectateBegin: a GM now watches this player (HH-0679)
		SpectateEnd                             = 0x0C01, // PacketNotifySpectateEnd: a spectate ended, or a /spectate was refused
		RepairAllPrices                         = 0x0F11,
		Contribution                            = 0x0A69,
#ifdef TESTER_ONLY
		TesterItemSearchResult                  = 0x0A6A,
		TesterMapListResult                     = 0x0A6B,
#endif // TESTER_ONLY
	};
}

/// <summary>The login server's reply codes.</summary>
/// <tags>login, reply, protocol</tags>
namespace LogResMsg
{
	enum : uint16_t
	{
		Confirm                                 = 0x0F14,
		PasswordMismatch                        = 0x0F16,
		NotExistingAccount                      = 0x0F17,
		NewAccountCreated                       = 0x0F18,
		NewAccountFailed                        = 0x0F19,
		NewCharacterCreated                     = 0x0F1C,
		NewCharacterFailed                      = 0x0F1D,
		CharacterDeleted                        = 0x0F1F,
		PasswordChangeSuccess                   = 0x0A00,
		PasswordChangeFail                      = 0x0A01,
		VersionMismatch                         = 0x0A08,
		// The build token's clock window is outside the server's tolerance; the reply is PacketLogClockSkew,
		// carrying the server's window, and the client re-signs once on a new connection.
		ClockSkew                               = 0x0A09,
	};
}

/// <summary>The enter-game message types.</summary>
/// <tags>login, enter game</tags>
namespace EnterGameMsg
{
	enum : uint16_t
	{
		New                                     = 0x0F1C,
		ChangingServer                          = 0x0F1E,
		NewToWlsButMls                          = 0x0F1F,
	};
}

/// <summary>The enter-game reply codes.</summary>
/// <tags>login, enter game, force login</tags>
/// <remarks>On AccountInUse the client offers the force-login prompt and, on yes, resends the enter-game request with force_login set (d-079).</remarks>
namespace EnterGameRes
{
	enum : uint16_t
	{
		AccountInUse                            = 0x0F20, // the account is already in the game
		Confirm                                 = 0x0F22,
	};
}

/// <summary>The reason byte of a failed login-server reply (PacketLogResult).</summary>
/// <tags>login, reason, failure</tags>
namespace login_fail_reason
{
	enum : uint8_t
	{
		none                                    = 0,
		name_taken                              = 1, // account or character name already exists
		invalid_name                            = 2,
		invalid_stats                           = 3, // character creation stats out of range
		invalid_class                           = 4,
		wrong_password                          = 5,
		passwords_differ                        = 6, // new password and its confirmation differ
		server_error                            = 7, // database or hashing failure
		invalid_password                        = 8, // a new password outside the rule (credential_rules.h)
		too_many_attempts                       = 9, // the address has no allowance left for now
		no_such_character                       = 10, // not a character of this account
		wrong_world                             = 11,
	};
}

/// <summary>Why a teleport auth was refused (PacketNotifyTeleportRejected).</summary>
/// <tags>teleport, rejected, recall</tags>
namespace teleport_reject_reason
{
	enum : uint8_t
	{
		unavailable                             = 1, // the player is in a waiting process
		recall_forbidden                        = 2, // a map that forbids recall
	};
}

/// <summary>Which side of a trade an offered item is on (PacketNotifyExchangeOffer).</summary>
/// <tags>exchange, trade</tags>
namespace exchange_side
{
	enum : uint8_t
	{
		mine                                    = 0,
		theirs                                  = 1,
	};
}

/// <summary>The outcome carried by PacketNotifyItemAttributes.</summary>
/// <tags>item, upgrade, attributes</tags>
namespace item_upgrade_result
{
	enum : uint8_t
	{
		none                                    = 0, // a plain attribute update
		success                                 = 1,
		failed                                  = 2,
	};
}

/// <summary>What a quest paid, the reward_kind of PacketNotifyQuestPrize.</summary>
/// <tags>quest, reward, experience</tags>
/// <remarks>Quest reward types -1 and -2 are experience; a positive type is an item id.</remarks>
namespace quest_reward_kind
{
	enum : uint8_t
	{
		none                                    = 0,
		item                                    = 1,
		experience                              = 2,
	};
}

/// <summary>The party event of PacketNotifyPartyResult and PacketNotifyPartyMember.</summary>
/// <tags>party</tags>
namespace party_event
{
	enum : uint8_t
	{
		create_result                           = 1,
		disbanded                               = 2,
		member_joined                           = 4, // PartyMember
		member_left                             = 6, // PartyMember
		already_in_party                        = 7,
		cleared                                 = 8,
	};
}

/// <summary>The stat ids for level-up point allocation.</summary>
/// <tags>stats, level up</tags>
namespace StatId
{
	enum : uint8_t
	{
		Str                                     = 0x01,
		Dex                                     = 0x02,
		Int                                     = 0x03,
		Vit                                     = 0x04,
		Mag                                     = 0x05,
		Chr                                     = 0x06,
	};
}

} // namespace hb::shared::net
