#include "common_types.h"
#include "login_server.h"
#include <string>
#include <vector>
#include <iostream>
#include <iterator>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include "string_compat.h"
#include "time_utils.h"
#include "client.h"
#include "operator_store.h"
#include "network_msg.h"
#include "net_messages.h"
#include "util/hmac.h"
#include <array>
#include <cstdint>
#include <random>
#include <span>
#include "player_stats.h"
#include "server_command.h"
#include "player_persistence.h"
#include "net_constants.h"
#include "msg_dispatch.h"
#include "bot_admission.h"
#include "net/bot_handshake.h"
using namespace std;

#include "shared_calculations.h"
#include "db/player_store.h"
#include "db/text_copy.h"
#include "password_hash.h"
#include "../../dependencies/shared/packet/shared_packets.h"
#include "log.h"
#include "server_log_channels.h"
#include "item/item_enums.h"
#include "character_class.h"
#include "character_look.h"
#include "credential_rules.h"
#include "version.h"
#include "refusal_log.h"
#include "unsaved_sessions.h"
#include "login_attempts.h"
#include "wire_text.h"
#include "game.h"
#include <algorithm>
#include <chrono>
#include <format>
#include <string_view>

using namespace hb::shared::net;
using namespace hb::shared::item;
using namespace hb::server::config;
namespace sock = hb::shared::net::socket;
extern char	G_cData50000[50000];
extern hb::shared::net::ConcurrentQueue<hb::shared::net::SocketErrorEvent> G_errorQueue;
extern class CGame* G_pGame;

namespace hb::server::login
{
	namespace version = hb::shared::version;

	/// <summary>Why a login or enter-game request failed the version gate; an empty reason means it passed.</summary>
	struct version_refusal
	{
		std::string reason;
		bool clock_skew = false;        // the token's window is past the tolerance: reply ClockSkew, not mismatch
		std::uint32_t server_window = 0; // our window, sent with a ClockSkew reply

		[[nodiscard]] bool refused() const { return !reason.empty(); }
	};

	/// <summary>Checks a login or enter-game request against the version gate and returns the refusal, empty when it passes.</summary>
	/// <tags>version gate, build id, protocol version</tags>
	/// <remarks>The protocol must always match. The Build ID, clock window and proof are checked only where build_gate_enforced is on (Release), in check_build_token's fixed order with its constant-time proof compare. The proof signs the request's own header.msg_id, as the client does.</remarks>
	template <typename request_type>
	version_refusal check_request_version(const request_type& req)
	{
		// copied out: GCC will not bind a packed member to std::format's reference parameters
		const std::uint16_t their_protocol = req.protocol_version;
		if (their_protocol != version::protocol_version)
		{
			return {.reason = std::format("protocol {} differs from ours ({})", their_protocol, version::protocol_version)};
		}

		version::client_build_token token{.build_id = req.build_id, .window = req.build_window};
		std::copy_n(req.build_proof, version::build_proof_bytes, token.proof.begin());
		const std::uint32_t our_window = version::current_build_window();
		const version::build_check check = version::check_build_token(token, req.header.msg_id,
			version::local_build_identity(), our_window, version::build_gate_enforced);
		if (check.admitted())
		{
			return {};
		}
		return {.reason = version::describe_build_refusal(token, check),
			.clock_skew = check.clock_skew(),
			.server_window = our_window};
	}

	/// <summary>Reads the request only when the whole struct arrived; a shorter one (a legacy or truncated client) is refused rather than read past its end.</summary>
	/// <remarks>Fills `refusal` and returns nullptr when the gate refuses.</remarks>
	template <typename request_type>
	const request_type* admit_versioned_request(const char* data, size_t msg_size, version_refusal& refusal)
	{
		const auto* req = hb::net::PacketCast<request_type>(data, msg_size);
		refusal = req ? check_request_version(*req)
			: version_refusal{.reason = std::format("request is {} bytes, expected {} (a legacy or truncated client)",
				msg_size, sizeof(request_type))};
		return refusal.refused() ? nullptr : req;
	}

	// Caps the version-refusal warnings an unauthenticated peer can force.
	hb::server::refusal_log_limiter version_refusal_log;

	// Caps the short-message warnings an unauthenticated peer can force (LoginServer::refuse_short_request).
	hb::server::refusal_log_limiter short_request_log;

	/// <summary>One kind of line an unauthenticated peer can force, with its cap.</summary>
	struct capped_line
	{
		std::string_view name;
		hb::server::refusal_log_limiter limiter;
	};

	static capped_line login_request_lines{"login request"};
	static capped_line enter_locked_lines{"enter-game of a locked character"};
	static capped_line login_refused_lines{"login refusal"};
	static capped_line create_character_lines{"create character request"};
	static capped_line creation_stats_lines{"invalid creation stats"};
	static capped_line creation_look_lines{"invalid creation look"};
	static capped_line delete_character_lines{"delete character request"};
	static capped_line delete_unowned_lines{"unowned character delete"};
	static capped_line delete_in_game_lines{"delete of a character in the game"};
	static capped_line delete_failed_lines{"failed character delete"};
	static capped_line change_password_lines{"change password request"};
	static capped_line create_account_lines{"create account request"};
	static capped_line account_taken_lines{"account name taken"};
	static capped_line enter_game_lines{"enter game request"};
	static capped_line enter_unowned_lines{"unowned character enter-game"};
	static capped_line enter_unsaved_lines{"enter-game over an unsaved session"};
	static capped_line init_unsaved_lines{"init-player over an unsaved session"};
	static capped_line too_many_logins_lines{"address out of logins"};
	static capped_line too_many_accounts_lines{"address out of account creations"};
	static capped_line too_many_connections_lines{"address with too many game connections"};
	static capped_line wrong_channel_lines{"account refused on its channel"};

	/// <summary>Counts one line of the kind, reports the dropped ones once, and returns whether to write this one.</summary>
	[[nodiscard]] static bool note_line(capped_line& kind)
	{
		const hb::server::refusal_log_limiter::verdict logged = kind.limiter.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
		{
			hb::logger::warn<hb::log_channel::security>("{} further line(s) not logged: {}", logged.suppressed, kind.name);
		}
		return logged.log;
	}

	/// <summary>Whether the login connection came through the bot port's handshake (HH-0651).</summary>
	static bool is_bot_login(int h)
	{
		return G_pGame->_lclients[h] != nullptr && G_pGame->_lclients[h]->is_bot_channel;
	}

	/// <summary>Logs, capped, an account refused because it does not belong on the connection's channel (d-158).</summary>
	static void log_wrong_channel(std::string_view stage, std::string_view account, bool is_bot_channel, std::string_view address)
	{
		if (note_line(wrong_channel_lines))
			hb::logger::warn<hb::log_channel::security>("{} refused: account '{}' from {} on the {} channel", stage,
				hb::server::escape_log_text(account), address, is_bot_channel ? "bot" : "normal");
	}

	// Per address, on the game thread; a restart clears them (d-098)
	static hb::server::login_attempts::address_allowance failed_logins{"failed logins", hb::server::login_attempts::failed_login_limit};
	// The bot channel's own, same limit: the bots and a player on the server machine share 127.0.0.1 but never each other's allowance (HH-0651)
	static hb::server::login_attempts::address_allowance bot_failed_logins{"bot failed logins", hb::server::login_attempts::failed_login_limit};
	// A taken name spends no creation; its own allowance still stops an address probing which names exist
	static hb::server::login_attempts::address_allowance taken_names{"taken account names", hb::server::login_attempts::failed_login_limit};
	static hb::server::login_attempts::address_allowance account_creations{"account creations", hb::server::login_attempts::account_creation_limit};

	/// <summary>The login connection's address, copied: a failed send deletes the connection. Empty when it is already gone.</summary>
	static std::string login_address(int h)
	{
		return (G_pGame->_lclients[h] != nullptr) ? std::string(G_pGame->_lclients[h]->ip) : std::string();
	}

	/// <summary>The reason byte of a refused login; none for an unknown account or a wrong password.</summary>
	static std::uint8_t login_refusal_reason(LogIn status)
	{
		switch (status)
		{
		case LogIn::DbError: return login_fail_reason::server_error;
		case LogIn::TooManyAttempts: return login_fail_reason::too_many_attempts;
		default: return login_fail_reason::none;
		}
	}

	static_assert(sizeof(hb::net::PacketLogClockSkew) == sizeof(hb::net::PacketHeader) + sizeof(std::uint32_t),
		"PacketLogClockSkew is the header plus the server window");

	/// <summary>Logs the refusal on the security channel (rate-capped) and replies ClockSkew with our window, or VersionMismatch.</summary>
	/// <tags>version gate, clock skew</tags>
	/// <remarks>The dispatcher closes the login connection afterwards, so a skew retry comes on a new one.</remarks>
	void refuse_version(LoginServer& login, int h, std::string_view stage, const version_refusal& refusal)
	{
		const hb::server::refusal_log_limiter::verdict logged = version_refusal_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
		{
			hb::logger::warn<hb::log_channel::security>("{} further version refusal(s) not logged", logged.suppressed);
		}
		if (logged.log)
		{
			hb::logger::warn<hb::log_channel::security>("Version refused on {} from {}: {}: {}", stage,
				G_pGame->_lclients[h] ? G_pGame->_lclients[h]->ip : "?",
				refusal.clock_skew ? "clock skew" : "version mismatch", refusal.reason);
		}

		if (refusal.clock_skew)
		{
			std::uint32_t server_window = refusal.server_window;
			login.send_login_msg(LogResMsg::ClockSkew, LogResMsg::ClockSkew, reinterpret_cast<char*>(&server_window),
				sizeof(server_window), h);
			return;
		}
		login.send_login_msg(LogResMsg::VersionMismatch, LogResMsg::VersionMismatch, nullptr, 0, h);
	}
} // namespace

#define WORLDNAMELS   "WS1"
#define WORLDNAMELS2   "WS2"

LoginServer::LoginServer()
{

}

LoginServer::~LoginServer()
{

}

void LoginServer::refuse_short_request(int h, std::string_view what, std::size_t msg_size, std::size_t expected)
{
	const hb::server::refusal_log_limiter::verdict logged = hb::server::login::short_request_log.note(std::chrono::steady_clock::now());
	if (logged.suppressed > 0)
	{
		hb::logger::warn<hb::log_channel::security>("{} further short login message(s) not logged", logged.suppressed);
	}
	if (logged.log)
	{
		hb::logger::warn<hb::log_channel::security>("Login message refused (short {}): IP={} size={} expected={}", what,
			G_pGame->_lclients[h] ? G_pGame->_lclients[h]->ip : "?", msg_size, expected);
	}
}

void LoginServer::activated()
{
	
}

void LoginServer::request_login(int h, char* data, size_t msg_size)
{
	if (G_pGame->_lclients[h] == 0)
		return;

	hb::server::login::version_refusal refusal;
	const auto* req = hb::server::login::admit_versioned_request<hb::net::LoginRequest>(data, msg_size, refusal);
	if (!req)
	{
		hb::server::login::refuse_version(*this, h, "login", refusal);
		return;
	}

	const std::string name = hb::server::account_name_text(req->account_name);
	const std::string password(hb::server::wire_text(req->password));
	const std::string_view world_name = hb::server::wire_text(req->world_name);

	if (world_name != WORLDNAMELS)
		return;

	// No alphabet check: AccountLogIn refuses empty and full-width text, and any other password change_password stored must log in
	if (hb::server::login::note_line(hb::server::login::login_request_lines))
		hb::logger::log("Account Request Login: {}", hb::server::escape_log_text(name));

	const std::string address = hb::server::login::login_address(h); // before the reply: a failed send deletes the connection
	std::vector<character_summary> chars;
	auto status = AccountLogIn(h, name, password, chars);
	switch (status)
	{
	case LogIn::Ok:
	{
		// Configs go out before the login response: the response closes the socket
		send_balance_config(h);
		send_server_config(h);
		send_color_palette(h);

		char data[512] = {};
		char* cp2 = data;
		push(cp2, (int)chars.size());
		get_char_list(name, cp2, chars);
		send_login_msg(MsgId::ResponseLog, LogResMsg::Confirm, data, cp2 - data, h);
		break;
	}

	case LogIn::NoAcc:
		send_login_result(LogResMsg::NotExistingAccount, login_fail_reason::none, h);
		if (hb::server::login::note_line(hb::server::login::login_refused_lines))
			hb::logger::log("Account not found: '{}' from {}", hb::server::escape_log_text(name), address);
		break;

	case LogIn::NoPass:
		send_login_result(LogResMsg::PasswordMismatch, login_fail_reason::none, h);
		if (hb::server::login::note_line(hb::server::login::login_refused_lines))
			hb::logger::log("Password mismatch: account '{}' from {}", hb::server::escape_log_text(name), address);
		break;

	case LogIn::DbError:
	case LogIn::TooManyAttempts:
		send_login_result(LogResMsg::PasswordMismatch, hb::server::login::login_refusal_reason(status), h);
		break;
	}
}

void LoginServer::get_char_list(string acc, char*& cp2, const std::vector<character_summary>& chars)
{
	for (const auto& entry : chars)
	{
		hb::net::PacketLogCharacterEntry pktEntry{};
		hb::server::db::copy_text(pktEntry.name, hb::server::wire_text(entry.character_name));
		pktEntry.appearance = entry.appearance;
		pktEntry.sex = entry.sex;
		pktEntry.skin = entry.skin;
		pktEntry.level = entry.level;
		pktEntry.exp = entry.exp;
		hb::server::db::copy_text(pktEntry.map_name, hb::server::wire_text(entry.map_name));
		std::memcpy(cp2, &pktEntry, sizeof(pktEntry));
		cp2 += sizeof(pktEntry);
	}
}

LogIn LoginServer::AccountLogIn(int h, const std::string& account, const std::string& password, std::vector<character_summary>& chars)
{
	const std::string address = hb::server::login::login_address(h);

	// Before the database: a bot- account on a normal connection, or any other on a bot connection, is answered
	// as an unknown account (d-158)
	const bool bot_channel = hb::server::login::is_bot_login(h);
	if (!hb::server::login::account_fits_channel(account, bot_channel))
	{
		hb::server::login::log_wrong_channel("Login", account, bot_channel, address);
		return LogIn::NoAcc;
	}

	hb::server::login_attempts::address_allowance& allowance =
		bot_channel ? hb::server::login::bot_failed_logins : hb::server::login::failed_logins;
	const auto now = std::chrono::steady_clock::now();
	if (!allowance.permits(address, now))
	{
		if (hb::server::login::note_line(hb::server::login::too_many_logins_lines))
			hb::logger::warn<hb::log_channel::security>("Login refused: too many failed logins from {}{}", address,
				bot_channel ? " on the bot channel" : "");
		return LogIn::TooManyAttempts;
	}

	const LogIn status = check_account(account, password, chars);
	if (status == LogIn::NoAcc || status == LogIn::NoPass)
	{
		allowance.spend(address, now);
	}
	return status;
}

LogIn LoginServer::check_account(const std::string& acc, const std::string& pass, std::vector<character_summary>& chars)
{
	if (acc.size() == 0)
		return LogIn::NoAcc;

	if (pass.size() == 0)
		return LogIn::NoPass;

	// No stored account name or password is this long, so neither can match
	if (!hb::server::fits_field(acc, hb::shared::limits::AccountNameLen))
		return LogIn::NoAcc;

	if (!hb::server::fits_field(pass, hb::shared::limits::AccountPassLen))
		return LogIn::NoPass;

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	account_record account = {};
	switch (find_account(db, acc, account))
	{
	case row_lookup::found: break;
	case row_lookup::missing: return LogIn::NoAcc;
	case row_lookup::failed: return LogIn::DbError;
	}

	if (!PasswordHash::VerifyPassword(pass.c_str(), account.password_salt, account.password_hash)) {
		return LogIn::NoPass;
	}

	chars.clear();
	if (!list_character_summaries(db, acc, chars)) {
		return LogIn::DbError;
	}

	for (auto& entry : chars) {
		std::vector<equipped_item> equippedItems;
		if (load_equipped_item_appearances(db, entry.character_name, equippedItems)) {
			for (const auto& item : equippedItems) {
				if (item.item_id > 0 && item.item_id < MaxItemTypes && G_pGame->m_item_config_list[item.item_id] != nullptr) {
					auto* config = G_pGame->m_item_config_list[item.item_id];
					uint8_t color = static_cast<uint8_t>(item.item_color);
					switch (config->get_equip_pos()) {
					case EquipPos::Head:
						entry.appearance.helm_item_id = static_cast<int16_t>(item.item_id);
						entry.appearance.helm_display_id = config->m_display_id;
						entry.appearance.helm_color = color;
						break;
					case EquipPos::Body:
						entry.appearance.armor_item_id = static_cast<int16_t>(item.item_id);
						entry.appearance.armor_display_id = config->m_display_id;
						entry.appearance.armor_color = color;
						entry.appearance.hide_armor = (config->m_hide_armor != 0);
						break;
					case EquipPos::FullBody:
						entry.appearance.armor_item_id = static_cast<int16_t>(item.item_id);
						entry.appearance.armor_display_id = config->m_display_id;
						entry.appearance.mantle_color = 0;
						break;
					case EquipPos::Arms:
						entry.appearance.arm_item_id = static_cast<int16_t>(item.item_id);
						entry.appearance.arm_display_id = config->m_display_id;
						entry.appearance.arm_color = color;
						break;
					case EquipPos::Leggings:
						entry.appearance.pants_item_id = static_cast<int16_t>(item.item_id);
						entry.appearance.pants_display_id = config->m_display_id;
						entry.appearance.pants_color = color;
						entry.appearance.is_skirt = (config->m_is_skirt != 0);
						break;
					case EquipPos::Boots:
						entry.appearance.boots_item_id = static_cast<int16_t>(item.item_id);
						entry.appearance.boots_display_id = config->m_display_id;
						entry.appearance.boots_color = color;
						break;
					case EquipPos::RightHand:
					case EquipPos::TwoHand:
						entry.appearance.weapon_item_id = static_cast<int16_t>(item.item_id);
						entry.appearance.weapon_display_id = config->m_display_id;
						entry.appearance.weapon_color = color;
						break;
					case EquipPos::LeftHand:
						entry.appearance.shield_item_id = static_cast<int16_t>(item.item_id);
						entry.appearance.shield_display_id = config->m_display_id;
						entry.appearance.shield_color = color;
						break;
					case EquipPos::Back:
						entry.appearance.mantle_item_id = static_cast<int16_t>(item.item_id);
						entry.appearance.mantle_display_id = config->m_display_id;
						entry.appearance.mantle_color = color;
						break;
					default:
						break;
					}
				}
			}
		}
	}

	hb::logger::log("Account login: '{}'", hb::server::escape_log_text(acc));
	return LogIn::Ok;
}

void LoginServer::response_character(int h, char* data, size_t msg_size)
{
	char gender, skin, hairstyle, haircolor, under, str, vit, dex, intl, mag, chr;

	const auto* req = hb::net::PacketCast<hb::net::CreateCharacterRequest>(data, msg_size);
	if (!req)
	{
		refuse_short_request(h, "create character", msg_size, sizeof(hb::net::CreateCharacterRequest));
		return;
	}

	const std::string name(hb::server::wire_text(req->character_name));
	const std::string acc = hb::server::account_name_text(req->account_name);
	const std::string password(hb::server::wire_text(req->password));
	const std::string_view world_name = hb::server::wire_text(req->world_name);
	gender = static_cast<char>(req->gender);
	skin = static_cast<char>(req->skin);
	hairstyle = static_cast<char>(req->hairstyle);
	haircolor = static_cast<char>(req->haircolor);
	under = static_cast<char>(req->underware);
	str = static_cast<char>(req->str);
	vit = static_cast<char>(req->vit);
	dex = static_cast<char>(req->dex);
	intl = static_cast<char>(req->intl);
	mag = static_cast<char>(req->mag);
	chr = static_cast<char>(req->chr);

	if (world_name != WORLDNAMELS)
		return;

	{
		int total = str + vit + dex + intl + mag + chr;
		int expected_total = G_pGame->m_base_stat_total;
		int min_stat = G_pGame->m_base_stat_value;
		int max_stat = min_stat + G_pGame->m_max_creation_stat_value;

		if (total != expected_total
			|| str < min_stat || str > max_stat
			|| vit < min_stat || vit > max_stat
			|| dex < min_stat || dex > max_stat
			|| intl < min_stat || intl > max_stat
			|| mag < min_stat || mag > max_stat
			|| chr < min_stat || chr > max_stat)
		{
			if (hb::server::login::note_line(hb::server::login::creation_stats_lines))
				hb::logger::warn<hb::log_channel::security>(
					"Invalid creation stats from account '{}': total={} expected={} stats=({},{},{},{},{},{})",
					hb::server::escape_log_text(acc), total, expected_total, (int)str, (int)vit, (int)dex, (int)intl, (int)mag, (int)chr);
			send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::invalid_stats, h);
			return;
		}
	}

	namespace look = hb::shared::character_look;
	if (!look::is_gender(req->gender) || !look::is_skin(req->skin) || !look::is_hair_style(req->hairstyle)
		|| !look::is_new_hair_color(req->haircolor) || !look::is_underwear(req->underware))
	{
		if (hb::server::login::note_line(hb::server::login::creation_look_lines))
			hb::logger::warn<hb::log_channel::security>(
				"Invalid creation look from account '{}': gender={} skin={} hair={},{} underwear={}", hb::server::escape_log_text(acc),
				static_cast<int>(req->gender), static_cast<int>(req->skin), static_cast<int>(req->hairstyle),
				static_cast<int>(req->haircolor), static_cast<int>(req->underware));
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::none, h);
		return;
	}

	// Before any database call
	if (!hb::shared::credentials::is_valid_new_name(name))
	{
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::invalid_name, h);
		return;
	}

	if (hb::server::login::note_line(hb::server::login::create_character_lines))
		hb::logger::log("Request create new Character: {}", hb::server::escape_log_text(name));

	if (G_pGame->m_unsaved_sessions->refuses_login_write("Create character", acc)) {
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::server_error, h);
		return;
	}

	// One reply for every login failure, so it does not tell an unknown account from a wrong password
	std::vector<character_summary> chars;
	auto status = AccountLogIn(h, acc, password, chars);
	if (status != LogIn::Ok || chars.size() >= hb::shared::limits::MaxCharactersPerAccount)
	{
		send_login_result(LogResMsg::NewCharacterFailed, hb::server::login::login_refusal_reason(status), h);
		return;
	}

	switch (find_character_name(name))
	{
	case row_lookup::missing: break;
	case row_lookup::found:
		hb::logger::log("Character name '{}' already exists globally", hb::server::escape_log_text(name));
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::name_taken, h);
		return;
	case row_lookup::failed:
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::server_error, h);
		return;
	}

	for (const auto& entry : chars) {
		if (hb_strnicmp(entry.character_name, name.c_str(), hb::shared::limits::CharNameLen - 1) == 0) {
			send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::name_taken, h);
			return;
		}
	}

	// Validated before anything is written, so an invalid request leaves no rows
	const int player_class = static_cast<int>(req->class_type);
	if (!hb::shared::character_class::is_valid_player_class(player_class))
	{
		hb::logger::warn<hb::log_channel::security>(
			"Invalid class_type {} from account '{}'", player_class, hb::server::escape_log_text(acc));
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::invalid_class, h);
		return;
	}

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr) {
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::server_error, h);
		return;
	}

	// Read the actual stored account_name so the FK constraint matches exactly.
	// acc was lowercased earlier but the accounts table may store original case.
	account_record storedAccount = {};
	if (find_account(db, acc, storedAccount) != row_lookup::found) {
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::server_error, h);
		return;
	}

	character_state state = {};
	std::snprintf(state.account_name, sizeof(state.account_name), "%s", storedAccount.name);
	hb::server::db::copy_text(state.character_name, name);
	std::snprintf(state.profile, sizeof(state.profile), "__________");
	std::snprintf(state.location, sizeof(state.location), "NONE");
	std::snprintf(state.map_name, sizeof(state.map_name), "default");
	state.map_x = -1;
	state.map_y = -1;
	state.hp = hb::shared::calc::max_hp(G_pGame->m_formula_engine,
		hb::shared::calc::vit{(double)vit}, hb::shared::calc::level{1.0},
		hb::shared::calc::str{(double)str}, hb::shared::calc::angelic_str{0.0});
	state.mp = hb::shared::calc::max_mp(G_pGame->m_formula_engine,
		hb::shared::calc::mag{(double)mag}, hb::shared::calc::angelic_mag{0.0},
		hb::shared::calc::level{1.0}, hb::shared::calc::intel{(double)intl},
		hb::shared::calc::angelic_int{0.0});
	state.sp = hb::shared::calc::max_sp(G_pGame->m_formula_engine,
		hb::shared::calc::str{(double)str}, hb::shared::calc::angelic_str{0.0},
		hb::shared::calc::level{1.0});
	state.level = 1;
	state.rating = 0;
	state.str = str;
	state.intl = intl;
	state.vit = vit;
	state.dex = dex;
	state.mag = mag;
	state.chr = chr;
	state.luck = G_pGame->m_loaded_server_config.values.character.starting_luck;
	state.exp = 0;
	state.lu_pool = 0;
	state.enemy_kill_count = 0;
	state.pk_count = 0;
	state.reward_gold = 0;
	state.down_skill_index = -1;
	state.id_num1 = 0;
	state.id_num2 = 0;
	state.id_num3 = 0;
	state.sex = gender;
	state.skin = skin;
	state.hair_style = hairstyle;
	state.hair_color = haircolor;
	state.underwear = under;
	state.hunger_status = 100;
	state.timeleft_rating = 0;
	state.timeleft_force_recall = 0;
	state.timeleft_firm_stamina = 0;
	state.penalty_block_year = 0;
	state.penalty_block_month = 0;
	state.penalty_block_day = 0;
	state.quest_number = 0;
	state.quest_id = 0;
	state.current_quest_count = 0;
	state.quest_reward_type = 0;
	state.quest_reward_amount = 0;
	state.contribution = 0;
	state.war_contribution = 0;
	state.quest_completed = 0;
	state.special_event_id = 200081;
	state.super_attack_left = 0;
	state.special_ability_time = SpecialAbilityTimeSec;
	std::snprintf(state.locked_map_name, sizeof(state.locked_map_name), "NONE");
	state.locked_map_time = 0;
	state.crusade_job = 0;
	state.crusade_guid = 0;
	state.construct_point = 0;
	state.dead_penalty_time = 0;
	state.party_id = 0;
	state.gizon_item_upgrade_left = 0;
	state.appearance.clear();
	state.appearance.underwear_type = static_cast<uint8_t>(state.underwear);
	state.appearance.hair_color = static_cast<uint8_t>(state.hair_color);
	state.appearance.hair_style = static_cast<uint8_t>(state.hair_style);
	state.appearance.skin_color = static_cast<uint8_t>(state.skin);

	std::vector<item_row> items;
	for (const auto& entry : G_pGame->m_creation_items)
	{
		if (entry.class_type != hb::shared::character_class::all
			&& entry.class_type != player_class)
			continue;

		if (entry.gender_limit != 0 && entry.gender_limit != gender)
			continue;

		if (entry.item_id <= 0 || entry.item_id >= MaxItemTypes
			|| G_pGame->m_item_config_list[entry.item_id] == nullptr)
		{
			hb::logger::warn("Creation item_id {} not found in item config, skipping", entry.item_id);
			continue;
		}

		item_row item = {};
		item.slot = static_cast<int>(items.size());
		item.item_id = entry.item_id;
		item.count = entry.count;
		item.touch_effect_type = 0;
		item.touch_effect_value1 = 0;
		item.touch_effect_value2 = 0;
		item.touch_effect_value3 = 0;
		item.item_color = entry.item_color;
		item.spec_effect_value1 = 0;
		item.spec_effect_value2 = 0;
		item.spec_effect_value3 = 0;
		item.cur_durability = (entry.durability > 0)
			? entry.durability
			: G_pGame->m_item_config_list[entry.item_id]->m_durability;
		item.custom_made = 0;
		item.prefix_type = 0;
		item.prefix_value = 0;
		item.secondary_type = 0;
		item.secondary_value = 0;
		item.enchant_bonus = 0;
		item.pos_x = 40;
		item.pos_y = 30;
		item.is_equipped = entry.is_equipped;
		items.push_back(item);
	}

	std::vector<indexed_value> positionsX;
	std::vector<indexed_value> positionsY;
	std::vector<indexed_value> equips;
	for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
		indexed_value pos_x = {};
		indexed_value pos_y = {};
		indexed_value equip = {};
		pos_x.index = i;
		pos_y.index = i;
		equip.index = i;
		pos_x.value = 40;
		pos_y.value = 30;
		equip.value = 0;
		for (const auto& it : items) {
			if (it.slot == i) {
				equip.value = it.is_equipped;
				break;
			}
		}
		positionsX.push_back(pos_x);
		positionsY.push_back(pos_y);
		equips.push_back(equip);
	}

	std::vector<indexed_value> magicMastery;
	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++) {
		indexed_value entry = {};
		entry.index = i;
		entry.value = 0;
		magicMastery.push_back(entry);
	}

	std::vector<indexed_value> skillMastery;
	std::vector<indexed_value> skillSsn;
	const char* skillSeed = "0 0 0 3 20 24 0 24 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0";
	char skillBuf[512] = {};
	std::snprintf(skillBuf, sizeof(skillBuf), "%s", skillSeed);
	char* token = std::strtok(skillBuf, " " );
	int skillIndex = 0;
	while (token != nullptr && skillIndex < hb::shared::limits::MaxSkillType) {
		indexed_value entry = {};
		entry.index = skillIndex;
		entry.value = std::atoi(token);
		skillMastery.push_back(entry);
		skillIndex++;
		token = std::strtok(nullptr, " " );
	}
	for (; skillIndex < hb::shared::limits::MaxSkillType; skillIndex++) {
		indexed_value entry = {};
		entry.index = skillIndex;
		entry.value = 0;
		skillMastery.push_back(entry);
	}
	for(int i = 0; i < hb::shared::limits::MaxSkillType; i++) {
		indexed_value entry = {};
		entry.index = i;
		entry.value = 0;
		skillSsn.push_back(entry);
	}

	// One transaction, so a failed create leaves no partial character behind
	bool ok = hb::server::db::player_begin(db);
	if (ok) {
		ok = insert_character_state(db, state)
			&& insert_character_items(db, name, items)
			&& insert_character_item_positions(db, name, positionsX, positionsY)
			&& insert_character_item_equips(db, name, equips)
			&& insert_character_magic_mastery(db, name, magicMastery)
			&& insert_character_skill_mastery(db, name, skillMastery)
			&& insert_character_skill_ssn(db, name, skillSsn);
		if (ok)
			ok = hb::server::db::player_commit(db);
		else
			hb::server::db::player_rollback(db);
	}

	G_pGame->m_unsaved_sessions->absorb_writes(*db, acc, std::chrono::steady_clock::now());

	if (!ok) {
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::server_error, h);
		return;
	}

	character_summary summary = {};
	hb::server::db::copy_text(summary.character_name, name);
	summary.appearance = state.appearance;
	summary.sex = static_cast<uint16_t>(state.sex);
	summary.skin = static_cast<uint16_t>(state.skin);
	summary.level = static_cast<uint16_t>(state.level);
	summary.exp = state.exp;
	std::snprintf(summary.map_name, sizeof(summary.map_name), "%s", state.map_name);
	chars.push_back(summary);

	char resp_data[512] = {};
	char* cp2 = resp_data;
	push(cp2, state.character_name, hb::shared::limits::CharNameLen);
	push(cp2, (int)chars.size());
	get_char_list(acc, cp2, chars);
	send_login_msg(MsgId::ResponseLog, LogResMsg::NewCharacterCreated, resp_data, cp2 - resp_data, h);
}

/// <summary>Whether a session of the game holds the character.</summary>
/// <tags>login, character delete</tags>
/// <remarks>A session has the name from just before its character loads until it is deleted.</remarks>
static bool is_character_in_game(const std::string& name)
{
	return std::any_of(std::begin(G_pGame->m_client_list), std::end(G_pGame->m_client_list), [&](const CClient* client)
		{ return client != nullptr && hb_strnicmp(client->m_char_name, name.c_str(), hb::shared::limits::CharNameLen - 1) == 0; });
}

void LoginServer::delete_character(int h, char* data, size_t msg_size)
{
	const auto* req = hb::net::PacketCast<hb::net::DeleteCharacterRequest>(data, msg_size);
	if (!req)
	{
		refuse_short_request(h, "delete character", msg_size, sizeof(hb::net::DeleteCharacterRequest));
		return;
	}

	const std::string name(hb::server::wire_text(req->character_name));
	const std::string acc = hb::server::account_name_text(req->account_name);
	const std::string password(hb::server::wire_text(req->password));

	if (hb::server::login::note_line(hb::server::login::delete_character_lines))
		hb::logger::log("Request delete Character: {}", hb::server::escape_log_text(name));

	if (G_pGame->m_unsaved_sessions->refuses_login_write("Delete character", acc)) {
		refuse_character_request(h, login_fail_reason::server_error);
		return;
	}

	std::vector<character_summary> chars;
	auto status = AccountLogIn(h, acc, password, chars);
	if (status != LogIn::Ok)
	{
		refuse_character_request(h, hb::server::login::login_refusal_reason(status));
		return;
	}

	// Only a character of this account: player.db holds every account's characters in one table.
	// The comparison reads CharNameLen - 1 characters, so a longer name must not reach it.
	const bool owned = hb::server::fits_field(name, hb::shared::limits::CharNameLen)
		&& std::any_of(chars.begin(), chars.end(), [&](const character_summary& entry)
		{ return hb_strnicmp(entry.character_name, name.c_str(), hb::shared::limits::CharNameLen - 1) == 0; });
	if (!owned) {
		if (hb::server::login::note_line(hb::server::login::delete_unowned_lines))
			hb::logger::warn<hb::log_channel::security>(
				"Character delete refused: account '{}' does not own character '{}'",
				hb::server::escape_log_text(acc),
				hb::server::escape_log_text(name));
		refuse_character_request(h, login_fail_reason::no_such_character);
		return;
	}

	// The session holds the character: a deletion under it would leave a player in the game whose saves have no row
	// (HH-0501), and the parked data of a blocked account still needs its row (HH-0505)
	if (is_character_in_game(name) || G_pGame->m_unsaved_sessions->blocks_character(name)) {
		if (hb::server::login::note_line(hb::server::login::delete_in_game_lines))
			hb::logger::warn<hb::log_channel::security>(
				"Character delete refused: '{}' of account '{}' is in the game or has unsaved data",
				hb::server::escape_log_text(name),
				hb::server::escape_log_text(acc));
		refuse_character_request(h, login_fail_reason::server_error);
		return;
	}

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr || !delete_character_data(db, acc, name)) {
		// A delete that matched no row sets no error of its own, so this is the connection's last one
		if (db != nullptr && hb::server::login::note_line(hb::server::login::delete_failed_lines))
			hb::logger::error("Character delete failed: account '{}' character '{}', last database error: {}",
				hb::server::escape_log_text(acc), hb::server::escape_log_text(name), db->last_error());
		if (db != nullptr)
			G_pGame->m_unsaved_sessions->absorb_writes(*db, acc, std::chrono::steady_clock::now());
		refuse_character_request(h, login_fail_reason::server_error);
		return;
	}
	hb::server::login::drop_game_entries(*G_pGame, acc, name);
	G_pGame->m_forced_logout.locks.clear(name);

	for (auto it = chars.begin(); it != chars.end();) {
		if (hb_strnicmp(it->character_name, name.c_str(), hb::shared::limits::CharNameLen - 1) == 0) {
			it = chars.erase(it);
			continue;
		}
		++it;
	}

	char resp_data[512] = {};
	char* cp2 = resp_data;
	push(cp2, (int)chars.size());
	get_char_list(acc, cp2, chars);
	send_login_msg(MsgId::ResponseLog, LogResMsg::CharacterDeleted, resp_data, cp2 - resp_data, h);
}

void LoginServer::change_password(int h, char* data, size_t msg_size)
{
	const auto* req = hb::net::PacketCast<hb::net::ChangePasswordRequest>(data, msg_size);
	if (!req)
	{
		refuse_short_request(h, "change password", msg_size, sizeof(hb::net::ChangePasswordRequest));
		return;
	}

	const std::string acc = hb::server::account_name_text(req->account_name);
	const std::string password(hb::server::wire_text(req->password));
	const std::string new_pw(hb::server::wire_text(req->new_password));
	const std::string new_pw_conf(hb::server::wire_text(req->new_password_confirm));

	if (hb::server::login::note_line(hb::server::login::change_password_lines))
		hb::logger::log("Request change password: {}", hb::server::escape_log_text(acc));

	if (G_pGame->m_unsaved_sessions->refuses_login_write("Change password", acc)) {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::server_error, h);
		return;
	}

	std::vector<character_summary> chars;
	auto status = AccountLogIn(h, acc, password, chars);
	if (status != LogIn::Ok) {
		const std::uint8_t reason = hb::server::login::login_refusal_reason(status);
		send_login_result(LogResMsg::PasswordChangeFail, (reason != login_fail_reason::none) ? reason : login_fail_reason::wrong_password, h);
		return;
	}

	if (new_pw != new_pw_conf) {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::passwords_differ, h);
		return;
	}

	if (!hb::shared::credentials::is_valid_new_password(new_pw))
	{
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::invalid_password, h);
		return;
	}

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr) {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::server_error, h);
		return;
	}

	char newSalt[PasswordHash::SaltHexLen] = {};
	char newHash[PasswordHash::HashHexLen] = {};
	if (!PasswordHash::GenerateSalt(newSalt, sizeof(newSalt)) ||
		!PasswordHash::HashPassword(new_pw.c_str(), newSalt, newHash, sizeof(newHash))) {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::server_error, h);
		return;
	}

	const bool password_updated = update_account_password(db, acc, newHash, newSalt);
	G_pGame->m_unsaved_sessions->absorb_writes(*db, acc, std::chrono::steady_clock::now());
	if (password_updated) {
		hb::server::login::drop_game_entries(*G_pGame, acc);
		hb::server::forced_logout::drop_held(*G_pGame, acc);
		send_login_result(LogResMsg::PasswordChangeSuccess, login_fail_reason::none, h);
	}
	else {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::server_error, h);
	}
}

void LoginServer::create_new_account(int h, char* data, size_t msg_size)
{
	if (G_pGame->_lclients[h] == 0)
		return;

	const auto* req = hb::net::PacketCast<hb::net::CreateAccountRequest>(data, msg_size);
	if (!req)
	{
		refuse_short_request(h, "create account", msg_size, sizeof(hb::net::CreateAccountRequest));
		return;
	}

	const std::string name = hb::server::account_name_text(req->account_name);
	const std::string password(hb::server::wire_text(req->password));
	const std::string_view email_addr = hb::server::wire_text(req->email);

	// The bot channel creates only bot-NNNNNN accounts; the normal rules keep refusing the hyphen, so no user can (d-158)
	const bool bot_channel = hb::server::login::is_bot_login(h);
	const bool name_allowed = bot_channel ? hb::shared::net::bot::is_bot_account_name(name)
		: hb::shared::credentials::is_valid_new_name(name);
	if (!name_allowed)
	{
		// Logged, capped, for either wrong channel: a non-bot name on the bot port, or a bot- name on the normal port (as login does)
		if (bot_channel || hb::shared::net::bot::has_bot_prefix(name))
			hb::server::login::log_wrong_channel("Account creation", name, bot_channel, hb::server::login::login_address(h));
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::invalid_name, h);
		return;
	}

	if (!hb::shared::credentials::is_valid_new_password(password))
	{
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::invalid_password, h);
		return;
	}

	if (email_addr.empty() || !hb::server::fits_field(email_addr, hb::shared::limits::AccountEmailLen))
	{
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::none, h);
		return;
	}

	const std::string address = hb::server::login::login_address(h);
	const auto now = std::chrono::steady_clock::now();
	// The bot channel proved the shared secret: its creations spend none of the address's allowances (HH-0651)
	if (!bot_channel
		&& (!hb::server::login::account_creations.permits(address, now) || !hb::server::login::taken_names.permits(address, now)))
	{
		if (hb::server::login::note_line(hb::server::login::too_many_accounts_lines))
			hb::logger::warn<hb::log_channel::security>("Account creation refused: too many from {}", address);
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::too_many_attempts, h);
		return;
	}

	if (hb::server::login::note_line(hb::server::login::create_account_lines))
		hb::logger::log("Request create new Account: {}", hb::server::escape_log_text(name));

	if (G_pGame->m_unsaved_sessions->refuses_login_write("Create account", name)) {
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::server_error, h);
		return;
	}

	switch (find_account_name(name))
	{
	case row_lookup::missing: break;
	case row_lookup::found:
		if (!bot_channel)
			hb::server::login::taken_names.spend(address, now);
		if (hb::server::login::note_line(hb::server::login::account_taken_lines))
			hb::logger::log("Account creation failed: '{}' already exists", hb::server::escape_log_text(name));
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::name_taken, h);
		return;
	case row_lookup::failed:
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::server_error, h);
		return;
	}

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr) {
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::server_error, h);
		return;
	}

	account_record acct_data = {};
	hb::server::db::copy_text(acct_data.name, name);

	char salt[PasswordHash::SaltHexLen] = {};
	char hash[PasswordHash::HashHexLen] = {};
	if (!PasswordHash::GenerateSalt(salt, sizeof(salt)) ||
		!PasswordHash::HashPassword(password.c_str(), salt, hash, sizeof(hash))) {
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::server_error, h);
		return;
	}
	std::snprintf(acct_data.password_hash, sizeof(acct_data.password_hash), "%s", hash);
	std::snprintf(acct_data.password_salt, sizeof(acct_data.password_salt), "%s", salt);
	hb::server::db::copy_text(acct_data.email, email_addr);

	hb::time::local_time sysTime{};
	sysTime = hb::time::local_time::now();
	hb::time::format_timestamp(sysTime, acct_data.created_at, sizeof(acct_data.created_at));
	hb::time::format_timestamp(sysTime, acct_data.password_changed_at, sizeof(acct_data.password_changed_at));
	hb::server::db::copy_text(acct_data.last_ip, address);

	const bool account_inserted = insert_account_record(db, acct_data);
	G_pGame->m_unsaved_sessions->absorb_writes(*db, name, std::chrono::steady_clock::now());
	if (!account_inserted) {
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::server_error, h);
		return;
	}

	if (!bot_channel)
		hb::server::login::account_creations.spend(address, now);
	send_login_result(LogResMsg::NewAccountCreated, login_fail_reason::none, h);
}

void LoginServer::send_login_msg(uint32_t msg_id, uint16_t msg_type, char* data, size_t sz, int h)
{

	int ret;
	char* cp;
	int index = h;

	if (!G_pGame->_lclients[h])
		return;

	std::memset(G_cData50000, 0, sizeof(G_cData50000));

	auto* header = reinterpret_cast<hb::net::PacketHeader*>(G_cData50000);
	header->msg_id = msg_id;
	header->msg_type = msg_type;

	cp = reinterpret_cast<char*>(G_cData50000) + sizeof(hb::net::PacketHeader);

	if (sz)
		memcpy((char*)cp, data, sz);

	if (true)
	{
		ret = G_pGame->_lclients[index]->sock->send_msg(G_cData50000, sz + 6);

		switch (ret)
		{
		case sock::Event::QueueFull:
		case sock::Event::SocketError:
		case sock::Event::CriticalError:
		case sock::Event::SocketClosed:
			hb::logger::log("Login Connection Lost on Send ({})", index);
			delete G_pGame->_lclients[index];
			G_pGame->_lclients[index] = 0;
			return;
		}
	}
}

void LoginServer::send_login_result(uint16_t code, uint8_t reason, int h)
{
	hb::net::PacketLogResult pkt{};
	pkt.reason = reason;
	send_login_msg(MsgId::ResponseLog, code, reinterpret_cast<char*>(&pkt) + sizeof(pkt.header),
		sizeof(pkt) - sizeof(pkt.header), h);
}

void LoginServer::refuse_locked_character(int h, [[maybe_unused]] std::uint32_t seconds)
{
	// The reply that says how long waits for protocol 7
	refuse_character_request(h, login_fail_reason::server_error);
}

void LoginServer::refuse_character_request(int h, std::uint8_t reason)
{
	send_login_result(LogResMsg::PasswordMismatch, reason, h);
}

void LoginServer::send_balance_config(int h)
{
	if (!G_pGame->_lclients[h]) return;

	auto serialized = G_pGame->m_formula_engine.serialize();
	if (serialized.empty()) return;

	std::vector<char> buf(sizeof(hb::net::PacketHeader) + serialized.size(), 0);
	auto* header = reinterpret_cast<hb::net::PacketHeader*>(buf.data());
	header->msg_id = MsgId::BalanceConfigContents;
	header->msg_type = MsgType::Confirm;
	std::memcpy(buf.data() + sizeof(hb::net::PacketHeader), serialized.data(), serialized.size());

	G_pGame->_lclients[h]->sock->send_msg(buf.data(), static_cast<int>(buf.size()));
}

void LoginServer::send_server_config(int h)
{
	if (!G_pGame->_lclients[h]) return;

	hb::net::PacketServerConfigUpdate pkt{};
	pkt.header.msg_id = MsgId::ServerConfigUpdate;
	pkt.header.msg_type = MsgType::Confirm;
	pkt.max_stats = static_cast<int16_t>(G_pGame->m_max_stat_value);
	pkt.max_level = static_cast<int32_t>(G_pGame->m_max_level);
	pkt.max_bank_items = static_cast<int16_t>(G_pGame->m_max_bank_items);
	pkt.base_stat_value = static_cast<int16_t>(G_pGame->m_base_stat_value);
	pkt.max_creation_stat_value = static_cast<int16_t>(G_pGame->m_max_creation_stat_value);
	pkt.creation_stat_points = static_cast<int16_t>(G_pGame->m_creation_stat_points);

	G_pGame->_lclients[h]->sock->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
}

void LoginServer::send_color_palette(int h)
{
	if (!G_pGame->_lclients[h]) return;
	if (G_pGame->m_color_palette.empty()) return;

	constexpr size_t headerSize = sizeof(hb::net::PacketColorPaletteConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketColorPaletteConfigEntry);
	constexpr size_t maxEntriesPerPacket = (hb::shared::limits::ConfigPageSize - headerSize) / entrySize;

	size_t totalColors = G_pGame->m_color_palette.size();
	size_t colorsSent = 0;
	uint16_t packetIndex = 0;

	while (colorsSent < totalColors)
	{
		std::vector<char> buf(headerSize + maxEntriesPerPacket * entrySize, 0);

		auto* pktHeader = reinterpret_cast<hb::net::PacketColorPaletteConfigHeader*>(buf.data());
		pktHeader->header.msg_id = MsgId::ColorPaletteConfigContents;
		pktHeader->header.msg_type = MsgType::Confirm;
		pktHeader->totalColors = static_cast<uint16_t>(totalColors);
		pktHeader->packetIndex = packetIndex;

		auto* entries = reinterpret_cast<hb::net::PacketColorPaletteConfigEntry*>(buf.data() + headerSize);
		uint16_t entriesInPacket = 0;

		for (size_t i = colorsSent; i < totalColors && entriesInPacket < maxEntriesPerPacket; i++)
		{
			entries[entriesInPacket].colorId = G_pGame->m_color_palette[i].color_id;
			entries[entriesInPacket].r = G_pGame->m_color_palette[i].r;
			entries[entriesInPacket].g = G_pGame->m_color_palette[i].g;
			entries[entriesInPacket].b = G_pGame->m_color_palette[i].b;
			entriesInPacket++;
		}

		pktHeader->colorCount = entriesInPacket;
		size_t packetSize = headerSize + (entriesInPacket * entrySize);

		G_pGame->_lclients[h]->sock->send_msg(buf.data(), static_cast<int>(packetSize));

		colorsSent += entriesInPacket;
		packetIndex++;
	}
}

void LoginServer::request_enter_game(int h, char* data, size_t msg_size)
{
	hb::server::login::version_refusal refusal;
	const auto* req = hb::server::login::admit_versioned_request<hb::net::PacketRequestEnterGame>(data, msg_size, refusal);
	if (!req)
	{
		hb::server::login::refuse_version(*this, h, "enter-game", refusal);
		return;
	}

	// The map and level come from the character's saved state when the game connection loads it, not from here.
	const std::string name(hb::server::wire_text(req->character_name));
	const std::string acc = hb::server::account_name_text(req->account_name);
	const std::string pass(hb::server::wire_text(req->password));
	const std::string_view ws_name = hb::server::wire_text(req->world_name);
	const bool force_login = (req->force_login != 0);

	char resp_data[112] = {};

	if (hb::server::login::note_line(hb::server::login::enter_game_lines))
		hb::logger::log("Request enter Game: {}", hb::server::escape_log_text(name));

	if (G_pGame->m_unsaved_sessions->refuses_entry("Enter game", acc)) {
		refuse_character_request(h, login_fail_reason::server_error);
		return;
	}

	std::vector<character_summary> chars;
	auto status = AccountLogIn(h, acc, pass, chars);
	if (status != LogIn::Ok)
	{
		refuse_character_request(h, hb::server::login::login_refusal_reason(status));
		return;
	}

	if (ws_name != WORLDNAMELS)
	{
		refuse_character_request(h, login_fail_reason::wrong_world);
		return;
	}

	// Only a character of this account may be entered; `chars` is the account's own list, loaded after the
	// password verified. Refused like the other enter-game failures above.
	// The size check also refuses a full-width name with no NUL, which request_init_player_handler would read one short.
	const bool owns_character = hb::server::fits_field(name, hb::shared::limits::CharNameLen) && std::any_of(chars.begin(), chars.end(), [&](const character_summary& entry) {
		const std::string_view owned = hb::server::wire_text(entry.character_name);
		return owned.size() == name.size()
			&& hb_strnicmp(owned.data(), name.data(), owned.size()) == 0;
	});
	if (!owns_character)
	{
		if (hb::server::login::note_line(hb::server::login::enter_unowned_lines))
			hb::logger::warn<hb::log_channel::security>("Enter-game refused: account '{}' has no character '{}'",
				hb::server::escape_log_text(acc), hb::server::escape_log_text(name));
		refuse_character_request(h, login_fail_reason::no_such_character);
		return;
	}

	// After the password, so a stranger learns nothing; before the takeover, which would end a session for nothing
	if (G_pGame->m_unsaved_sessions->refuses_blocked("Enter game", acc)) {
		refuse_character_request(h, login_fail_reason::server_error);
		return;
	}

	// What the character's effects had left when it was forced out; before anything is done to the session (HH-0465)
	const std::uint32_t locked = G_pGame->m_forced_logout.locks.seconds_left(name, std::chrono::steady_clock::now());
	if (locked != 0) {
		if (hb::server::login::note_line(hb::server::login::enter_locked_lines))
			hb::logger::log("Enter-game refused: '{}' is held, paralysed or poisoned for {} more s", hb::server::escape_log_text(name), locked);
		refuse_locked_character(h, locked);
		return;
	}

	// Another login to the account waits until the body has left; a forced one makes a session that fights a body first
	if (hb::server::forced_logout::must_wait(*G_pGame, acc, force_login)) {
		hb::server::forced_logout::hold_login(*G_pGame, h, acc, data, msg_size);
		return;
	}

	// The account already in the game: without force_login the player is asked first (AccountInUse, d-079); with it
	// (the prompt's yes, or the client's own resend on a server change) that session is closed and this one enters.
	for(int i = 0; i < MaxClients; i++)
	{
		if (!G_pGame->m_client_list[i])
			continue;

		if (string(G_pGame->m_client_list[i]->m_account_name) == acc)
		{
			if (!force_login)
			{
				send_login_result(EnterGameRes::AccountInUse, login_fail_reason::none, h);
				return;
			}
			// Saved before it is closed: a session whose data cannot be stored stays, or this login would load the older
			// rows (HH-0503). The player is asked again, and may retry until the save works or the session ends.
			G_pGame->m_client_list[i]->m_saved_rows.verify_next();
			if (!local_save_player_data(i))
			{
				if (hb::server::login::note_line(hb::server::login::enter_unsaved_lines))
					hb::logger::error<hb::log_channel::security>("Enter-game refused: the session of account '{}' from {} could not be saved and stays in the game; the new login is from {}",
						hb::server::escape_log_text(acc), G_pGame->m_client_list[i]->m_ip_address, hb::server::login::login_address(h));
				send_login_result(EnterGameRes::AccountInUse, login_fail_reason::none, h);
				return;
			}
			hb::logger::warn<hb::log_channel::security>("Enter-game: the session of account '{}' (char '{}') from {} closed with data save, taken over from {}",
				hb::server::escape_log_text(acc), hb::server::escape_log_text(G_pGame->m_client_list[i]->m_char_name),
				G_pGame->m_client_list[i]->m_ip_address, hb::server::login::login_address(h));
			G_pGame->delete_client(i, true, true);
			break;
		}
	}

	// A bot is sent back to the bot port, where its game connection passes the handshake again (HH-0651)
	const bool bot_channel = hb::server::login::is_bot_login(h);
	hb::net::EnterGameResponseData enterResp{};
	if (bot_channel)
	{
		hb::server::db::copy_text(enterResp.server_ip, hb::server::bot_admission::listen_ip);
		enterResp.server_port = hb::server::bot_admission::listen_port();
	}
	else
	{
		hb::server::db::copy_text(enterResp.server_ip, hb::server::wire_text(G_pGame->m_game_listen_ip));
		enterResp.server_port = static_cast<uint16_t>(G_pGame->m_game_listen_port);
	}
	std::snprintf(enterResp.server_name, sizeof(enterResp.server_name), "%s", WORLDNAMELS2);

	// copied now: a failed send deletes the login client
	const std::string source_ip = hb::server::login::login_address(h);

	std::memcpy(resp_data, &enterResp, sizeof(enterResp));
	send_login_msg(MsgId::ResponseLog, EnterGameRes::Confirm, resp_data, sizeof(enterResp), h);

	// Only a Confirm that went out opens the game port: send_login_msg deletes the login client on failure.
	// The record admits this account, character, source IP and password once, within CGame::game_entry_ttl_ms.
	if (G_pGame->_lclients[h] && !source_ip.empty())
	{
		hb::server::login::admit_game_entry(*G_pGame, acc, name, source_ip, pass, bot_channel);
	}
}

/// <summary>The result of one save transaction: whose fault the failure was comes from the database's own error.</summary>
static hb::server::db::save_result db_save_result(bool saved, const hb::server::db::player_db& db)
{
	if (saved) return hb::server::db::save_result::saved;
	return db.failure().kind == hb::server::db::failure_kind::own_data ? hb::server::db::save_result::own_data
		: hb::server::db::save_result::database;
}

hb::server::db::save_result LoginServer::save_player_data(CClient& client)
{
	using hb::server::db::save_result;

	// A connection that never logged in has no character to save: request_init_player_handler sets the names only
	// just before it loads the character, and every earlier failure deletes the client unsaved (HH-0176)
	if (client.m_account_name[0] == '\0' || client.m_char_name[0] == '\0') return save_result::saved;

	hb::server::unsaved::unsaved_sessions& unsaved = *G_pGame->m_unsaved_sessions;
	if (unsaved.is_down()) return save_result::skipped;

	// open_player_database logs when there is no player database
	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr) return save_result::database;

	const auto now = std::chrono::steady_clock::now();
	unsaved.absorb_writes(*db, client.m_account_name, now); // an earlier write's outcome is not this save's
	if (unsaved.is_down()) return save_result::skipped;
	unsaved.before_save(client.m_account_name, now);

	const save_result character = db_save_result(save_character_snapshot(db, &client), *db);
	if (character != save_result::saved) {
		hb::logger::error("save_character_snapshot failed: Account({}) Char({}) Error({})", hb::server::escape_log_text(client.m_account_name),
			hb::server::escape_log_text(client.m_char_name), db->last_error());
	}
	unsaved.note_write(client.m_account_name, character, *db, std::chrono::steady_clock::now());

	save_result block_list = save_result::saved;
	if (client.m_block_list_dirty) {
		block_list = save_result::skipped;
		if (!unsaved.is_down()) {
			block_list = db_save_result(save_block_list(db, client.m_account_name, client.m_blocked_accounts_list), *db);
			unsaved.absorb_writes(*db, client.m_account_name, std::chrono::steady_clock::now());
		}
		if (block_list == save_result::saved) client.m_block_list_dirty = false;
	}

	const save_result result = character != save_result::saved ? character : block_list;
	if (result == save_result::saved) unsaved.note_saved(client);
	return result;
}

bool LoginServer::save_player_group(const std::vector<CClient*>& clients)
{
	using hb::server::db::save_result;

	hb::server::unsaved::unsaved_sessions& unsaved = *G_pGame->m_unsaved_sessions;
	// One character twice would be written twice in one transaction, and which of the two stays is chance
	std::vector<std::string> names;
	for (const CClient* client : clients) {
		std::string name = client->m_char_name;
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
		names.push_back(std::move(name));
	}
	std::sort(names.begin(), names.end());
	if (std::adjacent_find(names.begin(), names.end()) != names.end()) {
		hb::logger::error("Two sessions of one character are in one group, its players are saved one by one");
		return false;
	}
	const auto is_nameless = [](const CClient* client) { return client->m_account_name[0] == '\0' || client->m_char_name[0] == '\0'; };
	if (clients.empty() || unsaved.is_down() || std::any_of(clients.begin(), clients.end(), is_nameless)) return false;

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr) return false;

	const auto now = std::chrono::steady_clock::now();
	unsaved.absorb_writes(*db, clients.front()->m_account_name, now); // an earlier write's outcome is not this save's
	if (unsaved.is_down()) return false;
	for (const CClient* client : clients) unsaved.before_save(client->m_account_name, now);

	const auto write = [&](CClient* client) {
		return write_character_rows(db, client) && (!client->m_block_list_dirty || write_block_list(db, client->m_account_name, client->m_blocked_accounts_list));
	};
	bool saved = hb::server::db::player_begin(db);
	if (saved && !std::all_of(clients.begin(), clients.end(), write)) {
		hb::server::db::player_rollback(db);
		saved = false;
	}
	saved = saved && hb::server::db::player_commit(db);
	for (CClient* client : clients) client->m_saved_rows.note_ended(*db);
	if (!saved) {
		// The outcome stays in db: the first of the single saves that follow probes for it
		hb::logger::warn("The save of {} player(s) in one transaction failed and is rolled back", clients.size());
		return false;
	}
	// Only now: a block is never lifted before its rows are committed
	for (CClient* client : clients) {
		unsaved.note_write(client->m_account_name, save_result::saved, *db, std::chrono::steady_clock::now());
		client->m_block_list_dirty = false;
		unsaved.note_saved(*client);
	}
	return true;
}

bool LoginServer::local_save_player_data(int h)
{
	CClient* client = G_pGame->m_client_list[h];
	return client == nullptr || save_player_data(*client) == hb::server::db::save_result::saved;
}

namespace hb::server::login
{

namespace sock = hb::shared::net::socket;
using namespace hb::server::msg;

bool accept_login_from_async(CGame& game, asio::ip::tcp::socket&& peer, bool is_bot)
{
	if (game.m_is_game_started == false) return false;

	for(int i = 0; i < MaxClientLoginSock; i++)
	{
		auto& p = game._lclients[i];
		if (!p)
		{
			p = new LoginClient(G_pIOPool->get_context());
			p->connection_id = ++game.m_last_connection_id;
			p->accept_time = GameClock::GetTimeMS();
			p->is_bot_channel = is_bot;
			p->sock->accept_from_socket(std::move(peer));
			std::memset(p->ip, 0, sizeof(p->ip));
			p->sock->get_peer_address(p->ip);
			return true;
		}
	}

	return false;
}

bool account_fits_channel(std::string_view account, bool is_bot_channel)
{
	return is_bot_channel ? hb::shared::net::bot::is_bot_account_name(account) : !hb::shared::net::bot::has_bot_prefix(account);
}

bool accept_from_async(CGame& game, asio::ip::tcp::socket&& peer, bool is_bot)
{
	int totalip = 0, a;
	bool close_conn = false;

	if (game.m_is_game_started == false) return false;

	for(int i = 1; i < MaxClients; i++)
		if (game.m_client_list[i] == 0) {

			game.m_client_list[i] = new class CClient(G_pIOPool->get_context());
			hb::server::player_stats::add_client_short_cut(game, i);
			game.m_client_list[i]->m_sp_time = game.m_client_list[i]->m_mp_time =
				game.m_client_list[i]->m_hp_time = game.m_client_list[i]->m_auto_save_time =
				game.m_client_list[i]->m_time = game.m_client_list[i]->m_hunger_time = game.m_client_list[i]->m_exp_stock_time =
				game.m_client_list[i]->m_recent_attack_time = game.m_client_list[i]->m_auto_exp_time = game.m_client_list[i]->m_speed_hack_check_time =
				game.m_client_list[i]->m_afk_activity_time = GameClock::GetTimeMS();

			game.m_client_list[i]->m_socket->accept_from_socket(std::move(peer));

			std::memset(game.m_client_list[i]->m_ip_address, 0, sizeof(game.m_client_list[i]->m_ip_address));
			game.m_client_list[i]->m_socket->get_peer_address(game.m_client_list[i]->m_ip_address);
			game.m_client_list[i]->m_is_bot_channel = is_bot;

			a = i;

			for(int v = 0; v < MaxBanned; v++)
			{
				if (strcmp(game.m_banned_list[v].banned_ip_address, game.m_client_list[i]->m_ip_address) == 0)
				{
					close_conn = true;
					break;
				}
			}

			// The cap is for player connections: a bot skips it, and the bots on 127.0.0.1 do not count against a
			// player there (HH-0651)
			if (!close_conn && !is_bot) {
				for(int j = 0; j < MaxClients; j++) {
					if (game.m_client_list[j] != 0 && !game.m_client_list[j]->m_is_bot_channel) {
						if (strcmp(game.m_client_list[j]->m_ip_address, game.m_client_list[i]->m_ip_address) == 0) totalip++;
					}
				}
				if (totalip > 9) {
					if (note_line(too_many_connections_lines))
						hb::logger::warn<log_channel::security>("Game connection refused: too many from {}", game.m_client_list[i]->m_ip_address);
					close_conn = true;
				}
			}

			if (close_conn) {
				delete game.m_client_list[a];
				game.m_client_list[a] = 0;
				hb::server::player_stats::remove_client_short_cut(game, a);
				return false;
			}

			hb::logger::log("Client {}: connected from {}", i, game.m_client_list[i]->m_ip_address);

			game.m_total_clients++;

			if (game.m_total_clients > game.m_max_clients) {
				game.m_max_clients = game.m_total_clients;
			}

			game.m_client_list[i]->m_socket->set_socket_index(i);
			{
				const std::uint64_t connection_id = ++game.m_last_connection_id;
				game.m_client_list[i]->m_connection_id = connection_id;
				// The callbacks run on an I/O thread and may outlive this client: they hold no owning reference
				std::weak_ptr<hb::shared::net::ASIOSocket> weak_sock = game.m_client_list[i]->m_socket;
				game.m_client_list[i]->m_socket->set_callbacks(
					[&game, weak_sock, connection_id](int idx, const char* data, size_t size, char key) {
						const auto sock = weak_sock.lock();
						if (!sock)
						{
							return;
						}
						// Fast-track ping: respond immediately from I/O thread for accurate latency
						if (size >= sizeof(hb::net::PacketCommandCheckConnection)) {
							const auto* hdr = reinterpret_cast<const hb::net::PacketHeader*>(data);
							if (hdr->msg_id == MsgId::CommandCheckConnection) {
								const auto* ping = reinterpret_cast<const hb::net::PacketCommandCheckConnection*>(data);
								hb::net::PacketCommandCheckConnection resp{};
								resp.header.msg_id = MsgId::CommandCheckConnection;
								resp.header.msg_type = MsgType::Confirm;
								resp.time_ms = ping->time_ms;
								// Runs on the socket's I/O thread: send_msg_async, never send_msg, which touches the game-thread batch
								sock->send_msg_async(reinterpret_cast<char*>(&resp), sizeof(resp));
								// Still queue it so msg_process updates m_time and timeout tracking
							}
						}
						// Server time sync: stamp the wall clock here, on the I/O thread, so the reply is as fresh as the ping
						if (size >= sizeof(hb::net::PacketRequestServerTime))
						{
							const auto* hdr = reinterpret_cast<const hb::net::PacketHeader*>(data);
							if (hdr->msg_id == MsgId::RequestServerTime)
							{
								const auto* req = reinterpret_cast<const hb::net::PacketRequestServerTime*>(data);
								hb::net::PacketResponseServerTime resp{};
								resp.header.msg_id = MsgId::ResponseServerTime;
								resp.header.msg_type = MsgType::Confirm;
								resp.token = req->token;
								resp.server_unix_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
									std::chrono::system_clock::now().time_since_epoch()).count());
								// Runs on the socket's I/O thread: send_msg_async, never send_msg, which touches the game-thread batch
								sock->send_msg_async(reinterpret_cast<char*>(&resp), sizeof(resp));
							}
						}
						hb::server::msg_dispatch::put_msg_queue(game, Source::Client, (char*)data, size, idx, key, connection_id);
					},
					[connection_id](int idx, int err) {
						G_errorQueue.push(hb::shared::net::SocketErrorEvent{idx, err, connection_id});
					}
				);
			}
			game.m_client_list[i]->m_socket->start_async_read();

			return true;
		}

	return false;
}

/// <summary>Caps the init-player refusal warnings a peer can force on the game port.</summary>
static hb::server::refusal_log_limiter init_player_refusal_log;

// The messages a game connection may send before init data has been sent (HH-0281): the login sequence itself
// and the keepalive and clock requests the client sends in every mode. Every other message waits for the session
// state request_init_data_handler sets, RequestConfigData included: it sends every data cache, and the client asks
// only after the cache status that handler sends (HH-0440).
bool allowed_before_init_data(std::uint32_t msg_id)
{
	switch (msg_id)
	{
	case MsgId::RequestInitPlayer:
	case MsgId::RequestInitData:
	case MsgId::CommandCheckConnection:
	case MsgId::RequestServerTime:
		return true;
	default:
		return false;
	}
}

void request_init_player_handler(CGame& game, int client_h, char* data, char key, std::size_t msg_size)
{
	
	char char_name[hb::shared::limits::CharNameLen]{};
	char account_name[hb::shared::limits::AccountNameLen]{};

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete) return;
	if (game.m_client_list[client_h]->m_is_init_player_requested) return;

	const auto* req = game.packet_or_refuse<hb::net::PacketRequestPlayerBind>(client_h, data, msg_size);
	if (!req) return;
	game.m_client_list[client_h]->m_is_init_player_requested = true;

	std::memset(game.m_client_list[client_h]->m_char_name, 0, sizeof(game.m_client_list[client_h]->m_char_name));
	std::memset(game.m_client_list[client_h]->m_account_name, 0, sizeof(game.m_client_list[client_h]->m_account_name));

	hb::server::db::copy_text(char_name, hb::server::wire_text(req->player));
	if (char_name[0] == '\0') hb::logger::warn("request_init_player_handler: empty character name");

	// Lowercase, as the account was stored when it was created
	hb::server::db::copy_text(account_name, hb::server::account_name_text(req->account));
	const std::string_view account_password = hb::server::wire_text(req->password).substr(0, hb::shared::limits::AccountPassLen - 1);

	// The game port admits only a connection that request_enter_game let through the version gate and the
	// password check, from the same address with the same password, before any duplicate-session handling can
	// act on what it claims. The record's bot flag must be this connection's, and the account must belong on its
	// channel (d-158), so a bot record never opens a normal game connection nor the reverse.
	const bool bot_channel = game.m_client_list[client_h]->m_is_bot_channel;
	if (!account_fits_channel(account_name, bot_channel)) {
		log_wrong_channel("Init player", account_name, bot_channel, game.m_client_list[client_h]->m_ip_address);
		game.delete_client(client_h, false, false, false);
		return;
	}
	if (!consume_game_entry(game, account_name, char_name, game.m_client_list[client_h]->m_ip_address, account_password, bot_channel)) {
		const hb::server::refusal_log_limiter::verdict logged = init_player_refusal_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
			hb::logger::warn<log_channel::security>("{} further init-player refusal(s) not logged", logged.suppressed);
		if (logged.log)
			hb::logger::warn<log_channel::security>("Init player refused: no matching enter-game record for account '{}' char '{}' from {}",
				hb::server::escape_log_text(account_name), hb::server::escape_log_text(char_name),
				game.m_client_list[client_h]->m_ip_address);
		game.delete_client(client_h, false, false, false);
		return;
	}

	// An entry record lives 60 s, so what request_enter_game checked is checked again (HH-0505)
	if (game.m_unsaved_sessions->refuses_entry("Init player", account_name)
		|| game.m_unsaved_sessions->refuses_blocked("Init player", account_name)) {
		game.delete_client(client_h, false, false, false);
		return;
	}

	// What request_enter_game decided may have changed in those 60 s: a session that must stand is not taken over here
	if (game.m_forced_logout.locks.seconds_left(char_name, std::chrono::steady_clock::now()) != 0
		|| hb::server::forced_logout::must_stand(game, account_name)) {
		game.delete_client(client_h, false, false, false);
		return;
	}

	// The entry record proved the account's password, so this connection takes over from any session of the account:
	// the sessions are told apart by account only, and none keeps the password (HH-0439).
	for(int i = 1; i < MaxClients; i++)
		if ((game.m_client_list[i] != 0) && (client_h != i) && (hb_strnicmp(game.m_client_list[i]->m_account_name, account_name, hb::shared::limits::AccountNameLen - 1) == 0)) {
			// As in request_enter_game: the session is closed only once its data is stored (HH-0503).
			game.m_client_list[i]->m_saved_rows.verify_next();
			if (!g_login->local_save_player_data(i)) {
				if (note_line(init_unsaved_lines))
					hb::logger::error<log_channel::security>("Init player refused: char '{}' of account '{}' from {}, the session of char '{}' from {} could not be saved and stays in the game",
						hb::server::escape_log_text(char_name), hb::server::escape_log_text(account_name), game.m_client_list[client_h]->m_ip_address,
						hb::server::escape_log_text(game.m_client_list[i]->m_char_name), game.m_client_list[i]->m_ip_address);
				game.delete_client(client_h, false, false, false);
				return;
			}
			hb::logger::warn<log_channel::security>("<{}> Duplicate account player! Deleted with data save : CharName({}) AccntName({}) IP({}) taken over from IP({})", i,
				hb::server::escape_log_text(game.m_client_list[i]->m_char_name), hb::server::escape_log_text(game.m_client_list[i]->m_account_name),
				game.m_client_list[i]->m_ip_address, game.m_client_list[client_h]->m_ip_address);
			game.delete_client(i, true, true, false);
		}

	// The session taken over may have failed its last save and be parked
	if (game.m_unsaved_sessions->refuses_blocked("Init player", account_name)) {
		game.delete_client(client_h, false, false, false);
		return;
	}

	// The account's own sessions are gone, so a name still in use is another account's: that session is left alone.
	for(int i = 1; i < MaxClients; i++)
		if ((game.m_client_list[i] != 0) && (client_h != i) && (hb_strnicmp(game.m_client_list[i]->m_char_name, char_name, hb::shared::limits::CharNameLen - 1) == 0)) {
			const hb::server::refusal_log_limiter::verdict logged = init_player_refusal_log.note(std::chrono::steady_clock::now());
			if (logged.suppressed > 0)
				hb::logger::warn<log_channel::security>("{} further init-player refusal(s) not logged", logged.suppressed);
			if (logged.log)
				hb::logger::warn<log_channel::security>("Init player refused: char '{}' of account '{}' from {} is in the game under account '{}'",
					hb::server::escape_log_text(char_name), hb::server::escape_log_text(account_name),
					game.m_client_list[client_h]->m_ip_address, hb::server::escape_log_text(game.m_client_list[i]->m_account_name));
			game.delete_client(client_h, false, false);
			return;
		}

	memcpy(game.m_client_list[client_h]->m_char_name, char_name, hb::shared::limits::CharNameLen - 1);
	memcpy(game.m_client_list[client_h]->m_account_name, account_name, hb::shared::limits::AccountNameLen - 1);

	game.m_client_list[client_h]->m_admin_index = -1;
	game.m_client_list[client_h]->m_admin_level = 0;
	game.m_client_list[client_h]->m_is_gm_mode = false;
	int admin_idx = hb::server::admin::find_admin_by_account(game, account_name);
	if (admin_idx != -1 && hb_stricmp(game.m_admin_list[admin_idx].m_char_name, char_name) == 0)
	{
		if (strcmp(game.m_admin_list[admin_idx].approved_ip, "0.0.0.0") == 0)
		{
			strncpy(game.m_admin_list[admin_idx].approved_ip, game.m_client_list[client_h]->m_ip_address, 20);
			game.m_admin_list[admin_idx].approved_ip[20] = '\0';
			hb::logger::log("Admin IP auto-set: account={} ip={}", hb::server::escape_log_text(account_name), game.m_client_list[client_h]->m_ip_address);

			save_admin_config(hb::server::db::open_player_database(), &game);

			game.m_client_list[client_h]->m_admin_index = admin_idx;
			game.m_client_list[client_h]->m_admin_level = game.m_admin_list[admin_idx].m_admin_level;
		}
		else if (strcmp(game.m_admin_list[admin_idx].approved_ip, game.m_client_list[client_h]->m_ip_address) == 0)
		{
			game.m_client_list[client_h]->m_admin_index = admin_idx;
			game.m_client_list[client_h]->m_admin_level = game.m_admin_list[admin_idx].m_admin_level;
		}
		else
		{
			hb::logger::error("Admin IP mismatch for account {} (expected {}, got {})", hb::server::escape_log_text(account_name), game.m_admin_list[admin_idx].approved_ip, game.m_client_list[client_h]->m_ip_address);
			game.delete_client(client_h, false, false, false);
			return;
		}
	}

	hb::server::player_persistence::init_player_data(game, client_h, 0, 0);
}

static std::string lowercase_copy(std::string_view text)
{
	std::string lowered(text);
	for (char& letter : lowered)
		letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
	return lowered;
}

// The per-process random key the game-entry records hash passwords with, so a record never holds a
// password and its hash is worthless outside this process.
static const std::array<std::uint8_t, hb::shared::util::sha256_digest_bytes>& game_entry_hash_key()
{
	static const auto key = [] {
		std::random_device source;
		std::array<std::uint8_t, hb::shared::util::sha256_digest_bytes> bytes{};
		for (auto& byte : bytes)
			byte = static_cast<std::uint8_t>(source());
		return bytes;
	}();
	return key;
}

static hb::shared::util::sha256_digest hash_entry_password(std::string_view password)
{
	return hb::shared::util::hmac_sha256(game_entry_hash_key(),
		std::span(reinterpret_cast<const std::uint8_t*>(password.data()), password.size()));
}

static bool entry_expired(const CGame::pending_game_entry& entry, uint32_t now)
{
	return now - entry.admitted_ms >= CGame::game_entry_ttl_ms;
}

void admit_game_entry(CGame& game, std::string_view account, std::string_view character, std::string_view ip,
	std::string_view password, bool is_bot)
{
	const uint32_t now = GameClock::GetTimeMS();
	std::string lowered_account = lowercase_copy(account);
	// drop expired records and this account's older one: the newest enter-game is the one the client follows
	std::erase_if(game.m_pending_game_entries, [&](const CGame::pending_game_entry& entry) {
		return entry_expired(entry, now) || entry.account == lowered_account;
	});
	// records are appended in time order, so the front is the oldest
	if (game.m_pending_game_entries.size() >= CGame::max_pending_game_entries) {
		const std::size_t excess = game.m_pending_game_entries.size() - CGame::max_pending_game_entries + 1;
		game.m_pending_game_entries.erase(game.m_pending_game_entries.begin(),
			game.m_pending_game_entries.begin() + static_cast<std::ptrdiff_t>(excess));
	}
	game.m_pending_game_entries.push_back({.account = std::move(lowered_account),
		.character = lowercase_copy(character),
		.ip = std::string(ip),
		.password_hash = hash_entry_password(password),
		.admitted_ms = now,
		.is_bot = is_bot});
}

void drop_game_entries(CGame& game, std::string_view account, std::string_view character)
{
	const std::string lowered_account = lowercase_copy(account);
	const std::string lowered_character = lowercase_copy(character);
	std::erase_if(game.m_pending_game_entries, [&](const CGame::pending_game_entry& entry) {
		return entry.account == lowered_account && (character.empty() || entry.character == lowered_character);
	});
}

bool consume_game_entry(CGame& game, std::string_view account, std::string_view character, std::string_view ip,
	std::string_view password, bool is_bot)
{
	const uint32_t now = GameClock::GetTimeMS();
	std::erase_if(game.m_pending_game_entries, [&](const CGame::pending_game_entry& entry) { return entry_expired(entry, now); });

	const std::string lowered_account = lowercase_copy(account);
	const std::string lowered_character = lowercase_copy(character);
	const hb::shared::util::sha256_digest password_hash = hash_entry_password(password);
	// a record is removed only on a full match, so a wrong guess cannot burn the player's record
	const auto match = std::find_if(game.m_pending_game_entries.begin(), game.m_pending_game_entries.end(),
		[&](const CGame::pending_game_entry& entry) {
			const bool password_matches = hb::shared::util::digests_equal(entry.password_hash, password_hash);
			return entry.account == lowered_account && entry.character == lowered_character && entry.ip == ip
				&& entry.is_bot == is_bot && password_matches;
		});
	if (match == game.m_pending_game_entries.end())
		return false;
	game.m_pending_game_entries.erase(match);
	return true;
}

/// <summary>Polls one login connection's socket for its message on the game thread and handles it.</summary>
/// <tags>login, connection</tags>
void on_login_client_socket_event(CGame& game, int login_client_h)
{
	int ret;

	if (login_client_h < 0 || login_client_h >= MaxClientLoginSock) return;

	auto p = game._lclients[login_client_h];
	if (p == 0) return;

	ret = p->sock->Poll();

	switch (ret) {
	case sock::Event::UnsentDataSendComplete:
		break;
	case sock::Event::ConnectionEstablish:
		break;

	case sock::Event::ReadComplete:
		on_client_login_read(game, login_client_h);
		break;

	case sock::Event::Block:
		break;

	case sock::Event::ConfirmCodeNotMatch:
		hb::logger::log("Client {}: login confirm code mismatch", login_client_h);
		delete_login_client(game, login_client_h);
		break;
	case sock::Event::MsgSizeTooLarge:
	case sock::Event::SocketError:
	case sock::Event::SocketClosed:
		delete_login_client(game, login_client_h);
		break;
	}
}

void on_client_login_read(CGame& game, int h)
{
	char* data, key;
	size_t  msg_size;

	if (game._lclients[h] == 0) return;

	data = game._lclients[h]->sock->get_rcv_data_pointer(&msg_size, &key);

	if (hb::server::msg_dispatch::put_msg_queue(game, Source::LogServer, data, msg_size, h, key, game._lclients[h]->connection_id) == false) {
		hb::logger::error("Critical error in message queue");
	}
}

void delete_login_client(CGame& game, int h)
{
	if (!game._lclients[h])
		return;

	// Safe at once: a login socket is polled on this thread only and never starts async I/O, so no handler holds
	// it (HH-0191)
	delete game._lclients[h];
	game._lclients[h] = nullptr;
}

} // namespace hb::server::login
