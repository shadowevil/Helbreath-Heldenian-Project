#include "msg_dispatch.h"
#include "game.h"
#include <cstddef>
#include <cstdint>
#include "network_msg.h"
#include "client.h"
#include "login_server.h"
#include "item_manager.h"
#include "war_manager.h"
#include "magic_manager.h"
#include "skill_manager.h"
#include "delay_event_manager.h"
#include "teleport_handler.h"
#include "player_session.h"
#include "player_progression.h"
#include "init_data.h"
#include "config_distribution.h"
#include "connection_monitor.h"
#include "chat_handler.h"
#include "shop_handler.h"
#include "packet_guard.h"
#include "action/action_pipeline.h"
#include "time_utils.h"
#include "refusal_log.h"
#include "log.h"
#include "server_log_channels.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <chrono>
#include <cstring>
#include "client_common_handler.h"
#include "spectate.h"

namespace hb::server::msg_dispatch
{

bool put_msg_queue(CGame& game, char cFrom, char* data, size_t msg_size, int index, char key, std::uint64_t connection_id)
{
	return game.m_msgQueue.push(cFrom, data, msg_size, index, key, connection_id);
}

bool get_msg_queue(CGame& game, char* pFrom, char* data, size_t* msg_size, int* index, char* key, std::uint64_t* connection_id)
{
	return game.m_msgQueue.pop(pFrom, data, msg_size, index, key, connection_id);
}

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::msg;
using hb::log_channel;

/// <summary>Caps the pre-init-data refusal warnings a peer can force on the game port.</summary>
static hb::server::refusal_log_limiter pre_init_data_refusal_log;

/// <summary>Caps the unknown login message lines a peer can force.</summary>
static hb::server::refusal_log_limiter unknown_login_message_log;

/// <summary>Handles RequestInitData: a second one on a connected client closes it (sniffer suspected); the first starts the init data.</summary>
static void handle_request_init_data(CGame& game, int client_h, char* data, size_t msg_size, char key, uint32_t time)
{
	if (game.m_client_list[client_h] == nullptr) return;
	if (game.packet_or_refuse<hb::net::PacketRequestInitDataHashes>(client_h, data, msg_size) == nullptr) return;
	if (game.m_client_list[client_h]->m_is_client_connected) {
		hb::logger::error("Client '{}' connection closed, sniffer suspected", game.m_client_list[client_h]->m_char_name);
		g_login->local_save_player_data(client_h);
		if ((time - game.m_game_time_2) > 3000) { // 3 segs
			game.m_client_list[client_h]->m_is_client_connected = false;
			hb::server::forced_logout::begin(game, client_h, hb::server::forced_logout::cause::own_fault, true);
		}
		return;
	}
	game.m_client_list[client_h]->m_is_client_connected = true;
	hb::server::init_data::request_init_data_handler(game, client_h, data, key, msg_size);
}

/// <summary>Handles RequestConfigData: at most one request per 30 s, then sends the config sets the packet asks for.</summary>
static void handle_request_config_data(CGame& game, int client_h, char* data, size_t msg_size, uint32_t time)
{
	const auto* reqPkt = game.packet_or_refuse<hb::net::PacketRequestConfigData>(client_h, data, msg_size);
	if (!reqPkt) return;
	if (!hb::server::config_distribution::accept_localization_language(game, client_h, reqPkt->localization_language)) return;
	const uint32_t last_request = game.m_client_list[client_h]->m_last_config_request_time;
	if (last_request != 0 && time - last_request < 30000) return;   // 0: none yet, also on a server up for less than 30 s
	game.m_client_list[client_h]->m_last_config_request_time = time;
	if (reqPkt->request_items)   game.m_item_manager->send_client_item_configs(client_h);
	if (reqPkt->request_magic)   game.m_magic_manager->send_client_magic_configs(client_h);
	if (reqPkt->request_skills)  game.m_skill_manager->send_client_skill_configs(client_h);
	if (reqPkt->request_npcs)    hb::server::config_distribution::send_client_npc_configs(game, client_h);
	if (reqPkt->request_balance) hb::server::config_distribution::send_client_balance_config(game, client_h);
	if (reqPkt->request_color_palette) hb::server::config_distribution::send_client_color_palette(game, client_h);
	if (reqPkt->request_attribute_types) hb::server::config_distribution::send_client_attribute_types(game, client_h);
	if (reqPkt->request_recipes) hb::server::config_distribution::send_client_recipe_configs(game, client_h);
	if (reqPkt->request_localization) hb::server::config_distribution::send_client_localization(game, client_h);
}

/// <summary>Handles one message from a game client: the stale-slot, header, init-data and message-id checks, then its handler.</summary>
static void process_client_message(CGame& game, int client_h, char* data, size_t msg_size, char key, std::uint64_t connection_id, uint32_t time)
{
	// Sent by an earlier connection whose slot a new client now holds (HH-0180): drop it before it touches
	// the new client, its timeout tracking included
	if (game.m_client_list[client_h] == nullptr || game.m_client_list[client_h]->m_connection_id != connection_id) return;

	game.m_client_list[client_h]->m_time = time;

	// data is always m_msg_buffer, so only the received size tells a real header from the previous message's
	// bytes still in the buffer: a message with an empty body arrives with size 0 (HH-0210)
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
	if (!header)
	{
		game.m_client_list[client_h]->m_last_msg_id = 0;
		game.m_client_list[client_h]->m_last_msg_size = msg_size;
		hb::server::packet_guard::refuse_short_packet(game, client_h, data, msg_size, sizeof(hb::net::PacketHeader));
		return;
	}

	game.m_client_list[client_h]->m_last_msg_id = header->msg_id;
	game.m_client_list[client_h]->m_last_msg_time = time;
	game.m_client_list[client_h]->m_last_msg_size = msg_size;

	// A spectating GM controls nothing (HH-0679): only the pings and /spectate pass
	if (!hb::server::spectate::admits(game, client_h, data, msg_size)) return;

	// Update AFK activity timer for all messages except keepalive and chat
	// (chat is handled separately in chat_msg_handler to exclude whispers)
	if (header->msg_id != MsgId::CommandCheckConnection && header->msg_id != MsgId::RequestServerTime
		&& header->msg_id != MsgId::CommandChatMsg) {
		game.m_client_list[client_h]->m_afk_activity_time = time;
	}

	// While the server disconnects everybody nobody acts (d-119); chat and the pings still work
	if (game.m_on_exit_process && header->msg_id != MsgId::CommandChatMsg && header->msg_id != MsgId::CommandCheckConnection) return;

	// Gameplay waits for init data (HH-0281): until request_init_data_handler has run, the crusade and
	// Heldenian state, construction points and map position are those loaded from the database. The honest
	// client sends nothing else before ResponseInitData, so a refusal is dropped and logged, capped.
	if (!game.m_client_list[client_h]->m_is_init_data_sent && !hb::server::login::allowed_before_init_data(header->msg_id))
	{
		const hb::server::refusal_log_limiter::verdict logged =
			pre_init_data_refusal_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
			hb::logger::warn<log_channel::security>("{} further pre-init-data message(s) not logged", logged.suppressed);
		if (logged.log)
			hb::logger::warn<log_channel::security>("Message before init data dropped: 0x{:X} IP={} player={}",
				header->msg_id, game.m_client_list[client_h]->m_ip_address,
				hb::server::escape_log_text(game.m_client_list[client_h]->m_char_name));
		return;
	}

	switch (header->msg_id) {

	case MsgId::RequestAngel: // Angels by Snoopy...
		game.m_item_manager->get_angel_handler(client_h, data, msg_size);
		break;

	case MsgId::RequestResurrectAnswer:
	{
		const auto* req = game.packet_or_refuse<hb::net::PacketRequestAnswer>(client_h, data, msg_size);
		if (req == nullptr) break;
		hb::server::player_session::request_resurrect_player(game, client_h, req->accept != 0);
		break;
	}

	case MsgId::RequestSellItemList:
		game.m_item_manager->request_sell_item_list_handler(client_h, data, msg_size);
		break;

	case MsgId::RequestRestart:
		hb::server::player_session::request_restart_handler(game, client_h);
		break;

	case MsgId::RequestSetItemPos:
		game.m_item_manager->set_item_pos(client_h, data, msg_size);
		break;

	case MsgId::RequestRetrieveItem:
		game.m_item_manager->request_retrieve_item_handler(client_h, data, msg_size);
		break;

	case MsgId::RequestCivilRight:
		hb::server::player_progression::request_civil_right_handler(game, client_h, data);
		break;

	case MsgId::RequestTeleport:
	{
		// A client tile teleport must follow an approved RequestTeleportAuth (its enemy-town, force-recall,
		// tile and level tests) on the same tile (HH-0274). Server-made teleports call the handler directly.
		// An approval that ran late or that the player was moved away from is still answered (HH-0506).
		using hb::server::teleport_handler::teleport_claim;
		const teleport_claim claim = hb::server::teleport_handler::claim_teleport_approval(game.m_client_list[client_h]);
		if (claim == teleport_claim::approved)
			hb::server::teleport_handler::request_teleport_handler(game, client_h, data);
		else if (claim == teleport_claim::stale)
			hb::server::teleport_handler::decline_teleport_request(game, client_h);
		break;
	}

	case MsgId::RequestTeleportAuth:
		hb::server::teleport_handler::request_teleport_auth_handler(game, client_h, data);
		break;

	case MsgId::RequestInitPlayer:
		hb::server::login::request_init_player_handler(game, client_h, data, key, msg_size);
		break;

	case MsgId::RequestInitData:
		handle_request_init_data(game, client_h, data, msg_size, key, time);
		break;

	case MsgId::CommandCommon:
		hb::server::client_common_handler::dispatch(game, client_h, data, msg_size);
		break;

	case MsgId::CommandMotion:
		hb::server::action::client_motion_handler(game, client_h, data, msg_size);
		break;

	case MsgId::CommandCheckConnection:
		// Ping response already sent from I/O thread for accurate latency.
		// Still run handler for speedhack detection (skip duplicate send).
		hb::server::connection_monitor::check_connection_handler(game, client_h, data, msg_size, true);
		break;

	case MsgId::RequestServerTime:
		// Answered from the I/O thread; nothing left to do here.
		break;

	case MsgId::CommandChatMsg:
		hb::server::chat_handler::chat_msg_handler(game, client_h, data, msg_size);
		break;

	case MsgId::LevelUpSettings:
		hb::server::player_progression::level_up_settings_handler(game, client_h, data, msg_size);
		break;

	case MsgId::StateChangePoint:
		hb::server::player_progression::state_change_handler(game, client_h, data, msg_size);
		break;

	case MsgId::RequestHeldenianTpList:
		game.m_war_manager->request_heldenian_teleport(client_h, data, msg_size);
		break;

	case MsgId::RequestHeldenianTp:
		game.m_war_manager->request_heldenian_teleport_now(client_h, data, msg_size);
		break;

	case MsgId::RequestHeldenianScroll:
		game.m_war_manager->request_heldenian_scroll(client_h, data, msg_size);
		break;

	case MsgId::RequestTeleportList:
		// The city hall teleport menu asks for its list (HH-0280).
		game.m_teleport_list_manager.request_teleport_list_handler(client_h, data, msg_size);
		break;

	case MsgId::RequestChargedTeleport:
		game.m_teleport_list_manager.request_charged_teleport_handler(client_h, data, msg_size);
		break;

	case MSGID_REQUEST_SHOP_CONTENTS:
		hb::server::shop_handler::request_shop_contents_handler(game, client_h, data, msg_size);
		break;

	case MsgId::RequestConfigData:
		handle_request_config_data(game, client_h, data, msg_size, time);
		break;

	default:
		hb::server::packet_guard::log_unknown_message(game, client_h, header->msg_id);
		break;
	}
}

/// <summary>Handles one message from a login connection and closes that connection after it.</summary>
static void process_login_message(CGame& game, int client_h, char* data, size_t msg_size, std::uint64_t connection_id)
{
	// Sent by an earlier login connection whose slot a new one now holds (HH-0190): drop it, and do not
	// delete the new client below
	if (client_h < 0 || client_h >= hb::server::config::MaxClientLoginSock || game._lclients[client_h] == nullptr ||
		game._lclients[client_h]->connection_id != connection_id) return;

	// Its enter-game request is not answered yet (HH-0465): one message is all a login connection has
	if (game._lclients[client_h]->is_held) return;

	// As for a game client: the received size, not the buffer, says whether a header arrived (HH-0210). A
	// headerless message is not handled, but its connection is closed as every login message's is.
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
	if (!header)
	{
		g_login->refuse_short_request(client_h, "header", msg_size, sizeof(hb::net::PacketHeader));
		hb::server::login::delete_login_client(game, client_h);
		return;
	}

	switch (header->msg_id) {
	case MsgId::RequestCreateNewAccount:
		g_login->create_new_account(client_h, data, msg_size);
		break;
	case MsgId::request_login:
		g_login->request_login(client_h, data, msg_size);
		break;
	case MsgId::RequestCreateNewCharacter: //message from client
		g_login->response_character(client_h, data, msg_size);
		break;
	case MsgId::RequestDeleteCharacter:
		g_login->delete_character(client_h, data, msg_size);
		break;
	case MsgId::RequestChangePassword:
		g_login->change_password(client_h, data, msg_size);
		break;
	case MsgId::request_enter_game:
		g_login->request_enter_game(client_h, data, msg_size);
		break;
	default:
	{
		const hb::server::refusal_log_limiter::verdict logged = unknown_login_message_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
			hb::logger::warn<log_channel::security>("{} further unknown login message(s) not logged", logged.suppressed);
		if (logged.log)
			hb::logger::warn<log_channel::security>("Unknown login message: 0x{:X} from {}, disconnecting client", header->msg_id,
				(game._lclients[client_h] != nullptr) ? game._lclients[client_h]->ip : "?");
		break;
	}
	}
	if (game._lclients[client_h] != nullptr && game._lclients[client_h]->is_held) return;
	hb::server::login::delete_login_client(game, client_h);
}

void msg_process(CGame& game)
{
	char* data, cFrom, key;
	size_t    msg_size;
	int      client_h;
	std::uint64_t connection_id;
	uint32_t time = GameClock::GetTimeMS();

	std::memset(game.m_msg_buffer, 0, hb::shared::limits::MsgBufferSize + 1);
	data = (char*)game.m_msg_buffer;

	game.m_cur_msgs = 0;
	while (hb::server::msg_dispatch::get_msg_queue(game, &cFrom, data, &msg_size, &client_h, &key, &connection_id)) {

		game.m_cur_msgs++;
		if (game.m_cur_msgs > game.m_max_msgs) game.m_max_msgs = game.m_cur_msgs;

		switch (cFrom) {
		case Source::Client:
			process_client_message(game, client_h, data, msg_size, key, connection_id, time);
			break;

		case Source::LogServer:
			process_login_message(game, client_h, data, msg_size, connection_id);
			break;
		}

	}
}

} // namespace hb::server::msg_dispatch
