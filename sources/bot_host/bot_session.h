// bot_session.h: one bot's life on the server: account, character, login, standing in the game, logout.

#pragma once

#include "bot_config.h"
#include "bot_credentials.h"
#include "bot_navigator.h"
#include "bot_net.h"
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace hb::bot_host
{

/// <summary>What every session shares: the settings, the names, the secret, the network thread and the world it walks in.</summary>
/// <tags>bot session, context</tags>
struct session_context
{
	const bot_config& config;
	const std::vector<std::string>& names;
	std::shared_ptr<const bot_secret> secret;
	net_service& net;
	navigation_world world;
};

/// <summary>One bot played through the player protocol, driven by update() on the main thread.</summary>
/// <tags>bot session, login, logout, state machine</tags>
/// <remarks>A login connection carries one message and is closed after its reply (msg_dispatch.cpp process_login_message), so login, account
/// creation, character creation and enter game each open their own. Then the game connection: RequestInitPlayer, RequestInitData, keepalives
/// once a second. Logout is what the client does: stand untouched, then close the game connection; the server saves the character
/// (forced_logout.cpp). In the game, navigation() walks and takes doors (HH-0653): give it a task, then watch its status() each tick.</remarks>
class bot_session
{
public:
	enum class state : std::uint8_t
	{
		idle,
		logging_in,             // a login-server request is out
		awaiting_init_player,   // the game connection is opening or RequestInitPlayer is out
		awaiting_init_data,
		in_game,
		logging_out,            // standing still until the idle time has passed
		done,
		failed,
	};

	bot_session(const session_context& context, int number);

	// The navigator's send callback holds this: a session never moves (hold many by std::unique_ptr)
	bot_session(const bot_session&) = delete;
	bot_session& operator=(const bot_session&) = delete;
	bot_session(bot_session&&) = delete;
	bot_session& operator=(bot_session&&) = delete;

	/// <summary>Starts the login: an account and a character are created first when they do not exist.</summary>
	void start();

	/// <summary>Handles what the network thread delivered, sends the keepalive and runs the timers.</summary>
	void update();

	/// <summary>Logs the bot out: in the game it cancels its task, waits for a step or teleport in flight, stands untouched for the idle
	/// time, then closes; before that it just stops.</summary>
	void request_logout();

	state current_state() const { return m_state; }
	bool finished() const { return m_state == state::done || m_state == state::failed; }
	const std::string& account() const { return m_account; }

	/// <summary>Walking and doors; tasks may be given while the state is in_game.</summary>
	navigator& navigation() { return m_nav; }
	const navigator& navigation() const { return m_nav; }

private:
	enum class login_request : std::uint8_t
	{
		login,
		create_account,
		create_character,
		enter_game,
	};

	void send_login_request(login_request request);
	/// <summary>The request's bytes; empty when it cannot be built (the session has failed).</summary>
	std::vector<char> build_login_request(login_request request);
	void pump_login_link();
	void on_login_packet(const char* data, std::size_t size);
	void on_login_reply(std::uint16_t code, const char* data, std::size_t size);
	void on_account_reply(std::uint16_t code, const char* data, std::size_t size);
	void on_create_character_reply(std::uint16_t code, const char* data, std::size_t size);
	void on_enter_game_reply(std::uint16_t code, const char* data, std::size_t size);

	void pump_game_link();
	void on_game_packet(const char* data, std::size_t size);
	void on_init_player(std::uint16_t code);
	/// <summary>ResponseInitData: the first after login enters the game; later ones (a teleport) go to the navigator.</summary>
	void on_init_data(const char* data, std::size_t size);
	void on_notify(std::uint16_t code, const char* data, std::size_t size);
	/// <summary>Closes the connection once nothing is in flight and the bot has stood untouched for the idle time.</summary>
	void update_logout(std::uint32_t now);
	void send_init_data_request();
	void send_keepalive();
	void send_game(const void* data, std::size_t size);

	void fail(const std::string& why);
	void enter_state(state next);
	std::string state_name() const;
	char random_key();

	const session_context& m_context;
	std::string m_account;
	std::string m_password;   // never logged
	std::string m_character;
	std::size_t m_name_index = 0;
	std::size_t m_name_stride = 1;   // step through the names on name_taken, different per account
	int m_name_attempts = 0;
	std::mt19937 m_random;

	std::unique_ptr<net_link> m_login;
	std::unique_ptr<net_link> m_game;

	state m_state = state::idle;
	std::uint32_t m_state_since_ms = 0;
	login_request m_request = login_request::login;
	std::vector<char> m_pending_request;   // sent once the login connection is admitted
	int m_login_steps = 0;
	bool m_force_login = false;
	bool m_clock_skew_retried = false;
	std::int32_t m_window_offset = 0;

	// From ServerConfigUpdate, which the login server sends before its reply: the character creation stat rules
	int m_base_stat = 0;
	int m_max_creation_stat = 0;
	int m_creation_points = 0;
	bool m_have_stat_rules = false;

	navigator m_nav;
	std::uint32_t m_last_keepalive_ms = 0;
	std::uint32_t m_logout_idle_ms = 0;
};

} // namespace hb::bot_host
