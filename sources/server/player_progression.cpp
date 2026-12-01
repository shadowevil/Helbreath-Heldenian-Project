#include "player_progression.h"
#include "game.h"
#include "forced_logout.h"
#include "client.h"
#include "item_manager.h"
#include "entity_stream.h"
#include "player_modes.h"
#include "player_stats.h"
#include "action/health.h"
#include "map.h"
#include "net_messages.h"
#include "server_messages.h"
#include "packet/shared_packets.h"
#include "time_utils.h"
#include "wire_text.h"
#include "db/text_copy.h"
#include "log.h"
#include "server_log_channels.h"
#include "shared_calculations.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;
namespace sock = hb::shared::net::socket;
namespace smap = hb::server::map;
namespace health = hb::server::action::health;

namespace hb::server::player_progression
{

uint32_t get_level_exp(CGame& game, int level)
{
	return hb::shared::calc::level_exp(game.m_formula_engine, hb::shared::calc::level{(double)level});
}

bool check_level_up(CGame& game, int client_h)
{

	if (game.m_client_list[client_h] == 0) return false;

	while (game.m_client_list[client_h]->m_exp >= game.m_client_list[client_h]->m_next_level_exp)
	{
		if (game.m_client_list[client_h]->m_level < game.m_max_level)
		{
			// Traveler cap — block level-up past 19 for unjoineded characters
			if (game.m_client_list[client_h]->m_level + 1 > 19
				&& memcmp(game.m_client_list[client_h]->m_location, "NONE", 4) == 0)
			{
				game.m_client_list[client_h]->m_exp = game.m_client_list[client_h]->m_next_level_exp - 1;
				game.send_notify_msg(0, client_h, Notify::TravelerLimitedLevel, 0, 0, 0, 0);
				break;
			}

			// Carry over remainder exp into the next level
			game.m_client_list[client_h]->m_exp -= game.m_client_list[client_h]->m_next_level_exp;

			game.m_client_list[client_h]->m_level++;
			game.m_client_list[client_h]->m_levelup_pool += game.m_levelup_stat_gain;

			if (game.m_client_list[client_h]->m_str > CharPointLimit)      game.m_client_list[client_h]->m_str = CharPointLimit;
			if (game.m_client_list[client_h]->m_dex > CharPointLimit)      game.m_client_list[client_h]->m_dex = CharPointLimit;
			if (game.m_client_list[client_h]->m_vit > CharPointLimit)      game.m_client_list[client_h]->m_vit = CharPointLimit;
			if (game.m_client_list[client_h]->m_int > CharPointLimit)      game.m_client_list[client_h]->m_int = CharPointLimit;
			if (game.m_client_list[client_h]->m_mag > CharPointLimit)      game.m_client_list[client_h]->m_mag = CharPointLimit;
			if (game.m_client_list[client_h]->m_charisma > CharPointLimit) game.m_client_list[client_h]->m_charisma = CharPointLimit;

			if (game.m_client_list[client_h]->m_level > 100)
				if (game.m_client_list[client_h]->m_is_player_civil)
					hb::server::player_modes::force_change_play_mode(game, client_h, true);

			game.send_notify_msg(0, client_h, Notify::SuperAttackLeft, 0, 0, 0, 0);
			game.send_notify_msg(0, client_h, Notify::LevelUp, 0, 0, 0, 0);
			game.send_notify_msg(0, client_h, Notify::LevelUpPoints, 0, 0, 0, 0);

			game.m_client_list[client_h]->m_next_level_exp = game.m_level_exp_table[game.m_client_list[client_h]->m_level + 1];

			game.m_item_manager->calc_total_item_effect(client_h, -1, false);
		}
		else {
			// Majestic — carry over remainder, award upgrade point
			game.m_client_list[client_h]->m_exp -= game.m_client_list[client_h]->m_next_level_exp;
			game.m_client_list[client_h]->m_gizon_item_upgrade_left++;

			game.m_client_list[client_h]->m_next_level_exp = game.m_level_exp_table[game.m_max_level + 1];

			game.send_notify_msg(0, client_h, Notify::GizonItemUpgradeLeft, game.m_client_list[client_h]->m_gizon_item_upgrade_left, 1, 0, 0);
		}
	}

	return false;
}

void state_change_handler(CGame& game, int client_h, char* data, size_t msg_size)
{
	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;
	if (game.m_client_list[client_h]->m_gizon_item_upgrade_left <= 0) return;

	const auto* pkt = game.packet_or_refuse<hb::net::PacketRequestStateChange>(client_h, data, msg_size);
	if (!pkt) return;

	// This message does not pass the common dispatch, which is where the dead are refused
	if (game.m_client_list[client_h]->m_is_killed)
	{
		game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0);
		return;
	}

	int16_t str = pkt->str;
	int16_t vit = pkt->vit;
	int16_t dex = pkt->dex;
	int16_t cInt = pkt->intel;
	int16_t mag = pkt->mag;
	int16_t cChar = pkt->chr;

	// All reduction values must be >= 0
	if (str < 0 || vit < 0 || dex < 0 || cInt < 0 || mag < 0 || cChar < 0)
	{
		game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0);
		return;
	}

	// Total must be a positive multiple of the level-up gain (one majestic point gives back that many stat points)
	int total_reduction = str + vit + dex + cInt + mag + cChar;
	if (total_reduction <= 0 || (total_reduction % game.m_levelup_stat_gain) != 0)
	{
		game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0);
		return;
	}

	int majestic_cost = total_reduction / game.m_levelup_stat_gain;
	if (majestic_cost > game.m_client_list[client_h]->m_gizon_item_upgrade_left)
	{
		game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0);
		return;
	}

	// Stats must equal the max-level formula (all points fully allocated)
	int old_str = game.m_client_list[client_h]->m_str;
	int old_vit = game.m_client_list[client_h]->m_vit;
	int old_dex = game.m_client_list[client_h]->m_dex;
	int old_int = game.m_client_list[client_h]->m_int;
	int old_mag = game.m_client_list[client_h]->m_mag;
	int old_char = game.m_client_list[client_h]->m_charisma;

	int expected_stats = (game.m_max_level - 1) * game.m_levelup_stat_gain
		+ game.m_base_stat_total;
	if (old_str + old_vit + old_dex + old_int + old_mag + old_char != expected_stats)
	{
		game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0);
		return;
	}

	// Each stat must stay >= base_stat_value and <= max_stat_value after reduction
	if ((old_str - str < game.m_base_stat_value) || (old_str - str > game.m_max_stat_value)) { game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0); return; }
	if ((old_vit - vit < game.m_base_stat_value) || (old_vit - vit > game.m_max_stat_value)) { game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0); return; }
	if ((old_dex - dex < game.m_base_stat_value) || (old_dex - dex > game.m_max_stat_value)) { game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0); return; }
	if ((old_int - cInt < game.m_base_stat_value) || (old_int - cInt > game.m_max_stat_value)) { game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0); return; }
	if ((old_mag - mag < game.m_base_stat_value) || (old_mag - mag > game.m_max_stat_value)) { game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0); return; }
	if ((old_char - cChar < game.m_base_stat_value) || (old_char - cChar > game.m_max_stat_value)) { game.send_notify_msg(0, client_h, Notify::StateChangeFailed, 0, 0, 0, 0); return; }

	hb::logger::log("Majestic stat upgrade: player={} cost={} STR={} VIT={} DEX={} INT={} MAG={} CHR={}", game.m_client_list[client_h]->m_char_name, majestic_cost, str, vit, dex, cInt, mag, cChar);

	game.m_client_list[client_h]->m_gizon_item_upgrade_left -= majestic_cost;
	game.m_client_list[client_h]->m_levelup_pool += total_reduction;

	game.m_client_list[client_h]->m_str -= str;
	game.m_client_list[client_h]->m_vit -= vit;
	game.m_client_list[client_h]->m_dex -= dex;
	game.m_client_list[client_h]->m_int -= cInt;
	game.m_client_list[client_h]->m_mag -= mag;
	game.m_client_list[client_h]->m_charisma -= cChar;

	// Lowered to the new maximums, as 3.82; never filled. The client takes a lower HP for a hit, so only MP and SP are told
	health::limit_to(game, health::player(client_h), hb::server::player_stats::get_max_hp(game, client_h));
	game.m_client_list[client_h]->m_mp = std::min(game.m_client_list[client_h]->m_mp, hb::server::player_stats::get_max_mp(game, client_h));
	game.m_client_list[client_h]->m_sp = std::min(game.m_client_list[client_h]->m_sp, hb::server::player_stats::get_max_sp(game, client_h));
	game.send_notify_msg(0, client_h, Notify::Mp, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);

	game.send_notify_msg(0, client_h, Notify::LevelUpPoints, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::StateChangeSuccess, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::ForceMasteryRefresh, 0, 0, 0, 0);
}

/// <summary>Answers a refused level-up setting: the pool again, so the client's display gets its points back, then the failure.</summary>
static void refuse_level_up_settings(CGame& game, int client_h)
{
	game.send_notify_msg(0, client_h, Notify::LevelUpPoints, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::SettingFailed, 0, 0, 0, 0);
}

/// <summary>True when adding the points is refused: a negative amount, or a positive one that passes the cap. Adding 0 is never refused, even to a stat already above the cap.</summary>
static bool adds_past_cap(int stat, int added, int cap)
{
	return added < 0 || (added > 0 && stat + added > cap);
}

void level_up_settings_handler(CGame& game, int client_h, char* data, size_t msg_size)
{
	int total_setting = 0;

	int16_t str, vit, dex, cInt, mag, cChar;

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;
	if (game.m_client_list[client_h]->m_levelup_pool <= 0)
	{
		refuse_level_up_settings(game, client_h);
		return;
	}

	const auto* req = game.packet_or_refuse<hb::net::PacketRequestLevelUpSettings>(client_h, data, msg_size);
	if (!req) return;

	str = req->str;
	vit = req->vit;
	dex = req->dex;
	cInt = req->intel;
	mag = req->mag;
	cChar = req->chr;

	if ((str + vit + dex + cInt + mag + cChar) > game.m_client_list[client_h]->m_levelup_pool)
	{
		refuse_level_up_settings(game, client_h);
		return;
	}

	if (adds_past_cap(game.m_client_list[client_h]->m_str, str, game.m_max_stat_value))
	{
		refuse_level_up_settings(game, client_h);
		return;
	}

	if (adds_past_cap(game.m_client_list[client_h]->m_dex, dex, game.m_max_stat_value))
	{
		refuse_level_up_settings(game, client_h);
		return;
	}

	if (adds_past_cap(game.m_client_list[client_h]->m_int, cInt, game.m_max_stat_value))
	{
		refuse_level_up_settings(game, client_h);
		return;
	}

	if (adds_past_cap(game.m_client_list[client_h]->m_vit, vit, game.m_max_stat_value))
	{
		refuse_level_up_settings(game, client_h);
		return;
	}

	if (adds_past_cap(game.m_client_list[client_h]->m_mag, mag, game.m_max_stat_value))
	{
		refuse_level_up_settings(game, client_h);
		return;
	}

	if (adds_past_cap(game.m_client_list[client_h]->m_charisma, cChar, game.m_max_stat_value))
	{
		refuse_level_up_settings(game, client_h);
		return;
	}

	total_setting = game.m_client_list[client_h]->m_str + game.m_client_list[client_h]->m_dex + game.m_client_list[client_h]->m_vit +
		game.m_client_list[client_h]->m_int + game.m_client_list[client_h]->m_mag + game.m_client_list[client_h]->m_charisma;

	if (total_setting + game.m_client_list[client_h]->m_levelup_pool > ((game.m_client_list[client_h]->m_level - 1) * game.m_levelup_stat_gain + game.m_base_stat_total))
	{
		game.m_client_list[client_h]->m_levelup_pool = (game.m_client_list[client_h]->m_level - 1) * game.m_levelup_stat_gain + game.m_base_stat_total - total_setting;

		if (game.m_client_list[client_h]->m_levelup_pool < 0)
			game.m_client_list[client_h]->m_levelup_pool = 0;
		refuse_level_up_settings(game, client_h);
		return;
	}

	if (total_setting + (str + vit + dex + cInt + mag + cChar) > ((game.m_client_list[client_h]->m_level - 1) * game.m_levelup_stat_gain + game.m_base_stat_total))
	{
		refuse_level_up_settings(game, client_h);
		return;
	}

	game.m_client_list[client_h]->m_levelup_pool = game.m_client_list[client_h]->m_levelup_pool - (str + vit + dex + cInt + mag + cChar);

	game.m_client_list[client_h]->m_str += str;
	game.m_client_list[client_h]->m_vit += vit;
	game.m_client_list[client_h]->m_dex += dex;
	game.m_client_list[client_h]->m_int += cInt;
	game.m_client_list[client_h]->m_mag += mag;
	game.m_client_list[client_h]->m_charisma += cChar;

	game.m_item_manager->calc_total_item_effect(client_h, -1, false);

	short weapon_index = game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::RightHand)];
	if (weapon_index == -1)
		weapon_index = game.m_client_list[client_h]->m_item_equipment_status[to_int(EquipPos::TwoHand)];
	if (weapon_index != -1 && game.m_client_list[client_h]->m_item_list[weapon_index] != nullptr)
	{
		game.m_client_list[client_h]->m_status.attack_delay = static_cast<uint8_t>(hb::shared::calc::attack_delay(
			game.m_client_list[client_h]->m_item_list[weapon_index]->m_swing_speed,
			game.m_client_list[client_h]->m_str,
			game.m_client_list[client_h]->m_angelic_str));
	}

	game.send_notify_msg(0, client_h, Notify::LevelUpPoints, 0, 0, 0, 0);
	game.send_notify_msg(0, client_h, Notify::SettingSuccess, 0, 0, 0, 0);

}

bool check_limited_user(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) return false;

	// Safety net — if a traveler somehow reached level 20+, clamp exp
	if (memcmp(game.m_client_list[client_h]->m_location, "NONE", 4) == 0
		&& game.m_client_list[client_h]->m_level >= 20)
	{
		game.m_client_list[client_h]->m_exp = 0;
		game.send_notify_msg(0, client_h, Notify::TravelerLimitedLevel, 0, 0, 0, 0);
		return true;
	}

	return false;
}

void request_civil_right_handler(CGame& game, int client_h, char* data)
{
	uint16_t result;
	int  ret;

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;

	if (memcmp(game.m_client_list[client_h]->m_location, "NONE", 4) != 0) result = 0;
	else result = 1;

	if (game.m_client_list[client_h]->m_level < 5) result = 0;

	if (result == 1) {
		std::memset(game.m_client_list[client_h]->m_location, 0, sizeof(game.m_client_list[client_h]->m_location));
		strcpy(game.m_client_list[client_h]->m_location, game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name);
	}

	if (memcmp(game.m_client_list[client_h]->m_location, "are", 3) == 0)
		game.m_client_list[client_h]->m_side = 1;

	if (memcmp(game.m_client_list[client_h]->m_location, "elv", 3) == 0)
		game.m_client_list[client_h]->m_side = 2;

	hb::net::PacketResponseCivilRight pkt{};
	pkt.header.msg_id = MsgId::ResponseCivilRight;
	pkt.header.msg_type = result;
	hb::server::db::copy_text(pkt.location, hb::server::wire_text(game.m_client_list[client_h]->m_location));

	ret = game.m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&pkt), sizeof(pkt));
	switch (ret) {
	case sock::Event::QueueFull:
	case sock::Event::SocketError:
	case sock::Event::CriticalError:
	case sock::Event::SocketClosed:
		game.delete_client(client_h, true, true);
		return;
	}
	hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
}

void calc_exp_stock(CGame& game, int client_h)
{
	bool is_level_up;
	CItem* item;

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;
	if (game.m_client_list[client_h]->m_exp_stock <= 0) return;

	if (game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_type == smap::MapType::NoPenaltyNoReward) {
		game.m_client_list[client_h]->m_exp_stock = 0;
		return;
	}

	game.m_client_list[client_h]->m_exp += game.m_client_list[client_h]->m_exp_stock;
	game.m_client_list[client_h]->m_auto_exp_amount += game.m_client_list[client_h]->m_exp_stock;
	game.m_client_list[client_h]->m_exp_stock = 0;

	is_level_up = check_level_up(game, client_h);

	if (check_limited_user(game, client_h) == false) {
		game.send_notify_msg(0, client_h, Notify::Exp, 0, 0, 0, 0);
	}

	if ((is_level_up) && (game.m_client_list[client_h]->m_level <= 5)) {
		item = new CItem;
		if (game.m_item_manager->init_item_attr(item, hb::shared::item::ItemId::Gold) == false) {
			delete item;
			return;
		}
		else item->m_instance.count = (uint32_t)100000;
		game.m_item_manager->add_item(client_h, item, 0);
	}

	if ((is_level_up) && (game.m_client_list[client_h]->m_level > 5) && (game.m_client_list[client_h]->m_level <= 20)) {
		item = new CItem;
		if (game.m_item_manager->init_item_attr(item, hb::shared::item::ItemId::Gold) == false) {
			delete item;
			return;
		}
		else item->m_instance.count = (uint32_t)100000;
		game.m_item_manager->add_item(client_h, item, 0);
	}
}

void restore_player_rating(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) return;

	if (game.m_client_list[client_h]->m_rating < -10000) game.m_client_list[client_h]->m_rating = 0;
	if (game.m_client_list[client_h]->m_rating > 10000) game.m_client_list[client_h]->m_rating = 0;
}

int get_exp_level(CGame& game, uint32_t exp)
{
	

	for(int i = 1; i + 1 < level_exp_table_size; i++)
		if ((game.m_level_exp_table[i] <= exp) && (game.m_level_exp_table[i + 1] > exp)) return i;

	return 0;
}

void get_exp(CGame& game, int client_h, uint32_t exp, bool is_attacker_own)
{
	double v1, v2, v3;
	int iH;
	uint32_t time = GameClock::GetTimeMS(), unit_value;
	int total_party_members;

	if (game.m_client_list[client_h] == 0) return;
	if (exp <= 0) return;

	if (game.m_client_list[client_h]->m_level <= 80) {
		v1 = (double)(80 - game.m_client_list[client_h]->m_level);
		v2 = v1 * 0.025f;
		v3 = (double)exp;
		v1 = (v2 + 1.025f) * v3;
		exp = (uint32_t)v1;
	}
	else { //Lower exp
		if ((game.m_client_list[client_h]->m_level >= 80) && ((strcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_name, "aresdend1") == 0) || (strcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_name, "elvined1") == 0))) {
			exp = (exp / 10);
		}
		else if ((strcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_name, "aresdend1") == 0) || (strcmp(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_name, "elvined1") == 0)) {
			exp = (exp * 1 / 4);
		}
	}

	if ((game.m_client_list[client_h]->m_party_id != 0) && (game.m_client_list[client_h]->m_party_status == PartyStatus::Confirm)) {
		if (game.m_party_info[game.m_client_list[client_h]->m_party_id].total_members > 0) {

			int member_slots = game.m_party_info[game.m_client_list[client_h]->m_party_id].total_members;
			if (member_slots > hb::shared::limits::MaxPartyMembers) {
				hb::logger::error<log_channel::events>("Party bug: member count {} exceeds limit", member_slots);
				member_slots = hb::shared::limits::MaxPartyMembers;
			}

			total_party_members = 0;
			for(int i = 0; i < member_slots; i++) {
				iH = game.m_party_info[game.m_client_list[client_h]->m_party_id].index[i];
				if ((game.m_client_list[iH] != 0) && (game.m_client_list[iH]->m_hp > 0)) {
					if ((strlen(game.m_map_list[game.m_client_list[iH]->m_map_index]->m_name)) == (strlen(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_name))) {
						if (memcmp(game.m_map_list[game.m_client_list[iH]->m_map_index]->m_name, game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_name, strlen(game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_name)) == 0) {
							total_party_members++;
						}
					}
				}
			}

			v1 = (double)exp;
			v2 = v1;

			if (total_party_members > 1)
			{
				v2 = (v1 + (v1 * (double)(total_party_members / hb::shared::limits::MaxPartyMembers))) / (double)total_party_members;
			}

			v3 = v2 + 5.0e-1;
			unit_value = (uint32_t)v3;

			for(int i = 0; i < total_party_members; i++) {

				iH = game.m_party_info[game.m_client_list[client_h]->m_party_id].index[i];
				if ((game.m_client_list[iH] != 0) && (game.m_client_list[iH]->m_skill_using_status[19] != 1) && (game.m_client_list[iH]->m_hp > 0)) { // Is player alive ??
					if (game.m_client_list[iH]->m_status.slate_exp)  unit_value *= 3;
					// Who may not be touched is paid nothing; the others' shares stay what they are (HH-0465)
					if (!hb::server::forced_logout::is_untouchable(game, *game.m_client_list[iH])) game.m_client_list[iH]->m_exp_stock += unit_value;
				}
			}
		}
	}
	else {
		if ((game.m_client_list[client_h] != 0) && (game.m_client_list[client_h]->m_skill_using_status[19] != 1) && (game.m_client_list[client_h]->m_hp > 0)) { // Is player alive ??
			if (game.m_client_list[client_h]->m_status.slate_exp)  exp *= 3;
			if (!hb::server::forced_logout::is_untouchable(game, *game.m_client_list[client_h])) game.m_client_list[client_h]->m_exp_stock += exp;
		}
	}
}

} // namespace hb::server::player_progression
