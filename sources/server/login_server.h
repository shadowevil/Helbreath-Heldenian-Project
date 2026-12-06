#pragma once

#include "common_types.h"
#include <cstddef>
#include <iostream>
#include <string_view>
#include <vector>
using namespace std;

#include "game.h"
#include "db/player_store.h"
#include <cstdint>

enum class LogIn
{
	Ok,
	NoAcc,
	NoPass,
	DbError,         // the database failed: neither the account nor the password was judged
	TooManyAttempts, // the address has no failed login left: nothing was checked
};

class LoginServer
{
public:
	LoginServer();
	~LoginServer();

	void request_login(int h, char* data, size_t msg_size);
	void get_char_list(string acc, char*& cp2, const std::vector<character_summary>& chars);
	/// <summary>Checks the account and password a login connection sends and loads the account's characters. Every request that carries a password goes through it.</summary>
	/// <tags>login, password, security, rate limit</tags>
	/// <remarks>An unknown account or a wrong password spends one failed login of the connection's address (d-098); a database failure spends nothing.</remarks>
	LogIn AccountLogIn(int h, const std::string& account, const std::string& password, std::vector<character_summary>& chars);
	void response_character(int h, char* data, size_t msg_size);
	void delete_character(int h, char* data, size_t msg_size);
	void change_password(int h, char* data, size_t msg_size);
	void request_enter_game(int h, char* data, size_t msg_size);
	void create_new_account(int h, char* data, size_t msg_size);
	void send_login_msg(uint32_t msgid, uint16_t msgtype, char* data, size_t sz, int h);
	/// <summary>A login-server reply with no payload (PacketLogResult): msg_id ResponseLog, msg_type the LogResMsg or EnterGameRes code, and the login_fail_reason.</summary>
	/// <tags>login, protocol</tags>
	/// <remarks>VersionMismatch and ClockSkew keep their old framing (send_login_msg) so an older client still reads them.</remarks>
	void send_login_result(uint16_t code, uint8_t reason, int h);
	/// <summary>Refuses a delete or enter-game request with PasswordMismatch and the reason.</summary>
	/// <tags>login, delete character, enter game, security</tags>
	/// <remarks>An unknown account and a wrong password carry no reason, as in 2.20; a reason about the character or the world is sent only once the password is verified (HH-0399).</remarks>
	void refuse_character_request(int h, std::uint8_t reason);
	/// <summary>Refuses an enter-game request of a character that left the world held, paralysed or poisoned (HH-0465).</summary>
	void refuse_locked_character(int h, std::uint32_t seconds);
	/// <summary>Logs a login message shorter than the struct its handler reads, rate-capped on the security channel.</summary>
	/// <tags>security, malformed packet</tags>
	/// <remarks>Nothing is answered; the dispatcher closes the connection after every login message (HH-0210, HH-0211).</remarks>
	void refuse_short_request(int h, std::string_view what, std::size_t msg_size, std::size_t expected);
	void send_balance_config(int h);
	void send_server_config(int h);
	void send_color_palette(int h);
	/// <summary>Saves the player's character and, when it changed, the block list. Every save of a session goes through here.</summary>
	/// <tags>login, save, takeover, failed save</tags>
	/// <remarks>The result is the character's, or the block list's when the character was saved. Nothing is tried while the player database is down (HH-0505). A connection with no character has nothing to save: saved.</remarks>
	hb::server::db::save_result save_player_data(CClient& client);
	/// <summary>Saves them all in one transaction; false when nothing of any of them was saved. The caller then saves them one by one, which tells whose fault it was.</summary>
	/// <tags>group save, shutdown</tags>
	bool save_player_group(const std::vector<CClient*>& clients);
	/// <summary>save_player_data for a slot; false when anything is not in the database: a takeover then keeps the session (HH-0503).</summary>
	bool local_save_player_data(int h);
	void activated();

private:
	/// <summary>AccountLogIn without the address's allowance.</summary>
	LogIn check_account(const std::string& account, const std::string& password, std::vector<character_summary>& chars);
};

extern LoginServer* g_login;

namespace hb::server::login
{

/// <summary>Takes an accepted login connection; is_bot marks one the bot port's handshake admitted (HH-0651).</summary>
bool accept_login_from_async(CGame& game, asio::ip::tcp::socket&& peer, bool is_bot = false);

/// <summary>Takes an accepted game connection; is_bot marks one the bot port's handshake admitted, which the per-IP cap skips (HH-0651).</summary>
bool accept_from_async(CGame& game, asio::ip::tcp::socket&& peer, bool is_bot = false);

/// <summary>Whether an account may be used on a connection: a bot connection only for bot-NNNNNN accounts, a normal one never for a bot- account (d-158).</summary>
/// <tags>bot host, login, security</tags>
[[nodiscard]] bool account_fits_channel(std::string_view account, bool is_bot_channel);

bool allowed_before_init_data(std::uint32_t msg_id);

void request_init_player_handler(CGame& game, int client_h, char* data, char key, std::size_t msg_size);

void admit_game_entry(CGame& game, std::string_view account, std::string_view character, std::string_view ip, std::string_view password, bool is_bot);

/// <remarks>The record's bot flag must equal is_bot, the game connection's (HH-0651).</remarks>
[[nodiscard]] bool consume_game_entry(CGame& game, std::string_view account, std::string_view character, std::string_view ip, std::string_view password, bool is_bot);

/// <summary>Drops the account's pending entry records, or only those of one character.</summary>
/// <tags>login, password change, character delete, game entry, security</tags>
/// <remarks>A password change makes the records its old password opened unusable; a deletion ends the character's.</remarks>
void drop_game_entries(CGame& game, std::string_view account, std::string_view character = {});

void on_login_client_socket_event(CGame& game, int login_client_h);  // MODERNIZED: Polls login client socket instead of handling window messages

void on_client_login_read(CGame& game, int h);

void delete_login_client(CGame& game, int h);

} // namespace hb::server::login
