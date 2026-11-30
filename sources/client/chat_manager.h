#pragma once

#include <cstdint>
#include <array>
#include <string>
#include <string_view>
#include "game_constants.h"

/// <summary>One line of the chat scroll history: the text and its chat type (colour).</summary>
/// <tags>chat, history, message</tags>
struct chat_line
{
	std::string text;
	char type = 0;
};

class ChatManager
{
public:
	static ChatManager& get();

	void initialize();
	void shutdown();

	void add_message(std::string_view msg, char type);
	void clear_messages();
	const chat_line* get_message(int index) const;

	void add_whisper_target(std::string_view name);
	void clear_whispers();
	const char* get_whisper_target_name(int index) const;
	bool has_whisper_target(int index) const;
	int get_whisper_index() const { return m_whisper_index; }
	void set_whisper_index(int index) { m_whisper_index = static_cast<char>(index); }
	void cycle_whisper_up();
	void cycle_whisper_down();

	bool is_whisper_enabled() const { return m_whisper_enabled; }
	void set_whisper_enabled(bool enabled) { m_whisper_enabled = enabled; }
	bool is_shout_enabled() const { return m_shout_enabled; }
	void set_shout_enabled(bool enabled) { m_shout_enabled = enabled; }

private:
	ChatManager() = default;
	~ChatManager() = default;
	ChatManager(const ChatManager&) = delete;
	ChatManager& operator=(const ChatManager&) = delete;

	// Message scroll list (index 0 = most recent); slots [0, m_message_count) are set
	std::array<chat_line, game_limits::max_chat_scroll_msgs> m_messages;
	int m_message_count = 0;

	// Whisper target names (index 0 = most recent); slots [0, m_whisper_count) are set
	std::array<std::string, game_limits::max_whisper_msgs> m_whisper_targets;
	int m_whisper_count = 0;
	char m_whisper_index = 0;

	bool m_whisper_enabled = true;
	bool m_shout_enabled = true;
};
