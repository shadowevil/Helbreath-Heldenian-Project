#pragma once

#include <cstdint>
#include <array>
#include <string>
#include <string_view>
#include "game_constants.h"

namespace hb::client
{
	/// <summary>One line of the chat scroll history: the text, its chat type (colour) and whether the GM tag is drawn before
	/// it (the first wrapped line of a GM speaker's message).</summary>
	/// <tags>chat, history, message, gm tag</tags>
	struct chat_line
	{
		std::string text;
		char type = 0;
		bool gm = false;
	};
}

class CGame;

namespace hb::client
{
	/// <summary>Sends a typed chat line to the game server and returns whether it was sent.</summary>
	/// <tags>chat, send, slash command, protocol</tags>
	/// <remarks>A line that a registered local command handles (its execute returned true) is not sent; every other line, slash commands included, is sent. Nothing is sent, and false is returned, while a teleport request is pending.</remarks>
	bool send_chat_message(CGame* game, std::string_view text);

	/// <summary>Returns whether a chat sender is the one refused with /tooff (CGame::m_ex_id): the first 10 characters of the two names are compared, and the player's own name never matches.</summary>
	/// <tags>chat, ex id, name</tags>
	/// <remarks>The /tooff and /toon chat commands set and clear m_ex_id; while it is empty no sender matches.</remarks>
	bool check_ex_id(CGame* game, std::string_view name);

	/// <summary>Handles a chat message: wraps it to the chat width into the chat history, shows it as floating text over its speaker, and posts a line to the event list when the chat history window is closed.</summary>
	/// <tags>chat, floating text, event list, word wrap, whisper</tags>
	void chat_msg_handler(CGame* game, char* packet_data, uint32_t msg_size);

	/// <summary>Routes a received line through the chat history and notification filters. gm: the server's GM tag flag for
	/// the speaker (chat_relay_flag::gm_tag), drawn before the name in the history and the event list.</summary>
	void receive_chat_line(CGame* game, int object_id, char msg_type, std::string_view name,
		std::string_view chat_line, bool gm = false);
}

class ChatManager
{
public:
	static ChatManager& get();

	void initialize();
	void shutdown();

	void add_message(std::string_view msg, char type, bool gm = false);
	void clear_messages();
	const hb::client::chat_line* get_message(int index) const;

	void add_whisper_target(std::string_view name);
	void clear_whispers();
	const std::string* get_whisper_target_name(int index) const;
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
	std::array<hb::client::chat_line, game_limits::max_chat_scroll_msgs> m_messages;
	int m_message_count = 0;

	// Whisper target names (index 0 = most recent); slots [0, m_whisper_count) are set
	std::array<std::string, game_limits::max_whisper_msgs> m_whisper_targets;
	int m_whisper_count = 0;
	char m_whisper_index = 0;

	bool m_whisper_enabled = true;
	bool m_shout_enabled = true;
};
