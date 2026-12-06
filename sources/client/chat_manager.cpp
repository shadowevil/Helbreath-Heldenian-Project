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
#include "render_helpers.h"
#include "util/utf8.h"
#include <algorithm>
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

void ChatManager::add_message(std::string_view msg, char type, bool gm)
{
	std::move_backward(m_messages.begin(), m_messages.end() - 1, m_messages.end());
	m_messages[0] = hb::client::chat_line{ std::string(msg), type, gm };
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
	const auto* pkt = hb::net::PacketCast<hb::net::PacketChatRelayHeader>(packet_data, msg_size);
	if (!pkt) return;

	// The text follows the header, bounded by the message: one without its NUL is cut at its end.
	const std::string_view chat_line = hb::client::read_fixed_text({ packet_data + sizeof(hb::net::PacketChatRelayHeader),
		msg_size - sizeof(hb::net::PacketChatRelayHeader) });
	receive_chat_line(game, pkt->header.msg_type, static_cast<char>(pkt->chat_type),
		hb::client::read_fixed_text(pkt->name), chat_line, (pkt->flags & hb::net::chat_relay_flag::gm_tag) != 0);
}

/// <summary>Adds an incoming chat line to history, floating text and the event list.</summary>
void hb::client::receive_chat_line(CGame* game, int object_id, char msg_type, std::string_view name,
	std::string_view chat_line, bool gm)
{
	if (check_ex_id(game, name)) return;

	// The history shows at most this much of the text
	constexpr std::size_t max_history_length = 99;
	const auto history_text = chat_line.substr(0, hb::shared::utf8::prefix_size(chat_line, max_history_length));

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
		fields.add("chat_type", static_cast<int>(msg_type)).add("sender", name).add("text", history_text);
	});
#endif
	const std::string message = tr("chat.history.line", {{"name", name}, {"text", history_text}});
	game->m_Renderer->begin_text_batch();
	constexpr int history_width = 305;
	std::string_view remaining = message;
	bool continuation = false;
	do
	{
		const std::string line = continuation ? " " + std::string(remaining) : std::string(remaining);
		const std::size_t indent = continuation ? 1 : 0;
		// The GM tag goes before the first line only, which is narrower by the tag
		const bool tagged = gm && !continuation;
		const int width = tagged ? history_width - RenderHelpers::gm_name_tag_advance(*game) : history_width;
		const int fitted = game->m_Renderer->get_text_length(line, width);
		const std::size_t count = fitted > static_cast<int>(indent) ? static_cast<std::size_t>(fitted) - indent : remaining.size();
		ChatManager::get().add_message(std::string_view(line).substr(0, indent + count), msg_type, tagged);
		remaining.remove_prefix(count);
		continuation = true;
	}
	while (!remaining.empty());

	game->m_Renderer->end_text_batch();

	game->get_floating_text().remove_by_object_id(object_id);

	int chat_slot = game->get_floating_text().add_chat_text(chat_line, game->m_cur_time, object_id, game->m_map_data.get(), -10, -10);
	if (chat_slot != 0 || msg_type == 20 || msg_type == 10) {
		if ((msg_type != 0) && (game->get_dialog_box_manager().is_enabled(DialogBoxId::ChatHistory) != true)) {
			const auto head_msg = tr("chat.notification.line", {{"name", name}, {"text", chat_line}});
			if (msg_type == 10) {
				event_list_manager::get().add_event_top(head_msg, msg_type, gm);
			}
			else {
				event_list_manager::get().add_event(head_msg, msg_type, true, gm);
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
