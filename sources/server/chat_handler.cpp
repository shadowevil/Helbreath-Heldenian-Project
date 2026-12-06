#include "chat_handler.h"

#include <cstring>
#include <string_view>
#include "game.h"
#include "client.h"
#include "map.h"
#include "packet_guard.h"
#include "game_chat_command.h"
#include "db/logistics_log.h"
#include "packet/shared_packets.h"
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
#include "time_utils.h"
#include "random_util.h"
#include "server_command.h"

using hb::log_channel;
using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
namespace sock = hb::shared::net::socket;

namespace hb::server::chat_handler
{

bool is_blocked_by(const CGame& game, int sender_h, int receiver_h)
{
	if (game.m_client_list[sender_h] == nullptr || game.m_client_list[receiver_h] == nullptr)
		return false;
	return game.m_client_list[receiver_h]->m_blocked_accounts.count(
		game.m_client_list[sender_h]->m_account_name) > 0;
}

void chat_msg_handler(CGame& game, int client_h, char* data, size_t msg_size)
{
	int ret = sock::Event::CriticalError;
	char* cp = 0;
	uint8_t send_mode = 0;

	// The request is the bare header, then the NUL-terminated text (one id for chat and slash commands, d-079); the
	// sender, its tile and the chat type are the server's own. The text keeps its old limit of 91 bytes.
	constexpr std::size_t request_header_size = sizeof(hb::net::PacketRequestHeaderOnly);
	constexpr std::size_t max_text_size = 91;

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;
	if (msg_size > request_header_size + max_text_size) {
		hb::logger::debug<log_channel::chat>("[ChatMsg] Rejected from client {} — size {} exceeds max", client_h, msg_size);
		return;
	}

	// The client always sends at least the terminator: a message with no text byte is refused. The text is cut at
	// the last byte received, so nothing below reads past the message.
	if (msg_size <= request_header_size)
	{
		hb::server::packet_guard::refuse_short_packet(game, client_h, data, msg_size, request_header_size + 1);
		return;
	}
	char* message = data + request_header_size;
	data[msg_size - 1] = 0;

	int st_x, st_y;
	if (game.m_map_list[game.m_client_list[client_h]->m_map_index] != 0) {
		st_x = game.m_client_list[client_h]->m_x / 20;
		st_y = game.m_client_list[client_h]->m_y / 20;
		game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].player_activity++;

		switch (game.m_client_list[client_h]->m_side) {
		case 0: game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].neutral_activity++; break;
		case 1: game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].aresden_activity++; break;
		case 2: game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_temp_sector_info[st_x][st_y].elvine_activity++;  break;
		}
	}
	cp = message;

	switch (*cp) {
	case '@':
		*cp = 32;

		if ((game.m_client_list[client_h]->m_level > 1) &&
			(game.m_client_list[client_h]->m_sp >= 3)) {
			if (game.m_client_list[client_h]->m_time_left_firm_stamina == 0) {
				game.m_client_list[client_h]->m_sp -= 3;
				game.send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);
			}
			send_mode = 1;
		}
		else send_mode = 0;
		break;

	case '$':
		*cp = 32;

		if (game.m_client_list[client_h]->m_sp >= 3) {
			if (game.m_client_list[client_h]->m_time_left_firm_stamina == 0) {
				game.m_client_list[client_h]->m_sp -= 3;
				game.send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);
			}
			send_mode = 4;
		}
		else {
			send_mode = 0;
		}
		break;

	case '^':
		*cp = 32;

		send_mode = 0;

		if (game.m_client_list[client_h]->m_hp < 0) send_mode = 0;

		break;

	case '!':
		*cp = 32;

		if ((game.m_client_list[client_h]->m_level > 10) &&
			(game.m_client_list[client_h]->m_sp >= 5)) {
			if (game.m_client_list[client_h]->m_time_left_firm_stamina == 0) {
				game.m_client_list[client_h]->m_sp -= 5;
				game.send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);
			}
			send_mode = 2;
		}
		else send_mode = 0;

		if (game.m_client_list[client_h]->m_hp <= 0) send_mode = 0;

		break;

	case '~':
		*cp = 32;
		if ((game.m_client_list[client_h]->m_level > 1) &&
			(game.m_client_list[client_h]->m_sp >= 3)) {
			if (game.m_client_list[client_h]->m_time_left_firm_stamina == 0) {
				game.m_client_list[client_h]->m_sp -= 3;
				game.send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);
			}
			send_mode = 3;
		}
		else send_mode = 0;
		if (game.m_client_list[client_h]->m_hp <= 0) send_mode = 0;
		break;

	case '/':
		if (GameChatCommandManager::get().process_command(client_h, cp, msg_size - request_header_size))
			return;
		break;
	}

	if ((game.m_client_list[client_h]->m_magic_effect_status[hb::shared::magic::Confuse] == 1) && (hb::server::random_util::dice(1, 3) != 2)) {
		cp = message;

		while (*cp != 0) {
			if ((cp[0] != 0) && (cp[0] != ' ') && (cp[1] != 0) && (cp[1] != ' ')) {
				switch (hb::server::random_util::dice(1, 3)) {
				case 1:	memcpy(cp, "¿ö", 2); break;
				case 2:	memcpy(cp, "¿ì", 2); break;
				case 3:	memcpy(cp, "¿ù", 2); break;
				}
				cp += 2;
			}
			else cp++;
		}
	}

	cp = message;

	if ((send_mode == 0) && (game.m_client_list[client_h]->m_whisper_player_index != -1)) {
		send_mode = 20;

		if (*cp == '#') send_mode = 0;
	}

	// Refresh AFK timer for non-whisper chat (whispers don't break AFK)
	if (send_mode != 20) {
		game.m_client_list[client_h]->m_afk_activity_time = GameClock::GetTimeMS();
	}

	// the chat log is logistics.db chat_messages (HH-0148); guild chat (1) was removed and logs as local
	using hb::server::db::chat_kind;
	chat_kind kind = chat_kind::local;
	switch (send_mode)
	{
	case 2:  kind = chat_kind::shout; break;
	case 3:  kind = chat_kind::faction; break;
	case 4:  kind = chat_kind::party; break;
	case 10: kind = chat_kind::gm_broadcast; break;
	case 20: kind = chat_kind::whisper; break;
	}
	hb::server::db::record_chat(kind, game.m_client_list[client_h]->m_char_name,
		send_mode == 20 ? std::string_view(game.m_client_list[client_h]->m_whisper_player_name) : std::string_view(),
		game.m_client_list[client_h]->m_map_name, message);

	// The relay: the sender's object id, name and the send mode, then the text.
	char relay[sizeof(hb::net::PacketChatRelayHeader) + max_text_size]{};
	auto& relay_header = *reinterpret_cast<hb::net::PacketChatRelayHeader*>(relay);
	relay_header.header.msg_id = MsgId::CommandChatMsg;
	relay_header.header.msg_type = static_cast<uint16_t>(client_h);
	std::memcpy(relay_header.name, game.m_client_list[client_h]->m_char_name,
		strnlen(game.m_client_list[client_h]->m_char_name, sizeof(relay_header.name) - 1));
	relay_header.chat_type = send_mode;
	relay_header.flags = hb::server::admin::gm_tag_visible(*game.m_client_list[client_h]) ? hb::net::chat_relay_flag::gm_tag : 0;
	const std::size_t text_size = strnlen(message, max_text_size - 1) + 1;
	std::memcpy(relay + sizeof(hb::net::PacketChatRelayHeader), message, text_size - 1);
	data = relay;
	msg_size = sizeof(hb::net::PacketChatRelayHeader) + text_size;

	if (send_mode != 20) {
		for(int i = 1; i < MaxClients; i++)
			if (game.m_client_list[i] != 0) {
				if (is_blocked_by(game, client_h, i)) continue;
				switch (send_mode) {
				case 0:
					if (game.m_client_list[i]->m_is_init_complete == false) break;

					if ((game.m_client_list[i]->m_map_index == game.m_client_list[client_h]->m_map_index) &&
						(game.m_client_list[i]->m_x > game.m_client_list[client_h]->m_x - hb::shared::view::CenterX) &&
						(game.m_client_list[i]->m_x < game.m_client_list[client_h]->m_x + hb::shared::view::CenterX) &&
						(game.m_client_list[i]->m_y > game.m_client_list[client_h]->m_y - hb::shared::view::CenterY) &&
						(game.m_client_list[i]->m_y < game.m_client_list[client_h]->m_y + hb::shared::view::CenterY)) {

						if (game.m_is_crusade_mode) {
							if ((game.m_client_list[client_h]->m_side != 0) && (game.m_client_list[i]->m_side != 0) &&
								(game.m_client_list[i]->m_side != game.m_client_list[client_h]->m_side)) {
							}
							else ret = game.m_client_list[i]->m_socket->send_msg(data, msg_size);
						}
						else ret = game.m_client_list[i]->m_socket->send_msg(data, msg_size);
					}
					break;

				case 1:
					break;

				case 2:
				case 10:
					if (game.m_is_crusade_mode) {
						if ((game.m_client_list[client_h]->m_side != 0) && (game.m_client_list[i]->m_side != 0) &&
							(game.m_client_list[i]->m_side != game.m_client_list[client_h]->m_side)) {
						}
						else ret = game.m_client_list[i]->m_socket->send_msg(data, msg_size);
					}
					else ret = game.m_client_list[i]->m_socket->send_msg(data, msg_size);
					break;

				case 3:
					if (game.m_client_list[i]->m_is_init_complete == false) break;

					if ((game.m_client_list[i]->m_side == game.m_client_list[client_h]->m_side))
						ret = game.m_client_list[i]->m_socket->send_msg(data, msg_size);
					break;

				case 4:
					if (game.m_client_list[i]->m_is_init_complete == false) break;
					if ((game.m_client_list[i]->m_party_id != 0) && (game.m_client_list[i]->m_party_id == game.m_client_list[client_h]->m_party_id))
						ret = game.m_client_list[i]->m_socket->send_msg(data, msg_size);
					break;
				}

				switch (ret) {
				case sock::Event::QueueFull:
				case sock::Event::SocketError:
				case sock::Event::CriticalError:
				case sock::Event::SocketClosed:
					break;
				}
			}
	}
	else {
		ret = game.m_client_list[client_h]->m_socket->send_msg(data, msg_size);
		{
			int whisperTarget = game.m_client_list[client_h]->m_whisper_player_index;
			if (game.m_client_list[whisperTarget] != 0 &&
				hb_stricmp(game.m_client_list[client_h]->m_whisper_player_name, game.m_client_list[whisperTarget]->m_char_name) == 0) {
				if (!is_blocked_by(game, client_h, whisperTarget)) {
					ret = game.m_client_list[whisperTarget]->m_socket->send_msg(data, msg_size);
				}
			}
		}

		switch (ret) {
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			break;
		}
	}
}

} // namespace hb::server::chat_handler
