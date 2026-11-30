#include "chat_manager.h"
#include <algorithm>
#include <utility>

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
	m_messages[0] = chat_line{ std::string(msg), type };
	m_message_count = std::min(m_message_count + 1, game_limits::max_chat_scroll_msgs);
}

void ChatManager::clear_messages()
{
	m_messages.fill(chat_line{});
	m_message_count = 0;
}

const chat_line* ChatManager::get_message(int index) const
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
