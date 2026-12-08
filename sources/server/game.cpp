// game.cpp: implementation of the CGame class.

#include "common_types.h"
#include "build_flags.h"
#include "game.h"
#include "admin_level.h"
#include "server_perf.h"
#include "string_compat.h"
#include "time_utils.h"
#include <filesystem>
#include <algorithm>
#include <array>
#include <bitset>
#include <cctype>
#include <cstdlib>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <span>
#include <fstream>
#include <iterator>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include "login_server.h"
#include "refusal_log.h"
#include "unsaved_sessions.h"
#include "wire_text.h"
#include "entity_manager.h"
#include "fishing_manager.h"
#include "mining_manager.h"
#include "db/player_store.h"
#include "operator_store.h"
#include "db/world_loaders.h"
#include "db/map_loaders.h"
#include "db/logistics_log.h"
#include "db/world_content.h"
#include "formula_files.h"
#include "packet/shared_packets.h"
#include "sha256.h"
#include "shared_calculations.h"
#include "balance_constants.h"
#include "game/action/action_def.h"
#include "game/action/action_timing.h"
#include "action/action_pipeline.h"
#include "action/health.h"
#include "action/motion_reply.h"
#include "action/reactions.h"
#include "item/item_attributes.h"
#include "object_id_range.h"
#include "direction_helpers.h"
#include "game_chat_command.h"
#include "crafting_manager.h"
#include "quest_manager.h"
#include "guild_manager.h"
#include "delay_event_manager.h"
#include "dynamic_object_manager.h"
#include "loot_manager.h"
#include "combat_manager.h"
#include "entity_stream.h"
#include "item_manager.h"
#include "chat_handler.h"
#include "world_clock.h"
#include "shop_handler.h"
#include "player_modes.h"
#include "packet_guard.h"
#include "notify_sender.h"
#include "client_common_handler.h"
#include "config_reload.h"
#include "player_session.h"
#include "notice_manager.h"
#include "special_event.h"
#include "map_data_compose.h"
#include "magic_manager.h"
#include "skill_manager.h"
#include "war_manager.h"
#include "status_effect_manager.h"
#include "regen_manager.h"
#include "log.h"
#include "server_log_channels.h"
#include "map.h"
#include "force_recall.h"
#include "connection_monitor.h"
#include "server_config.h"
#include "action/action_handlers.h"
#include "init_data.h"
#include "random_util.h"
#include "event_broadcast.h"
#include "player_stats.h"
#include "server_command.h"
#include "player_progression.h"
#include "config_distribution.h"
#include "player_persistence.h"
#include "teleport_handler.h"
#include "msg_dispatch.h"
#include "game_boot.h"
#include "game_timer.h"

using namespace hb::shared::net;

using hb::log_channel;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::server::npc;
using namespace hb::server::skill;
using namespace hb::server::msg;
namespace smap = hb::server::map;
namespace squest = hb::server::quest;
namespace sdelay = hb::server::delay_event;
namespace sock = hb::shared::net::socket;
namespace dynamic_object = hb::shared::dynamic_object;
namespace health = hb::server::action::health;
namespace hp_cause = hb::server::action::hp_cause;

using namespace hb::shared::action;
using namespace hb::shared::direction;

using namespace hb::shared::item;

class CDebugWindow* DbgWnd;

extern char	G_cData50000[50000];




CGame::CGame()
{

	m_is_game_started = false;
	g_login = new LoginServer;

	hb::server::game_boot::construct_set_defaults(*this);

	hb::server::game_boot::construct_clear_lists(*this);

	hb::server::game_boot::construct_create_managers(*this);

	hb::server::game_boot::construct_clear_config_lists(*this);

	hb::server::game_boot::construct_reset_counters(*this);

	for(int i = 0; i < MaxClientLoginSock; i++)
		_lclients[i] = nullptr;

	m_party_manager = new class PartyManager(this);

	m_unsaved_sessions = hb::server::player_persistence::make_unsaved_sessions(*this);
}

CGame::~CGame()
{

	for(int i = 0; i < MaxClientLoginSock; i++)
	{
		if (_lclients[i])
		{
			delete _lclients[i];
			_lclients[i] = nullptr;
		}
	}

	delete m_party_manager;

	if (m_entity_manager != NULL) {
		delete m_entity_manager;
		m_entity_manager = NULL;
	}

	if (m_fishing_manager != nullptr) {
		delete m_fishing_manager;
		m_fishing_manager = nullptr;
	}
	if (m_mining_manager != nullptr) {
		delete m_mining_manager;
		m_mining_manager = nullptr;
	}
	if (m_crafting_manager != nullptr) {
		delete m_crafting_manager;
		m_crafting_manager = nullptr;
	}
	if (m_quest_manager != nullptr) {
		delete m_quest_manager;
		m_quest_manager = nullptr;
	}
	if (m_guild_manager != nullptr) {
		delete m_guild_manager;
		m_guild_manager = nullptr;
	}
	if (m_delay_event_manager != nullptr) {
		m_delay_event_manager->cleanup_arrays();
		delete m_delay_event_manager;
		m_delay_event_manager = nullptr;
	}
	if (m_dynamic_object_manager != nullptr) {
		m_dynamic_object_manager->cleanup_arrays();
		delete m_dynamic_object_manager;
		m_dynamic_object_manager = nullptr;
	}
	if (m_loot_manager != nullptr) {
		delete m_loot_manager;
		m_loot_manager = nullptr;
	}
	if (m_combat_manager != nullptr) {
		delete m_combat_manager;
	delete m_item_manager;
	delete m_magic_manager;
	delete m_skill_manager;
	delete m_war_manager;
	delete m_status_effect_manager;
		m_combat_manager = nullptr;
	}
}

bool CGame::init()
{
	uint32_t time = GameClock::GetTimeMS();


	hb::logger::log("Initializing game server");

	hb::server::action::install_core_listeners();

	hb::server::game_boot::boot_release_world_lists(*this);

	hb::server::game_boot::boot_reset_construction_schedule(*this);

	hb::server::game_boot::boot_clear_content_lists(*this);

	hb::server::game_boot::boot_reset_crusade_and_banned(*this);

	hb::server::game_boot::boot_reset_counters(*this, time);


	if (!hb::server::game_boot::boot_load_server_config(*this)) return false;

	if (!hb::server::game_boot::boot_load_formulas(*this)) return false;

	if (!hb::server::game_boot::boot_load_operator_tables(*this)) return false;

	// The static content: world.db, through database_set's world connection
	hb::server::db::content_source configDb = hb::server::db::open_world_content();
	if (!configDb) {
		hb::logger::error("Cannot start server: game content unavailable");
		return false;
	}
	const std::string& configDbPath = hb::server::db::world_content_file();
	hb::logger::log("Loading game data from {}", configDbPath);

	if (!hb::server::game_boot::boot_load_scaling_and_levels(*this, configDb, configDbPath)) return false;

	hb::server::game_boot::boot_reset_runtime_state(*this, time);

	if (!hb::server::game_boot::boot_load_item_and_build_configs(*this, configDb)) return false;

	if (!hb::server::game_boot::boot_load_npc_and_drop_configs(*this, configDb)) return false;

	if (!hb::server::game_boot::boot_load_magic_skill_quest_configs(*this, configDb)) return false;

	hb::server::game_boot::boot_log_content_counts(*this);

	hb::server::game_boot::boot_load_optional_content(*this, configDb, time);

	if (!hb::server::game_boot::boot_load_active_maps(*this, configDb)) return false;

	hb::server::game_boot::boot_load_map_configs(*this, configDb);

	hb::server::config_distribution::compute_config_hashes(*this);

	return true;
}

void CGame::delete_client(int client_h, bool save, bool notify, bool count_logout, bool force_close_conn)
{
	if (m_client_list[client_h] == 0) return;
	hb::server::player_session::delete_client_leave_world(*this, client_h, notify);

	using hb::server::db::save_result;
	save_result saved = save_result::saved;
	if ((save) && (m_client_list[client_h]->m_is_on_server_change == false)) {
		hb::server::player_session::delete_client_relocate(*this, client_h, force_close_conn);
		hb::server::player_session::delete_client_leave_fight_map(*this, client_h);
		hb::server::player_session::delete_client_party_exit_on_save(*this, client_h);
		m_client_list[client_h]->m_saved_rows.verify_next();
		saved = g_login->save_player_data(*m_client_list[client_h]);
	}
	else {
		hb::server::player_session::delete_client_party_exit_on_detach(*this, client_h);
	}

	hb::server::player_session::delete_client_clear_party_slot(*this, client_h);

	m_total_clients--;

	std::unique_ptr<CClient> session(m_client_list[client_h]);
	m_client_list[client_h] = nullptr;

	hb::server::player_stats::remove_client_short_cut(*this, client_h);

	if (saved == save_result::saved) {
		// ~CClient ends the socket's async work (close_async, HH-0178)
		m_unsaved_sessions->note_gone(session->m_account_name);
		return;
	}

	// Its rows are older than what it has: the account stays out until the data is saved (HH-0505)
	session->m_socket->close_async();
	session->m_socket.reset();
	hb::server::login::drop_game_entries(*this, session->m_account_name);
	m_unsaved_sessions->park(std::move(session), saved, std::chrono::steady_clock::now());
}

void CGame::game_process()
{
	using perf_clock = hb::server::perf::tick_perf::clock;
	hb::server::perf::tick_perf& perf = hb::server::perf::server_tick_perf();

	const perf_clock::time_point npc_start = perf_clock::now();
	const int npcs_visited = m_entity_manager->npc_process();
	const perf_clock::time_point msg_start = perf_clock::now();
	hb::server::msg_dispatch::msg_process(*this);
	const perf_clock::time_point recall_start = perf_clock::now();
	hb::server::force_recall::force_recall_process(*this);
	const perf_clock::time_point end = perf_clock::now();

	perf.add_npc(msg_start - npc_start);
	perf.add_msg(recall_start - msg_start);
	perf.add_recall(end - recall_start);
	perf.add_npc_visits(npcs_visited, m_entity_manager->get_active_entity_count());
}

void CGame::send_notify_msg(int from_h, int to_h, uint16_t msg_type, uint32_t v1, uint64_t v2, uint32_t v3, const char* string, uint32_t v4, uint32_t v5, uint32_t v6, uint32_t v7, uint32_t v8, uint32_t v9, const char* string2)
{
	int ret = 0;

	if (m_client_list[to_h] == 0) return;

	switch (msg_type) {
	case Notify::LevelUpPoints:
	case Notify::SpellInterrupted:
	case Notify::EnemyKills:
	case Notify::Contribution:
	case Notify::SpecialAbilityStatus:
	case Notify::DamageMove:
	case Notify::DownSkillIndexSet:
	case Notify::SuperAttackLeft:
	case Notify::SafeAttackMode:
	case Notify::RewardGold:
	case Notify::Hunger:
	case Notify::SkillUsingEnd:
	case Notify::MagicEffectOff:
	case Notify::MagicEffectOn:
	case Notify::Skill:
	case Notify::EnemyKillReward:
	case Notify::PkCaptured:
	case Notify::PkPenalty:
	case Notify::TravelerLimitedLevel:
	case Notify::Exp:
	case Notify::Hp:
	case Notify::Mp:
	case Notify::Sp:
	case Notify::StateChangeFailed:
	case Notify::SettingFailed:
	case Notify::ForceMasteryRefresh:
	case Notify::StateChangeSuccess:
	case Notify::ForceStatRefresh:
	case Notify::SettingSuccess:
	case Notify::LevelUp:
		ret = hb::server::notify_sender::send_stats_notify(*this, from_h, to_h, msg_type, v1, v2, v3, string, v4, v5, v6, v7, v8, v9, string2);
		break;

	case Notify::CurDurability:
	case Notify::SlateStatus:
	case Notify::SlateCreateFail:
	case Notify::SlateCreateSuccess:
	case Notify::ItemUpgradeFail:
	case Notify::GizonItemUpgradeLeft:
	case Notify::BuildItemSuccess:
	case Notify::BuildItemFail:
	case Notify::ItemColorChange:
	case Notify::NoMoreCrusadeStructure:
	case Notify::ExchangeItemComplete:
	case Notify::cancel_exchange_item:
	case Notify::ItemPosList:
	case Notify::CraftingFail:
	case Notify::CraftingSuccess:
	case Notify::PortionSuccess:
	case Notify::LowPortionSkill:
	case Notify::PortionFail:
	case Notify::NoMatchingPortion:
	case Notify::ItemSold:
	case Notify::ItemRepaired:
	case Notify::RepairItemPrice:
	case Notify::SellItemPrice:
	case Notify::CannotRepairItem:
	case Notify::CannotSellItem:
	case Notify::set_item_count:
	case Notify::ItemDepletedEraseItem:
	case Notify::DropItemFinEraseItem:
	case Notify::CannotGiveItem:
	case Notify::GiveItemFinEraseItem:
	case Notify::RepairAllPrices:
	case Notify::ItemReleased:
	case Notify::ItemDurabilityEnd:
	case Notify::AngelFailed:
		ret = hb::server::notify_sender::send_items_notify(*this, from_h, to_h, msg_type, v1, v2, v3, string, v4, v5, v6, v7, v8, v9, string2);
		break;

	case Notify::HeldenianCount:
	case Notify::NoMoreAgriculture:
	case Notify::AgricultureSkillLimit:
	case Notify::AgricultureNoArea:
	case Notify::SpawnEvent:
	case Notify::ApocGateOpen:
	case Notify::AbaddonKilled:
	case Notify::ApocForceRecallPlayers:
	case Notify::ApocGateStartMsg:
	case Notify::ApocGateEndMsg:
	case Notify::NoRecall:
	case Notify::TeleportApproved:
	case Notify::TeleportRejected:
	case Notify::Unknown0BE8:
	case Notify::HeldenianTeleport:
	case Notify::HeldenianEnd:
	case Notify::ResurrectPlayer:
	case Notify::SlateExp:
	case Notify::SlateMana:
	case Notify::SlateInvincible:
	case Notify::ChangePlayMode:
	case Notify::cannot_construct:
	case Notify::meteor_strike_coming:
	case Notify::MeteorStrikeHit:
	case Notify::ForceDisconn:
	case Notify::QuestCompleted:
	case Notify::QuestAborted:
	case Notify::EnergySphereCreated:
	case Notify::NotFlagSpot:
	case Notify::ConstructionPoint:
	case Notify::HeldenianStart:
	case Notify::WhetherChange:
	case Notify::EnergySphereGoalIn:
	case Notify::TimeChange:
	case Notify::ToBeRecalled:
	case Notify::ShowMap:
	case Notify::ServerChange:
		ret = hb::server::notify_sender::send_world_notify(*this, from_h, to_h, msg_type, v1, v2, v3, string, v4, v5, v6, v7, v8, v9, string2);
		break;

	case Notify::QuestCounter:
	case Notify::Party:
	case Notify::QuestContents:
	case Notify::NpcTalk:
	case Notify::QueryJoinParty:
	case Notify::WhisperModeOn:
		ret = hb::server::notify_sender::send_social_notify(*this, from_h, to_h, msg_type, v1, v2, v3, string, v4, v5, v6, v7, v8, v9, string2);
		break;

	default:
	{
		// An id with no arm here sends nothing; say so once per id, so a missing arm is visible (HH-0277).
		static std::bitset<std::numeric_limits<uint16_t>::max() + 1> reported;
		if (!reported.test(msg_type))
		{
			reported.set(msg_type);
			hb::logger::warn("send_notify_msg: no arm for notify 0x{:04X}, nothing sent (further ones not logged)",
				msg_type);
		}
		break;
	}
	}

	switch (ret) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		return;
	}
}


void CGame::quit()
{
	



	for(int i = 0; i < MaxClients; i++)
		if (m_client_list[i] != 0) delete m_client_list[i];

	// NPCs are not deleted here: m_npc_list aliases CEntityManager's array and
	// ~CEntityManager (run from ~CGame) deletes them. Deleting them here too was
	// a double delete that crashed shutdown (HH-0155).

	for(int i = 0; i < MaxMaps; i++)
		if (m_map_list[i] != 0) delete m_map_list[i];

	for(int i = 0; i < MaxItemTypes; i++)
		if (m_item_config_list[i] != 0) delete m_item_config_list[i];

	for(int i = 0; i < MaxNpcTypes; i++)
		if (m_npc_config_list[i] != 0) delete m_npc_config_list[i];

	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++)
		if (m_magic_config_list[i] != 0) delete m_magic_config_list[i];

	for(int i = 0; i < hb::shared::limits::MaxSkillType; i++)
		if (m_skill_config_list[i] != 0) delete m_skill_config_list[i];


	for(int i = 0; i < hb::shared::limits::MaxBuildItems; i++)
		if (m_build_item_list[i] != 0) delete m_build_item_list[i];

	if (m_notice_data != 0) delete m_notice_data;

}

LoginClient::~LoginClient()
{
	if (sock)
		delete sock;
}






void CGame::on_timer(char type)
{
	uint32_t time;

	time = GameClock::GetTimeMS();


	hb::server::game_timer::timer_clock_tick(*this, time);
	if (!hb::server::game_timer::timer_delay_events(*this, time)) return;

	hb::server::game_timer::timer_world_processors(*this, time);

	hb::server::game_timer::timer_spawns(*this, time);

	hb::server::game_timer::timer_fishing_and_war(*this, time);

	hb::server::game_timer::timer_weather(*this, time);

	hb::server::game_timer::timer_equip_validation(*this, time);

	if ((m_heldenian_running) && (m_is_heldenian_mode)) {
		m_war_manager->set_heldenian_mode();
	}
	hb::server::game_timer::timer_scheduled_shutdown(*this, time);

	hb::server::game_timer::timer_exit_sequence(*this, time);

	hb::server::game_timer::timer_map_sector(*this, time);
}

void CGame::on_start_game_signal()
{
	// The event schedule comes from server.json (events.*, applied by apply_server_config)
	bool loaded_crusade = false;
	{
		hb::server::db::content_source configDb = hb::server::db::open_world_content();
		if (configDb && has_game_config_rows(configDb, "crusade_structures")) {
			loaded_crusade = load_crusade_config(configDb, this);
		}
	}

	if (!loaded_crusade) {
		hb::logger::error("Crusade configs missing in {}", hb::server::db::world_content_file());
	}

	m_war_manager->link_strike_point_map_index();

	m_war_manager->load_war_state();

	hb::logger::log("Game server activated");

	auto stats = count_account_stats();
	hb::logger::log("- Max level: {}, Max stat: {}, Stat/level: {}", m_max_level, m_max_stat_value, m_levelup_stat_gain);
	hb::logger::log("- Accounts: {}, Characters: {}", stats.accounts, stats.characters);
	for (const auto& [name, count] : stats.over_limit)
		hb::logger::warn("- Account '{}' has {} characters (limit: {})", name, count, hb::shared::limits::MaxCharactersPerAccount);

}
