#include "common_types.h"
#include "login_server.h"
#include <string>
#include <vector>
#include <iostream>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include "string_compat.h"
#include "time_utils.h"
using namespace std;

#include "shared_calculations.h"
#include "db/player_store.h"
#include "password_hash.h"
#include "../../dependencies/shared/packet/shared_packets.h"
#include "log.h"
#include "server_log_channels.h"
#include "item/item_enums.h"
#include "character_class.h"
#include "version.h"
#include "refusal_log.h"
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
extern char G_cTxt[512];
extern class CGame* G_pGame;

static void LowercaseInPlace(char* buf, size_t len)
{
    for (size_t i = 0; i < len && buf[i] != '\0'; i++)
        buf[i] = static_cast<char>(::tolower(static_cast<unsigned char>(buf[i])));
}

namespace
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

bool IsValidName(char* str)
{
	size_t len = strlen(str);
	for(size_t i = 0; i < len; i++)
	{
		if ((str[i] == ',') || (str[i] == '=') || (str[i] == ' ') || (str[i] == '\n') ||
			(str[i] == '\t') || (str[i] == '.') || (str[i] == '\\') || (str[i] == '/') ||
			(str[i] == ':') || (str[i] == '*') || (str[i] == '?') || (str[i] == '<') ||
			(str[i] == '>') || (str[i] == '|') || (str[i] == '"') || (str[i] == '`') ||
			(str[i] == ';') || (str[i] == '=') || (str[i] == '@') || (str[i] == '[') ||
			(str[i] == ']') || (str[i] == '^') || (str[i] == '_') || (str[i] == '\''))
			return false;
	}
	return true;
}
/// <summary>The player database when the account is in it; nullptr otherwise.</summary>
hb::server::db::player_db* OpenAccountDatabaseIfExists(const char* account_name)
{
	if (!account_name_exists(account_name)) {
		return nullptr;
	}
	return hb::server::db::open_player_database();
}

void LoginServer::refuse_short_request(int h, std::string_view what, std::size_t msg_size, std::size_t expected)
{
	const hb::server::refusal_log_limiter::verdict logged = short_request_log.note(std::chrono::steady_clock::now());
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

	char name[hb::shared::limits::AccountNameLen] = {};
	char password[hb::shared::limits::AccountPassLen] = {};
	char world_name[32] = {};

	version_refusal refusal;
	const auto* req = admit_versioned_request<hb::net::LoginRequest>(data, msg_size, refusal);
	if (!req)
	{
		refuse_version(*this, h, "login", refusal);
		return;
	}

	std::memcpy(name, req->account_name, sizeof(req->account_name));
	LowercaseInPlace(name, sizeof(name));
	std::memcpy(password, req->password, sizeof(req->password));
	std::memcpy(world_name, req->world_name, 30);

	if (string(world_name) != WORLDNAMELS)
		return;

	if (!IsValidName(name) || !IsValidName(password) || !IsValidName(world_name))
		return;

	hb::logger::log("Account Request Login: {}", name);

	std::vector<character_summary> chars;
	auto status = AccountLogIn(name, password, chars);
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
		hb::logger::log("Account not found");
		break;

	case LogIn::NoPass:
		send_login_result(LogResMsg::PasswordMismatch, login_fail_reason::none, h);
		hb::logger::log("Password mismatch");
		break;
	}
}

void LoginServer::get_char_list(string acc, char*& cp2, const std::vector<character_summary>& chars)
{
	for (const auto& entry : chars)
	{
		hb::net::PacketLogCharacterEntry pktEntry{};
		std::memcpy(pktEntry.name, entry.character_name, sizeof(pktEntry.name));
		pktEntry.appearance = entry.appearance;
		pktEntry.sex = entry.sex;
		pktEntry.skin = entry.skin;
		pktEntry.level = entry.level;
		pktEntry.exp = entry.exp;
		std::memcpy(pktEntry.map_name, entry.map_name, sizeof(pktEntry.map_name));
		std::memcpy(cp2, &pktEntry, sizeof(pktEntry));
		cp2 += sizeof(pktEntry);
	}
}

LogIn LoginServer::AccountLogIn(string acc, string pass, std::vector<character_summary>& chars)
{
	if (acc.size() == 0)
		return LogIn::NoAcc;

	if (pass.size() == 0)
		return LogIn::NoPass;

	hb::server::db::player_db* db = OpenAccountDatabaseIfExists(acc.c_str());
	if (db == nullptr) {
		return LogIn::NoAcc;
	}

	account_record account = {};
	if (!load_account_record(db, acc.c_str(), account)) {
		return LogIn::NoAcc;
	}

	if (!PasswordHash::VerifyPassword(pass.c_str(), account.password_salt, account.password_hash)) {
		return LogIn::NoPass;
	}

	chars.clear();
	if (!list_character_summaries(db, acc.c_str(), chars)) {
		return LogIn::NoAcc;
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

	hb::logger::log("Account login");
	return LogIn::Ok;
}

void LoginServer::response_character(int h, char* data, size_t msg_size)
{
	char name[hb::shared::limits::AccountNameLen] = {};
	char acc[hb::shared::limits::AccountNameLen] = {};
	char password[hb::shared::limits::AccountPassLen] = {};
	char world_name[32] = {};

	char gender, skin, hairstyle, haircolor, under, str, vit, dex, intl, mag, chr;

	const auto* req = hb::net::PacketCast<hb::net::CreateCharacterRequest>(data, msg_size);
	if (!req)
	{
		refuse_short_request(h, "create character", msg_size, sizeof(hb::net::CreateCharacterRequest));
		return;
	}

	std::memcpy(name, req->character_name, sizeof(req->character_name));
	std::memcpy(acc, req->account_name, sizeof(req->account_name));
	LowercaseInPlace(acc, sizeof(acc));
	std::memcpy(password, req->password, sizeof(req->password));
	std::memcpy(world_name, req->world_name, 30);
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

	if (string(world_name) != WORLDNAMELS)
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
			hb::logger::warn<hb::log_channel::security>(
				"Invalid creation stats from account '{}': total={} expected={} stats=({},{},{},{},{},{})",
				acc, total, expected_total, (int)str, (int)vit, (int)dex, (int)intl, (int)mag, (int)chr);
			send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::invalid_stats, h);
			return;
		}
	}

	hb::logger::log("Request create new Character: {}", name);

	std::vector<character_summary> chars;
	auto status = AccountLogIn(acc, password, chars);
	if (status != LogIn::Ok)
		return;

	if (chars.size() >= hb::shared::limits::MaxCharactersPerAccount)
		return;

	if (!IsValidName(acc) || !IsValidName(password) || !IsValidName(name))
		return;

	if (character_name_exists_globally(name)) {
		hb::logger::log("Character name '{}' already exists globally", name);
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::name_taken, h);
		return;
	}

	for (const auto& entry : chars) {
		if (hb_strnicmp(entry.character_name, name, hb::shared::limits::CharNameLen - 1) == 0) {
			send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::name_taken, h);
			return;
		}
	}

	// Validated before anything is written, so an invalid request leaves no rows
	const int player_class = static_cast<int>(req->class_type);
	if (!hb::shared::character_class::is_valid_player_class(player_class))
	{
		hb::logger::warn<hb::log_channel::security>(
			"Invalid class_type {} from account '{}'", player_class, acc);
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
	if (!load_account_record(db, acc, storedAccount)) {
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::server_error, h);
		return;
	}

	character_state state = {};
	std::snprintf(state.account_name, sizeof(state.account_name), "%s", storedAccount.name);
	std::snprintf(state.character_name, sizeof(state.character_name), "%s", name);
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

	if (!ok) {
		send_login_result(LogResMsg::NewCharacterFailed, login_fail_reason::server_error, h);
		return;
	}

	character_summary summary = {};
	std::snprintf(summary.character_name, sizeof(summary.character_name), "%s", name);
	summary.appearance = state.appearance;
	summary.sex = static_cast<uint16_t>(state.sex);
	summary.skin = static_cast<uint16_t>(state.skin);
	summary.level = static_cast<uint16_t>(state.level);
	summary.exp = state.exp;
	std::snprintf(summary.map_name, sizeof(summary.map_name), "%s", state.map_name);
	chars.push_back(summary);

	char resp_data[512] = {};
	char* cp2 = resp_data;
	push(cp2, name, hb::shared::limits::CharNameLen);
	push(cp2, (int)chars.size());
	get_char_list(acc, cp2, chars);
	send_login_msg(MsgId::ResponseLog, LogResMsg::NewCharacterCreated, resp_data, cp2 - resp_data, h);
}

void LoginServer::delete_character(int h, char* data, size_t msg_size)
{
	char name[hb::shared::limits::AccountNameLen] = {};
	char acc[hb::shared::limits::AccountNameLen] = {};
	char password[hb::shared::limits::AccountPassLen] = {};
	char world_name[32] = {};

	const auto* req = hb::net::PacketCast<hb::net::DeleteCharacterRequest>(data, msg_size);
	if (!req)
	{
		refuse_short_request(h, "delete character", msg_size, sizeof(hb::net::DeleteCharacterRequest));
		return;
	}

	std::memcpy(name, req->character_name, sizeof(req->character_name));
	std::memcpy(acc, req->account_name, sizeof(req->account_name));
	LowercaseInPlace(acc, sizeof(acc));
	std::memcpy(password, req->password, sizeof(req->password));
	std::memcpy(world_name, req->world_name, 30);

	hb::logger::log("Request delete Character: {}", name);

	std::vector<character_summary> chars;
	auto status = AccountLogIn(acc, password, chars);
	if (status != LogIn::Ok)
		return;

	// Only a character of this account: player.db holds every account's characters in one table.
	const bool owned = std::any_of(chars.begin(), chars.end(), [&](const character_summary& entry)
		{ return hb_strnicmp(entry.character_name, name, hb::shared::limits::CharNameLen - 1) == 0; });
	if (!owned) {
		hb::logger::warn<hb::log_channel::security>(
			"Character delete refused: account '{}' does not own character '{}'",
			hb::server::escape_log_text(std::string_view(acc, strnlen(acc, sizeof(acc)))),
			hb::server::escape_log_text(std::string_view(name, strnlen(name, sizeof(name)))));
		return;
	}

	hb::server::db::player_db* db = OpenAccountDatabaseIfExists(acc);
	if (db == nullptr) {
		return;
	}

	if (!delete_character_data(db, acc, name)) {
		return;
	}

	for (auto it = chars.begin(); it != chars.end();) {
		if (hb_strnicmp(it->character_name, name, hb::shared::limits::CharNameLen - 1) == 0) {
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
	char acc[hb::shared::limits::AccountNameLen] = {};
	char password[hb::shared::limits::AccountPassLen] = {};
	char new_pw[hb::shared::limits::AccountPassLen] = {};
	char new_pw_conf[hb::shared::limits::AccountPassLen] = {};

	const auto* req = hb::net::PacketCast<hb::net::ChangePasswordRequest>(data, msg_size);
	if (!req)
	{
		refuse_short_request(h, "change password", msg_size, sizeof(hb::net::ChangePasswordRequest));
		return;
	}

	std::memcpy(acc, req->account_name, sizeof(req->account_name));
	LowercaseInPlace(acc, sizeof(acc));
	std::memcpy(password, req->password, sizeof(req->password));
	std::memcpy(new_pw, req->new_password, sizeof(req->new_password));
	std::memcpy(new_pw_conf, req->new_password_confirm, sizeof(req->new_password_confirm));

	hb::logger::log("Request change password: {}", acc);

	std::vector<character_summary> chars;
	auto status = AccountLogIn(acc, password, chars);
	if (status != LogIn::Ok) {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::wrong_password, h);
		return;
	}

	if (string(new_pw) != new_pw_conf) {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::passwords_differ, h);
		return;
	}

	hb::server::db::player_db* db = OpenAccountDatabaseIfExists(acc);
	if (db == nullptr) {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::server_error, h);
		return;
	}

	char newSalt[PasswordHash::SaltHexLen] = {};
	char newHash[PasswordHash::HashHexLen] = {};
	if (!PasswordHash::GenerateSalt(newSalt, sizeof(newSalt)) ||
		!PasswordHash::HashPassword(new_pw, newSalt, newHash, sizeof(newHash))) {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::server_error, h);
		return;
	}

	if (update_account_password(db, acc, newHash, newSalt)) {
		send_login_result(LogResMsg::PasswordChangeSuccess, login_fail_reason::none, h);
	}
	else {
		send_login_result(LogResMsg::PasswordChangeFail, login_fail_reason::server_error, h);
	}
}

void LoginServer::create_new_account(int h, char* data, size_t msg_size)
{
	char name[hb::shared::limits::AccountNameLen] = {};
	char password[hb::shared::limits::AccountPassLen] = {};
	char email_addr[hb::shared::limits::AccountEmailLen] = {};

	if (G_pGame->_lclients[h] == 0)
		return;

	const auto* req = hb::net::PacketCast<hb::net::CreateAccountRequest>(data, msg_size);
	if (!req)
	{
		refuse_short_request(h, "create account", msg_size, sizeof(hb::net::CreateAccountRequest));
		return;
	}

	std::strncpy(name, req->account_name, sizeof(req->account_name) - 1);
	LowercaseInPlace(name, sizeof(name));
	std::strncpy(password, req->password, sizeof(req->password) - 1);
	std::strncpy(email_addr, req->email, sizeof(req->email) - 1);

	if ((strlen(name) == 0) || (strlen(password) == 0) ||
		(strlen(email_addr) == 0))
		return;

	hb::logger::log("Request create new Account: {}", name);

	if (!IsValidName(name) || !IsValidName(password))
		return;

	if (account_name_exists(name)) {
		hb::logger::log("Account creation failed: '{}' already exists", name);
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::name_taken, h);
		return;
	}

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr) {
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::server_error, h);
		return;
	}

	account_record acct_data = {};
	std::snprintf(acct_data.name, sizeof(acct_data.name), "%s", name);

	char salt[PasswordHash::SaltHexLen] = {};
	char hash[PasswordHash::HashHexLen] = {};
	if (!PasswordHash::GenerateSalt(salt, sizeof(salt)) ||
		!PasswordHash::HashPassword(password, salt, hash, sizeof(hash))) {
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::server_error, h);
		return;
	}
	std::snprintf(acct_data.password_hash, sizeof(acct_data.password_hash), "%s", hash);
	std::snprintf(acct_data.password_salt, sizeof(acct_data.password_salt), "%s", salt);
	std::snprintf(acct_data.email, sizeof(acct_data.email), "%s", email_addr);

	hb::time::local_time sysTime{};
	sysTime = hb::time::local_time::now();
	hb::time::format_timestamp(sysTime, acct_data.created_at, sizeof(acct_data.created_at));
	hb::time::format_timestamp(sysTime, acct_data.password_changed_at, sizeof(acct_data.password_changed_at));
	std::snprintf(acct_data.last_ip, sizeof(acct_data.last_ip), "%s", G_pGame->_lclients[h]->ip);

	if (!insert_account_record(db, acct_data)) {
		send_login_result(LogResMsg::NewAccountFailed, login_fail_reason::server_error, h);
		return;
	}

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
	constexpr size_t maxEntriesPerPacket = (7000 - headerSize) / entrySize;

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

	char name[hb::shared::limits::CharNameLen] = {};
	char acc[hb::shared::limits::AccountNameLen] = {};
	char pass[hb::shared::limits::AccountPassLen] = {};
	char ws_name[31] = {};

	version_refusal refusal;
	const auto* req = admit_versioned_request<hb::net::PacketRequestEnterGame>(data, msg_size, refusal);
	if (!req)
	{
		refuse_version(*this, h, "enter-game", refusal);
		return;
	}

	// The map and level come from the character's saved state when the game connection loads it, not from here.
	std::memcpy(name, req->character_name, sizeof(req->character_name));
	std::memcpy(acc, req->account_name, sizeof(req->account_name));
	LowercaseInPlace(acc, sizeof(acc));
	std::memcpy(pass, req->password, sizeof(req->password));
	std::memcpy(ws_name, req->world_name, sizeof(req->world_name));
	const bool force_login = (req->force_login != 0);

	char resp_data[112] = {};
	if (string(ws_name) != WORLDNAMELS)
	{
		return;
	}

	hb::logger::log("Request enter Game: {}", name);

	std::vector<character_summary> chars;
	auto status = AccountLogIn(acc, pass, chars);
	if (status != LogIn::Ok)
		return;

	// The lengths match what request_init_player_handler reads back (one byte short of each field).
	const std::string_view account_view(acc, strnlen(acc, sizeof(acc) - 1));
	const std::string_view character_view(name, strnlen(name, sizeof(name) - 1));
	const std::string_view password_view(pass, strnlen(pass, sizeof(pass) - 1));

	// Only a character of this account may be entered; `chars` is the account's own list, loaded after the
	// password verified. Refused like the other enter-game failures above: no reply, the connection closes.
	const bool owns_character = std::any_of(chars.begin(), chars.end(), [&](const character_summary& entry) {
		const std::string_view owned(entry.character_name, strnlen(entry.character_name, sizeof(entry.character_name)));
		return owned.size() == character_view.size()
			&& hb_strnicmp(owned.data(), character_view.data(), owned.size()) == 0;
	});
	if (!owns_character)
	{
		hb::logger::warn<hb::log_channel::security>("Enter-game refused: account '{}' has no character '{}'",
			hb::server::escape_log_text(account_view), hb::server::escape_log_text(character_view));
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
			G_pGame->delete_client(i, true, true);
			break;
		}
	}

	hb::net::EnterGameResponseData enterResp{};
	std::memcpy(enterResp.server_ip, G_pGame->m_game_listen_ip, sizeof(enterResp.server_ip));
	enterResp.server_port = static_cast<uint16_t>(G_pGame->m_game_listen_port);
	std::snprintf(enterResp.server_name, sizeof(enterResp.server_name), "%s", WORLDNAMELS2);

	// copied now: a failed send deletes the login client
	const std::string source_ip(G_pGame->_lclients[h] ? G_pGame->_lclients[h]->ip : "");

	std::memcpy(resp_data, &enterResp, sizeof(enterResp));
	send_login_msg(MsgId::ResponseLog, EnterGameRes::Confirm, resp_data, sizeof(enterResp), h);

	// Only a Confirm that went out opens the game port: send_login_msg deletes the login client on failure.
	// The record admits this account, character, source IP and password once, within CGame::game_entry_ttl_ms.
	if (G_pGame->_lclients[h] && !source_ip.empty())
	{
		G_pGame->admit_game_entry(account_view, character_view, source_ip, password_view);
	}
}

void LoginServer::local_save_player_data(int h)
{
	const CClient* client = G_pGame->m_client_list[h];
	if (client == nullptr) return;

	// A connection that never logged in has no character to save: request_init_player_handler sets the names only
	// just before it loads the character, and every earlier failure deletes the client unsaved (HH-0176)
	if (client->m_account_name[0] == '\0' || client->m_char_name[0] == '\0') return;

	// open_player_database logs when there is no player database
	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr) return;

	if (!save_character_snapshot(db, G_pGame->m_client_list[h])) {
		hb::logger::error("save_character_snapshot failed: Account({}) Char({}) Error({})", G_pGame->m_client_list[h]->m_account_name, G_pGame->m_client_list[h]->m_char_name, db->last_error());
	}
	if (G_pGame->m_client_list[h]->m_block_list_dirty) {
		if (save_block_list(db, G_pGame->m_client_list[h]->m_account_name, G_pGame->m_client_list[h]->m_blocked_accounts_list)) {
			G_pGame->m_client_list[h]->m_block_list_dirty = false;
		}
	}
}
