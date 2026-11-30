#include "server_command.h"
#include "server_console.h"
#include "cmd_help.h"
#include "cmd_show_chat.h"
#include "cmd_broadcast.h"
#include "cmd_give_item.h"
#include "cmd_reload.h"
#include "cmd_set_admin.h"
#include "cmd_set_cmd_level.h"
#include "cmd_save_all.h"
#include "cmd_shutdown.h"
#include "cmd_traffic.h"
#include "game.h"
#include <cstring>
#include <cstdio>
#include "string_compat.h"
#include "wire_text.h"
#include "db/text_copy.h"
#include "client.h"
#include "map.h"
#include "map_data_compose.h"
#include "entity_stream.h"
#include "player_modes.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include "packet/packet_helpers.h"
#include "admin_level.h"
#include "version.h"
#include <cstddef>
#include <cstdint>
#include <string_view>
#include "combat_manager.h"

ServerCommandManager& ServerCommandManager::get()
{
	static ServerCommandManager instance;
	return instance;
}

void ServerCommandManager::initialize(CGame* game)
{
	if (m_initialized)
		return;

	m_game = game;
	register_built_in_commands();
	m_initialized = true;
}

void ServerCommandManager::register_command(std::unique_ptr<ServerCommand> command)
{
	m_commands.push_back(std::move(command));
}

bool ServerCommandManager::process_command(const char* input)
{
	if (input == nullptr)
		return false;

	const char* p = input;
	while (*p == ' ' || *p == '\t')
		p++;

	if (*p == '\0')
		return false;

	const char* cmdStart = p;
	while (*p != '\0' && *p != ' ' && *p != '\t')
		p++;
	size_t cmdLen = p - cmdStart;

	while (*p == ' ' || *p == '\t')
		p++;
	const char* args = p;

	for (const auto& cmd : m_commands)
	{
		const char* cmdName = cmd->get_name();
		if (std::strlen(cmdName) == cmdLen && hb_strnicmp(cmdStart, cmdName, cmdLen) == 0)
		{
			cmd->execute(m_game, args);
			return true;
		}
	}

	hb::console::error("Unknown command: '{}'. Type 'help' for a list of commands.",
		std::string(cmdStart, cmdLen));
	return false;
}

void ServerCommandManager::register_built_in_commands()
{
	register_command(std::make_unique<CmdHelp>(m_commands));
	register_command(std::make_unique<CmdShowChat>());
	register_command(std::make_unique<CmdBroadcast>());
	register_command(std::make_unique<CmdGiveItem>());
	register_command(std::make_unique<CmdReload>());
	register_command(std::make_unique<CmdSetAdmin>());
	register_command(std::make_unique<CmdSetCmdLevel>());
	register_command(std::make_unique<CmdSaveAll>());
	register_command(std::make_unique<CmdShutdown>());
#ifdef DEF_CLAUDE_TESTING
	register_command(std::make_unique<CmdTraffic>());
#endif
}

namespace hb::server::admin
{

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
namespace sock = hb::shared::net::socket;

int find_admin_by_account(CGame& game, const char* account_name)
{
	if (account_name == nullptr) return -1;
	for (int i = 0; i < game.m_admin_count; i++) {
		if (hb_stricmp(game.m_admin_list[i].m_account_name, account_name) == 0)
			return i;
	}
	return -1;
}

int find_admin_by_char_name(CGame& game, const char* charName)
{
	if (charName == nullptr) return -1;
	for (int i = 0; i < game.m_admin_count; i++) {
		if (hb_stricmp(game.m_admin_list[i].m_char_name, charName) == 0)
			return i;
	}
	return -1;
}

bool is_client_admin(CGame& game, int client_h)
{
	if (client_h <= 0 || client_h >= MaxClients) return false;
	if (game.m_client_list[client_h] == nullptr) return false;
	return game.m_client_list[client_h]->m_admin_index != -1;
}

int get_command_required_level(const CGame& game, const char* cmdName)
{
	if (cmdName == nullptr) return hb::shared::admin::Administrator;
	auto it = game.m_command_permissions.find(cmdName);
	if (it != game.m_command_permissions.end())
		return it->second.admin_level;
	return hb::shared::admin::Administrator;
}

int find_client_by_name(const CGame& game, const char* name)
{
	if (name == nullptr) return 0;
	for (int i = 1; i < MaxClients; i++)
	{
		if (game.m_client_list[i] != nullptr && game.m_client_list[i]->m_is_init_complete)
		{
			if (hb_strnicmp(game.m_client_list[i]->m_char_name, name, hb::shared::limits::CharNameLen - 1) == 0)
				return i;
		}
	}
	return 0;
}

/// <summary>Returns the index of the map whose first 10 name bytes equal those of dest_map, or -1.</summary>
static int find_destination_map(CGame& game, const char* dest_map)
{
	int dest_map_index = -1;
	for (int i = 0; i < MaxMaps; i++)
	{
		if (game.m_map_list[i] != nullptr && memcmp(game.m_map_list[i]->m_name, dest_map, 10) == 0)
		{
			dest_map_index = i;
			break;
		}
	}
	return dest_map_index;
}

/// <summary>Takes the player off the old map, puts it on the destination and sets its status.</summary>
static void move_player_to_map(CGame& game, int client_h, int dest_map_index, short dest_x, short dest_y)
{
	game.m_combat_manager->remove_from_target(client_h, hb::shared::owner_class::Player);
	game.m_map_list[game.m_client_list[client_h]->m_map_index]->clear_owner(13, client_h, hb::shared::owner_class::Player,
		game.m_client_list[client_h]->m_x, game.m_client_list[client_h]->m_y);
	hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, MsgType::Reject, 0, 0, 0);

	game.m_client_list[client_h]->m_x = dest_x;
	game.m_client_list[client_h]->m_y = dest_y;
	game.m_client_list[client_h]->m_map_index = static_cast<char>(dest_map_index);
	std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));
	memcpy(game.m_client_list[client_h]->m_map_name, game.m_map_list[dest_map_index]->m_name, 10);

	// Always send full INITDATA — same pattern as request_teleport_handler RTH_NEXTSTEP.
	// Even same-map teleports need INITDATA so the client reinitializes its view.
	hb::server::player_modes::set_playing_status(game, client_h);
	game.m_client_list[client_h]->m_status.pk = (game.m_client_list[client_h]->m_player_kill_count != 0) ? 1 : 0;
	game.m_client_list[client_h]->m_status.citizen = (game.m_client_list[client_h]->m_side != 0) ? 1 : 0;
	game.m_client_list[client_h]->m_status.aresden = (game.m_client_list[client_h]->m_side == 1) ? 1 : 0;
	game.m_client_list[client_h]->m_status.hunter = game.m_client_list[client_h]->m_is_player_civil ? 1 : 0;
}

/// <summary>Sends the full init data of the new position (the pattern of request_teleport_handler) and returns the socket result.</summary>
static int send_teleport_init_data(CGame& game, int client_h)
{
	hb::net::PacketWriter writer;
	char initMapData[hb::shared::limits::MsgBufferSize + 1];

	writer.Reset();
	auto* init_header = writer.Append<hb::net::PacketResponseInitDataHeader>();
	init_header->header.msg_id = MsgId::ResponseInitData;
	init_header->header.msg_type = MsgType::Confirm;

	hb::server::map::get_empty_position(game, &game.m_client_list[client_h]->m_x, &game.m_client_list[client_h]->m_y, game.m_client_list[client_h]->m_map_index);

	init_header->player_object_id = static_cast<std::int16_t>(client_h);
	init_header->pivot_x = static_cast<std::int16_t>(game.m_client_list[client_h]->m_x - hb::shared::view::PlayerPivotOffsetX);
	init_header->pivot_y = static_cast<std::int16_t>(game.m_client_list[client_h]->m_y - hb::shared::view::PlayerPivotOffsetY);
	init_header->player_type = game.m_client_list[client_h]->m_type;
	init_header->appearance = hb::server::map_data_compose::build_broadcast_appearance(game, client_h);
	init_header->status = game.m_client_list[client_h]->m_status;
	hb::server::db::copy_text(init_header->map_name, hb::server::wire_text(game.m_client_list[client_h]->m_map_name));
	hb::server::db::copy_text(init_header->cur_location, hb::server::wire_text(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name));

	if (game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_is_fixed_day_mode)
		init_header->sprite_alpha = 1;
	else init_header->sprite_alpha = game.m_day_or_night;

	if (game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_is_fixed_day_mode)
		init_header->weather_status = 0;
	else init_header->weather_status = game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_weather_status;

	init_header->contribution = game.m_client_list[client_h]->m_contribution;

	game.m_map_list[game.m_client_list[client_h]->m_map_index]->set_owner(client_h,
		hb::shared::owner_class::Player,
		game.m_client_list[client_h]->m_x,
		game.m_client_list[client_h]->m_y);

	init_header->reserved_slot = 0;
	init_header->rating = game.m_client_list[client_h]->m_rating;
	init_header->hp = game.m_client_list[client_h]->m_hp;
	init_header->discount = 0;

	int size = hb::server::map_data_compose::compose_init_map_data(game, game.m_client_list[client_h]->m_x - hb::shared::view::CenterX, game.m_client_list[client_h]->m_y - hb::shared::view::CenterY, client_h, initMapData);
	writer.AppendBytes(initMapData, static_cast<std::size_t>(size));

	int ret = game.m_client_list[client_h]->m_socket->send_msg(writer.Data(), static_cast<int>(writer.size()));
	return ret;
}

bool gm_teleport_to(CGame& game, int client_h, const char* dest_map, short dest_x, short dest_y)
{
	if (game.m_client_list[client_h] == nullptr) return false;
	if (dest_map == nullptr) return false;

	int dest_map_index = find_destination_map(game, dest_map);
	if (dest_map_index == -1) return false;

	move_player_to_map(game, client_h, dest_map_index, dest_x, dest_y);

	int ret = send_teleport_init_data(game, client_h);
	if (ret == sock::Event::QueueFull || ret == sock::Event::SocketError ||
		ret == sock::Event::CriticalError || ret == sock::Event::SocketClosed)
	{
		game.delete_client(client_h, true, true);
		return false;
	}

	hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, MsgType::Confirm, 0, 0, 0);
	hb::server::entity_stream::reconcile_viewer(game, client_h);

	return true;
}

void show_version(CGame& game, int client_h)
{
	char ver_message[256];

	std::memset(ver_message, 0, sizeof(ver_message));
	const std::string_view server_version = hb::shared::version::version_string(hb::shared::version::component::server);
	const std::string_view sql_version = hb::shared::version::release_version(hb::shared::version::component::sql);
	std::snprintf(ver_message, sizeof(ver_message), "Helbreath server %.*s, sql %.*s",
		static_cast<int>(server_version.size()), server_version.data(),
		static_cast<int>(sql_version.size()), sql_version.data());
	show_client_msg(game, client_h, ver_message);

}

void show_client_msg(CGame& game, int client_h, char* pMsg)
{
	char temp[256];
	std::memset(temp, 0, sizeof(temp));

	auto& chatPkt = *reinterpret_cast<hb::net::PacketChatRelayHeader*>(temp);
	chatPkt.header.msg_id = MsgId::CommandChatMsg;
	chatPkt.header.msg_type = 0;
	std::memcpy(chatPkt.name, "HGServer", 8);
	chatPkt.chat_type = 10;

	size_t msg_size = strlen(pMsg);
	if (msg_size > 50) msg_size = 50;
	memcpy(temp + sizeof(hb::net::PacketChatRelayHeader), pMsg, msg_size);

	// the terminator goes too (temp is zeroed)
	game.m_client_list[client_h]->m_socket->send_msg(temp, msg_size + 1 + sizeof(hb::net::PacketChatRelayHeader));
}

} // namespace hb::server::admin
