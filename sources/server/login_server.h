#pragma once

#include "common_types.h"
#include <cstddef>
#include <iostream>
#include <string_view>
#include <vector>
using namespace std;

#include "game.h"
#include "db/player_store.h"

enum class LogIn
{
	Ok,
	NoAcc,
	NoPass,
};

class LoginServer
{
public:
	LoginServer();
	~LoginServer();

	void request_login(int h, char* data, size_t msg_size);
	void get_char_list(string acc, char*& cp2, const std::vector<character_summary>& chars);
	LogIn AccountLogIn(string name, string pass, std::vector<character_summary>& chars);
	void response_character(int h, char* data, size_t msg_size);
	void delete_character(int h, char* data, size_t msg_size);
	void change_password(int h, char* data, size_t msg_size);
	void request_enter_game(int h, char* data, size_t msg_size);
	void create_new_account(int h, char* data, size_t msg_size);
	void send_login_msg(uint32_t msgid, uint16_t msgtype, char* data, size_t sz, int h);
	/// <summary>Logs a login message shorter than the struct its handler reads, rate-capped on the security channel.</summary>
	/// <tags>security, malformed packet</tags>
	/// <remarks>Nothing is answered; the dispatcher closes the connection after every login message (HH-0210, HH-0211).</remarks>
	void refuse_short_request(int h, std::string_view what, std::size_t msg_size, std::size_t expected);
	void send_balance_config(int h);
	void send_server_config(int h);
	void send_color_palette(int h);
	void local_save_player_data(int h);
	void activated();
};

extern LoginServer* g_login;
