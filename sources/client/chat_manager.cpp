#include "chat_manager.h"
#include "agent_journal.h"
#include "chat_command_manager.h"
#include "dialog_box_ids.h"
#include "event_list_manager.h"
#include "floating_text_manager.h"
#include "game.h"
#include "net_link.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include "teleport_manager.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>
#include <utility>

using namespace hb::shared::net;

ChatManager& ChatManager::get()
{
	static ChatManager instance;
	return instance;
}

void ChatManager::initialize()
{
	m_whisper_index = game_limits::max_whisper_msgs;
	m_whisper_enabled = true;
	m_shout_enabled = true;
	clear_messages();
	clear_whispers();
}

void ChatManager::shutdown()
{
	clear_messages();
	clear_whispers();
}

void ChatManager::add_message(std::string_view msg, char type)
{
	std::move_backward(m_messages.begin(), m_messages.end() - 1, m_messages.end());
	m_messages[0] = hb::client::chat_line{ std::string(msg), type };
	m_message_count = std::min(m_message_count + 1, game_limits::max_chat_scroll_msgs);
}

void ChatManager::clear_messages()
{
	m_messages.fill(hb::client::chat_line{});
	m_message_count = 0;
}

const hb::client::chat_line* ChatManager::get_message(int index) const
{
	if (index < 0 || index >= m_message_count) return nullptr;
	return &m_messages[index];
}

void ChatManager::add_whisper_target(std::string_view name)
{
	std::move_backward(m_whisper_targets.begin(), m_whisper_targets.end() - 1, m_whisper_targets.end());
	m_whisper_targets[0] = name;
	m_whisper_count = std::min(m_whisper_count + 1, game_limits::max_whisper_msgs);
	m_whisper_index = 0;
}

void ChatManager::clear_whispers()
{
	m_whisper_targets.fill(std::string{});
	m_whisper_count = 0;
}

const char* ChatManager::get_whisper_target_name(int index) const
{
	if (index < 0 || index >= m_whisper_count) return nullptr;
	return m_whisper_targets[index].c_str();
}

bool ChatManager::has_whisper_target(int index) const
{
	return index >= 0 && index < m_whisper_count;
}

void ChatManager::cycle_whisper_up()
{
	const int max_index = m_whisper_count > 0 ? m_whisper_count - 1 : 0;
	m_whisper_index++;
	if (m_whisper_index > max_index) m_whisper_index = 0;
}

void ChatManager::cycle_whisper_down()
{
	const int max_index = m_whisper_count > 0 ? m_whisper_count - 1 : 0;
	m_whisper_index--;
	if (m_whisper_index < 0) m_whisper_index = max_index;
}

bool hb::client::send_chat_message(CGame* game, const char* text)
{
	if (teleport_manager::get().is_requested()) return false;
	if (!text) return false;
	if (ChatCommandManager::get().process_command(text)) return false;
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_record(hb::client::journal_channel::chat_message, "chat_send", [&](hb::client::journal_fields& fields)
	{
		fields.add("text", text);
	});
#endif

	hb::net::PacketRequestHeaderOnly req{};
	req.header.msg_id = MsgId::CommandChatMsg;
	req.header.msg_type = 0;

	std::size_t text_len = std::strlen(text);
	char message[300]{};
	std::memcpy(message, &req, sizeof(req));
	std::memcpy(message + sizeof(req), text, text_len + 1);
	return hb::client::send_game_packet_raw(game, message, static_cast<uint32_t>(sizeof(req) + text_len + 1));
}

void hb::client::chat_msg_handler(CGame* game, char* packet_data, uint32_t msg_size)
{
	int object_id = 0, location = 0;
	std::string text2;

	char msg_type = 0, temp[100]{}, message[204]{}, text1[100]{};
	std::string name;
	uint32_t current_time = game->m_cur_time;
	bool is_done = false;

	std::string head_msg;

	std::memset(text1, 0, sizeof(text1));
	std::memset(message, 0, sizeof(message));

	const auto* pkt = hb::net::PacketCast<hb::net::PacketChatRelayHeader>(packet_data, msg_size);
	if (!pkt) return;
	object_id = static_cast<int>(pkt->header.msg_type);
	name.clear();
	name.assign(pkt->name, strnlen(pkt->name, sizeof(pkt->name)));
	msg_type = static_cast<char>(pkt->chat_type);

	if (check_ex_id(game, name) == true) return;

	// The text follows the header, bounded by the message: one without its NUL is cut at its end.
	const char* chat_text = packet_data + sizeof(hb::net::PacketChatRelayHeader);
	const std::size_t chat_length = strnlen(chat_text, msg_size - sizeof(hb::net::PacketChatRelayHeader));
	std::snprintf(temp, sizeof(temp), "%.*s", static_cast<int>(chat_length), chat_text);

	if ((msg_type == 0) || (msg_type == 2) || (msg_type == 3))
	{
	}
	if (!ChatManager::get().is_whisper_enabled())
	{
		if (msg_type == 20) return;
	}
	if (!ChatManager::get().is_shout_enabled())
	{
		if (msg_type == 2 || msg_type == 3) return;
	}

#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_record(hb::client::journal_channel::chat_message, "chat_line", [&](hb::client::journal_fields& fields)
	{
		fields.add("chat_type", static_cast<int>(msg_type)).add("sender", name).add("text", temp);
	});
#endif
	std::snprintf(message, sizeof(message), "%s: %s", name.c_str(), temp);
	game->m_Renderer->begin_text_batch();
	is_done = false;
	short check_byte = 0;
	while (is_done == false)
	{
		int msgLen = static_cast<int>(strlen(message));
		location = game->m_Renderer->get_text_length(message, 305);

		if (location >= msgLen)
		{
			ChatManager::get().add_message(message, msg_type);
			is_done = true;
		}
		else if (location > 0)
		{
			// An odd count of double-byte bytes means the cut falls inside a character: take one byte more
			for (int i = 0; i < location; i++) if (message[i] < 0) check_byte++;

			if ((check_byte % 2) == 0)
			{
				std::memset(temp, 0, sizeof(temp));
				memcpy(temp, message, location);
				ChatManager::get().add_message(temp, msg_type);
				std::snprintf(temp, sizeof(temp), "%s", message + location);
				std::snprintf(message, sizeof(message), " %s", temp);
			}
			else
			{
				std::memset(temp, 0, sizeof(temp));
				memcpy(temp, message, location + 1);
				ChatManager::get().add_message(temp, msg_type);
				std::snprintf(temp, sizeof(temp), "%s", message + location + 1);
				std::snprintf(message, sizeof(message), " %s", temp);
			}
		}
		else
		{
			// Edge case: even a single char doesn't fit, add anyway to avoid infinite loop
			ChatManager::get().add_message(message, msg_type);
			is_done = true;
		}
	}

	game->m_Renderer->end_text_batch();

	game->get_floating_text().remove_by_object_id(object_id);

	const std::string_view chat_line(chat_text, chat_length);
	int chat_slot = game->get_floating_text().add_chat_text(chat_line, current_time, object_id, game->m_map_data.get(), -10, -10);
	if (chat_slot != 0 || msg_type == 20 || msg_type == 10) {
		if ((msg_type != 0) && (game->get_dialog_box_manager().is_enabled(DialogBoxId::ChatHistory) != true)) {
			head_msg = std::format("{}:{}", name, chat_line);
			if (msg_type == 10) {
				event_list_manager::get().add_event_top(head_msg.c_str(), msg_type);
			}
			else {
				event_list_manager::get().add_event(head_msg.c_str(), msg_type);
			}
		}
		return;
	}
}

bool hb::client::check_ex_id(CGame* game, std::string_view name)
{
	if (game->m_ex_id.empty()) return false;
	if (game->m_player->m_player_name == name) return false;
	return std::string_view(game->m_ex_id).substr(0, 10) == name.substr(0, 10);
}
