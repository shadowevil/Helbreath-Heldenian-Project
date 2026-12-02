#include "chat_manager.h"
#include "fixed_text.h"
#include "agent_journal.h"
#include "chat_command_manager.h"
#include "dialog_box_ids.h"
#include "event_list_manager.h"
#include "floating_text_manager.h"
#include "game.h"
#include "localization.h"
#include "net_link.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include "teleport_manager.h"
#include <algorithm>
#include <cstdio>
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
	m_whisper_index = game_limits::max_whisper_msgs;
}

const std::string* ChatManager::get_whisper_target_name(int index) const
{
	if (index < 0 || index >= m_whisper_count) return nullptr;
	return &m_whisper_targets[index];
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

bool hb::client::send_chat_message(CGame* game, std::string_view text)
{
	if (teleport_manager::get().is_requested()) return false;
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

	std::string message(reinterpret_cast<const char*>(&req), sizeof(req));
	message.append(text);
	message.push_back('\0');
	return hb::client::send_game_packet_raw(game, message.data(), static_cast<uint32_t>(message.size()));
}

void hb::client::chat_msg_handler(CGame* game, char* packet_data, uint32_t msg_size)
{
	int object_id = 0, location = 0;
	std::string text2;

	char msg_type = 0;
	std::string name;
	uint32_t current_time = game->m_cur_time;
	bool is_done = false;

	std::string head_msg;

	const auto* pkt = hb::net::PacketCast<hb::net::PacketChatRelayHeader>(packet_data, msg_size);
	if (!pkt) return;
	object_id = static_cast<int>(pkt->header.msg_type);
	name.clear();
	name = hb::client::read_fixed_text(pkt->name);
	msg_type = static_cast<char>(pkt->chat_type);

	if (check_ex_id(game, name) == true) return;

	// The text follows the header, bounded by the message: one without its NUL is cut at its end.
	const std::string_view chat_line = hb::client::read_fixed_text({ packet_data + sizeof(hb::net::PacketChatRelayHeader),
		msg_size - sizeof(hb::net::PacketChatRelayHeader) });
	// The history shows at most this much of the text
	constexpr std::size_t max_history_length = 99;
	std::string temp(chat_line.substr(0, max_history_length));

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
	std::string message = tr("chat.history.line", {{"name", name}, {"text", temp}});
	game->m_Renderer->begin_text_batch();
	is_done = false;
	short check_byte = 0;
	while (is_done == false)
	{
		int msgLen = static_cast<int>(message.size());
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
				temp = message.substr(0, location);
				ChatManager::get().add_message(temp, msg_type);
				temp = message.substr(location, max_history_length);
				message = std::format(" {}", temp);
			}
			else
			{
				temp = message.substr(0, location + 1);
				ChatManager::get().add_message(temp, msg_type);
				temp = message.substr(location + 1, max_history_length);
				message = std::format(" {}", temp);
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

	int chat_slot = game->get_floating_text().add_chat_text(chat_line, current_time, object_id, game->m_map_data.get(), -10, -10);
	if (chat_slot != 0 || msg_type == 20 || msg_type == 10) {
		if ((msg_type != 0) && (game->get_dialog_box_manager().is_enabled(DialogBoxId::ChatHistory) != true)) {
			head_msg = tr("chat.notification.line", {{"name", name}, {"text", chat_line}});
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
