#include "connection_monitor.h"
#include "game.h"
#include "common_types.h"
#include "net_messages.h"
#include "time_utils.h"
#include "client.h"
#include "map.h"
#include "login_server.h"
#include "item_manager.h"
#include "regen_manager.h"
#include "status_effect_manager.h"
#include "war_manager.h"
#include "refusal_log.h"
#include "log.h"
#include "server_log_channels.h"
#include "version.h"
#include "packet/shared_packets.h"
#include "item/item_enums.h"
#include "notify_sender.h"
#include <chrono>
#include <cstdint>
#include <cstring>
#include <tuple>
#include "entity_stream.h"
#include "player_progression.h"
#include "player_persistence.h"
#include "teleport_handler.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;

namespace hb::server::connection_monitor
{

void check_client_response_time(CGame& game)
{
	int max_super_attack, value;
	uint32_t time;
	short item_index;
	static uint32_t s_dwLastIdleLog = 0;

	time = GameClock::GetTimeMS();

	// A login connection is closed after its first message is handled, so any live one is still waiting for it
	// (HH-0193). The drop log is capped: a flood of silent connections must not flood the log.
	static hb::server::refusal_log_limiter login_timeout_log;
	for (int i = 0; i < MaxClientLoginSock; i++) {
		const LoginClient* lc = game._lclients[i];
		if (lc == nullptr || lc->is_held || (time - lc->accept_time) <= static_cast<uint32_t>(login_first_message_timeout)) continue;

		const hb::server::refusal_log_limiter::verdict logged = login_timeout_log.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
		{
			hb::logger::warn<log_channel::security>("{} further login timeout(s) not logged", logged.suppressed);
		}
		if (logged.log)
		{
			hb::logger::warn<log_channel::security>("Login connection from {} dropped: no complete message within {} ms",
				lc->ip, login_first_message_timeout);
		}
		hb::server::login::delete_login_client(game, i);
	}

	for(int i = 1; i < MaxClients; i++) {
		if (game.m_client_list[i] != 0) {

			// A body has no connection to time out, and nothing may move it: only its regeneration and poison go on
			if (hb::server::forced_logout::is_body(*game.m_client_list[i])) {
				if (!hb::server::forced_logout::is_untouchable(game, *game.m_client_list[i]))
					game.m_regen_manager->process_client_tick(i, time);
				continue;
			}

			if ((time - game.m_client_list[i]->m_time) > (uint32_t)game.m_client_timeout) {
				if (game.m_client_list[i]->m_is_init_complete) {
					hb::logger::log("Client timeout: {}", game.m_client_list[i]->m_ip_address);

					hb::server::forced_logout::begin(game, i, hb::server::forced_logout::cause::line_lost);
					continue;
				}
				else if ((time - game.m_client_list[i]->m_time) > (uint32_t)game.m_client_timeout) {
					game.delete_client(i, false, false);
				}
			}
			else if (game.m_client_list[i]->m_is_init_complete) {
				uint32_t idle = time - game.m_client_list[i]->m_time;
				if (idle > 5000 && (time - game.m_client_list[i]->m_last_msg_time) > 5000 &&
					(time - s_dwLastIdleLog) > 5000) {
					hb::logger::log("[NET] IDLE slot={} idle={}ms lastmsg=0x{:08X} lastage={}ms size={} char={} ip={}", i, idle, game.m_client_list[i]->m_last_msg_id, time - game.m_client_list[i]->m_last_msg_time, game.m_client_list[i]->m_last_msg_size, game.m_client_list[i]->m_char_name, game.m_client_list[i]->m_ip_address);
					s_dwLastIdleLog = time;
				}

				// AFK detection: 3 minutes of no meaningful activity
				constexpr uint32_t AFK_TIMEOUT_MS = 180000;
				bool was_afk = game.m_client_list[i]->m_status.afk;
				bool now_afk = (time - game.m_client_list[i]->m_afk_activity_time) > AFK_TIMEOUT_MS;
				if (was_afk != now_afk) {
					game.m_client_list[i]->m_status.afk = now_afk;
					hb::server::entity_stream::send_event_to_near_client_type_a(game, i, hb::shared::owner_class::Player,
						Type::NullAction, 0, 0, 0);
				}

				game.m_client_list[i]->m_time_left_rating--;
				if (game.m_client_list[i]->m_time_left_rating < 0) game.m_client_list[i]->m_time_left_rating = 0;

				game.m_regen_manager->process_client_tick(i, time);

				if (hb::server::player_persistence::check_character_data(game, i) == false) {
					game.delete_client(i, true, true);
					continue;
				}

				if ((game.m_map_list[game.m_client_list[i]->m_map_index]->m_is_fight_zone == false) &&
					((time - game.m_client_list[i]->m_auto_save_time) > (uint32_t)game.m_autosave_interval)) {
					g_login->local_save_player_data(i);
					game.m_client_list[i]->m_auto_save_time += game.m_autosave_interval;
					if (time - game.m_client_list[i]->m_auto_save_time > (uint32_t)game.m_autosave_interval) game.m_client_list[i]->m_auto_save_time = time;
				}

				if ((time - game.m_client_list[i]->m_exp_stock_time) > (uint32_t)ExpStockTime) {
					game.m_client_list[i]->m_exp_stock_time += ExpStockTime;
					if (time - game.m_client_list[i]->m_exp_stock_time > (uint32_t)ExpStockTime) game.m_client_list[i]->m_exp_stock_time = time;
					hb::server::player_progression::calc_exp_stock(game, i);
					game.m_item_manager->check_unique_item_equipment(i);
					game.m_war_manager->check_crusade_result_calculation(i);
					game.m_war_manager->check_heldenian_result_calculation(i);
				}

				if ((time - game.m_client_list[i]->m_auto_exp_time) > (uint32_t)AutoExpTime) {
					value = (game.m_client_list[i]->m_level / 2);
					if (value <= 0) value = 1;
					uint32_t value_dw = static_cast<uint32_t>(value);
					if (game.m_client_list[i]->m_auto_exp_amount < value_dw) {
						if ((game.m_client_list[i]->m_exp + value_dw) < game.m_client_list[i]->m_next_level_exp) {
							hb::server::player_progression::get_exp(game, i, value_dw, false);
							hb::server::player_progression::calc_exp_stock(game, i);
						}
					}

					game.m_client_list[i]->m_auto_exp_amount = 0;
					game.m_client_list[i]->m_auto_exp_time += AutoExpTime;
					if (time - game.m_client_list[i]->m_auto_exp_time > (uint32_t)AutoExpTime) game.m_client_list[i]->m_auto_exp_time = time;
				}

				if (game.m_client_list[i]->m_special_ability_time == 3) {
					game.send_notify_msg(0, i, Notify::SpecialAbilityEnabled, 0, 0, 0, 0);
					item_index = game.m_client_list[i]->m_item_equipment_status[to_int(EquipPos::RightHand)];
					if (item_index != -1) {
						if ((game.m_client_list[i]->m_item_list[item_index]->m_id_num == 865) || (game.m_client_list[i]->m_item_list[item_index]->m_id_num == 866)) {
							if ((game.m_client_list[i]->m_int + game.m_client_list[i]->m_angelic_int) > 99 && (game.m_client_list[i]->m_mag + game.m_client_list[i]->m_angelic_mag) > 99) {
								game.m_client_list[i]->m_magic_mastery[94] = true;
								game.send_notify_msg(0, i, Notify::ForceMasteryRefresh, 0, 0, 0, 0);
							}
						}
					}
				}
				game.m_client_list[i]->m_special_ability_time -= 3;
				if (game.m_client_list[i]->m_special_ability_time < 0) game.m_client_list[i]->m_special_ability_time = 0;

				if (game.m_client_list[i]->m_is_special_ability_enabled) {
					uint32_t elapsedSec = (time - game.m_client_list[i]->m_special_ability_start_time) / 1000;
					if (elapsedSec > static_cast<uint32_t>(game.m_client_list[i]->m_special_ability_last_sec)) {
						game.send_notify_msg(0, i, Notify::SpecialAbilityStatus, 3, 0, 0, 0);
						game.m_client_list[i]->m_is_special_ability_enabled = false;
						game.m_client_list[i]->m_special_ability_time = SpecialAbilityTimeSec;
						game.m_client_list[i]->m_appearance.effect_type = 0;
						hb::server::entity_stream::send_event_to_near_client_type_a(game, i, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
					}
				}

				game.m_client_list[i]->m_locked_map_time -= 3;
				if (game.m_client_list[i]->m_locked_map_time < 0) {
					game.m_client_list[i]->m_locked_map_time = 0;
					std::memset(game.m_client_list[i]->m_locked_map_name, 0, sizeof(game.m_client_list[i]->m_locked_map_name));
					strcpy(game.m_client_list[i]->m_locked_map_name, "NONE");
				}

				game.m_client_list[i]->m_dead_penalty_time -= 3;
				if (game.m_client_list[i]->m_dead_penalty_time < 0) game.m_client_list[i]->m_dead_penalty_time = 0;

				// GMs with /gm on bypass all forced recalls and level restrictions
				if (!game.m_client_list[i]->m_is_gm_mode) {

				if ((game.m_client_list[i]->m_is_war_location) && hb::server::map::is_enemy_zone(game, i)) {
					if (game.m_is_crusade_mode == false)
						if (game.m_client_list[i]->m_is_inside_own_town == false)
							game.m_client_list[i]->m_time_left_force_recall--;

					if (game.m_client_list[i]->m_time_left_force_recall <= 0) {
						game.m_client_list[i]->m_time_left_force_recall = 0;
						game.m_client_list[i]->m_war_begin_time = time;
						game.m_client_list[i]->m_is_war_location = false;

						game.send_notify_msg(0, i, Notify::ToBeRecalled, 0, 0, 0, 0);
						hb::server::teleport_handler::force_recall_teleport(game, i, "1   ");
					}
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((game.m_is_heldenian_mode) && (game.m_map_list[game.m_client_list[i]->m_map_index] != 0)) {
					if (game.m_war_manager->check_heldenian_map(i, game.m_bt_field_map_index, hb::shared::owner_class::Player) == 1) {
						game.m_status_effect_manager->set_hero_flag(i, hb::shared::owner_class::Player, true);
					}
					else {
						game.m_status_effect_manager->set_hero_flag(i, hb::shared::owner_class::Player, false);
					}
				}

				if (game.m_client_list[i] == nullptr) continue;
				if (game.m_client_list[i]->m_skill_msg_recv_count >= 2) {
					hb::server::forced_logout::begin(game, i, hb::server::forced_logout::cause::own_fault);
					continue;
				}
				else {
					game.m_client_list[i]->m_skill_msg_recv_count = 0;
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((game.m_client_list[i]->m_level < game.m_map_list[game.m_client_list[i]->m_map_index]->m_level_requirement)) {
					game.send_notify_msg(0, i, Notify::ToBeRecalled, 0, 0, 0, 0);
					hb::server::teleport_handler::force_recall_teleport(game, i, "0   ");
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((game.m_map_list[game.m_client_list[i]->m_map_index]->m_upper_level_limit != 0) &&
					(game.m_client_list[i]->m_level > game.m_map_list[game.m_client_list[i]->m_map_index]->m_upper_level_limit)) {
					game.send_notify_msg(0, i, Notify::ToBeRecalled, 0, 0, 0, 0);
					if (game.m_client_list[i]->m_side == 1) {
						hb::server::teleport_handler::force_recall_teleport(game, i, "2   ", "aresden", -1, -1);
					}
					else if (game.m_client_list[i]->m_side == 2) {
						hb::server::teleport_handler::force_recall_teleport(game, i, "2   ", "elvine", -1, -1);
					}
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((strcmp(game.m_client_list[i]->m_location, "elvine") != 0) &&
					(strcmp(game.m_client_list[i]->m_location, "elvhunter") != 0) &&
					(strcmp(game.m_client_list[i]->m_location, "arehunter") != 0) &&
					(strcmp(game.m_client_list[i]->m_location, "aresden") != 0) &&
					(game.m_client_list[i]->m_level >= 20)) {
					hb::logger::warn<log_channel::security>("Traveller hack: IP={} player={}, traveller exceeds level 19", game.m_client_list[i]->m_ip_address, game.m_client_list[i]->m_char_name);
					hb::server::forced_logout::begin(game, i, hb::server::forced_logout::cause::own_fault);
					continue;
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((game.m_map_list[game.m_client_list[i]->m_map_index]->m_is_apocalypse_map) &&
					(game.m_is_apocalypse_mode == false))
				{
					hb::server::teleport_handler::force_recall_teleport(game, i, "1   ");
				}

				if (game.m_client_list[i] == nullptr) continue;
				if (((memcmp(game.m_client_list[i]->m_location, "arehunter", 9) == 0) || (memcmp(game.m_client_list[i]->m_location, "elvhunter", 9) == 0)) &&
					((strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "2ndmiddle") == 0) || (strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "middleland") == 0))) {
					game.send_notify_msg(0, i, Notify::ToBeRecalled, 0, 0, 0, 0);
					hb::server::teleport_handler::force_recall_teleport(game, i, "1   ");
				}

				if (game.m_client_list[i] == nullptr) continue;
				if (game.m_is_apocalypse_mode) {
					if (memcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "abaddon", 7) == 0)
						game.send_notify_msg(0, i, Notify::ApocGateOpen, 167, 169, 0, game.m_client_list[i]->m_map_name);
					else if (memcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "icebound", 8) == 0)
						game.send_notify_msg(0, i, Notify::ApocGateOpen, 89, 31, 0, game.m_client_list[i]->m_map_name);
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((game.m_is_apocalypse_mode) &&
					(memcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "icebound", 8) == 0) &&
					((game.m_client_list[i]->m_x == 89 && game.m_client_list[i]->m_y == 31) ||
						(game.m_client_list[i]->m_x == 89 && game.m_client_list[i]->m_y == 32) ||
						(game.m_client_list[i]->m_x == 90 && game.m_client_list[i]->m_y == 31) ||
						(game.m_client_list[i]->m_x == 90 && game.m_client_list[i]->m_y == 32))) {
					hb::server::teleport_handler::force_recall_teleport(game, i, "2   ", "druncncity", -1, -1);
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((memcmp(game.m_client_list[i]->m_location, "are", 3) == 0) &&
					(strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "elvfarm") == 0)) {
					game.send_notify_msg(0, i, Notify::ToBeRecalled, 0, 0, 0, 0);
					hb::server::teleport_handler::force_recall_teleport(game, i, "0   ");
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((memcmp(game.m_client_list[i]->m_location, "elv", 3) == 0) &&
					(strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "arefarm") == 0)) {
					game.send_notify_msg(0, i, Notify::ToBeRecalled, 0, 0, 0, 0);
					hb::server::teleport_handler::force_recall_teleport(game, i, "0   ");
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((strcmp(game.m_map_list[game.m_client_list[i]->m_map_index]->m_name, "middleland") == 0)
					&& (strcmp(game.m_client_list[i]->m_location, "NONE") == 0)) {
					game.send_notify_msg(0, i, Notify::ToBeRecalled, 0, 0, 0, 0);
					hb::server::teleport_handler::force_recall_teleport(game, i, "0   ");
				}

				if (game.m_client_list[i] == nullptr) continue;
				if ((game.m_client_list[i]->m_in_recall_impossible_map)) {
					game.m_client_list[i]->m_time_left_force_recall--;
					if (game.m_client_list[i]->m_time_left_force_recall <= 0) {
						game.m_client_list[i]->m_time_left_force_recall = 0;
						game.m_client_list[i]->m_in_recall_impossible_map = false;
						game.send_notify_msg(0, i, Notify::ToBeRecalled, 0, 0, 0, 0);
						hb::server::teleport_handler::force_recall_teleport(game, i, "0   ");
					}
				}

				} // end GM bypass

				if (game.m_client_list[i] == nullptr) continue;
				game.m_client_list[i]->m_super_attack_count++;
				if (game.m_client_list[i]->m_super_attack_count > 12) {

					game.m_client_list[i]->m_super_attack_count = 0;
					max_super_attack = (game.m_client_list[i]->m_level / 10);
					if (game.m_client_list[i]->m_super_attack_left < max_super_attack) game.m_client_list[i]->m_super_attack_left++;

					game.send_notify_msg(0, i, Notify::SuperAttackLeft, 0, 0, 0, 0);
				}

				game.m_client_list[i]->m_time_left_firm_stamina--;
				if (game.m_client_list[i]->m_time_left_firm_stamina < 0) game.m_client_list[i]->m_time_left_firm_stamina = 0;

				if (game.m_client_list[i] == nullptr) continue;
				if (game.m_client_list[i]->m_is_sending_map_status) game.m_war_manager->send_map_status(i);

				if (game.m_client_list[i]->m_construction_point > 0) {
					game.m_war_manager->check_commander_construction_point(i);
				}
			}
		}
	}
}

void check_connection_handler(CGame& game, int client_h, char* data, std::size_t msg_size, bool already_responded)
{
	uint32_t time_rcv, time, time_gap_client, time_gap_server;

	if (game.m_client_list[client_h] == 0) return;

	time = GameClock::GetTimeMS();
	const auto* req = game.packet_or_refuse<hb::net::PacketCommandCheckConnection>(client_h, data, msg_size);
	if (!req) return;
	time_rcv = req->time_ms;

	if (game.m_client_list[client_h]->m_initial_check_time_received == 0) {
		game.m_client_list[client_h]->m_initial_check_time_received = time_rcv;
		game.m_client_list[client_h]->m_initial_check_time = time;
	}
	else {
		time_gap_client = (time_rcv - game.m_client_list[client_h]->m_initial_check_time_received);
		time_gap_server = (time - game.m_client_list[client_h]->m_initial_check_time);

		if (time_gap_client < time_gap_server) return;
		if ((time_gap_client - time_gap_server) >= (uint32_t)game.m_client_timeout) {
			hb::server::forced_logout::begin(game, client_h, hb::server::forced_logout::cause::own_fault);
			return;
		}
	}

	if (!already_responded) {
		hb::net::PacketCommandCheckConnection resp{};
		resp.header.msg_id = MsgId::CommandCheckConnection;
		resp.header.msg_type = MsgType::Confirm;
		resp.time_ms = time_rcv;
		game.m_client_list[client_h]->m_socket->send_msg(reinterpret_cast<char*>(&resp), sizeof(resp));
	}

	// Keepalives can arrive before the login cache. Leave the warning timer untouched until notices can be sent.
	if (!game.m_client_list[client_h]->m_is_init_data_sent) return;

	// Client version check, notice-only (login already gated protocol and build): every 5 minutes an outdated
	// client release gets a notice, and a different Build ID gets a log line. Nothing here refuses a client.
	constexpr uint32_t version_notice_interval_ms = 300000;
	namespace version = hb::shared::version;
	// copied out of the packed packet before use
	const int their_major = req->client_major;
	const int their_minor = req->client_minor;
	const int their_patch = req->client_patch;
	const uint16_t their_build_high = req->build_id_high;
	const uint16_t their_build_low = req->build_id_low;
	const bool sent_version = their_major != 0 || their_minor != 0 || their_patch != 0
		|| their_build_high != 0 || their_build_low != 0;
	if (sent_version && time - game.m_client_list[client_h]->m_last_version_warning_time >= version_notice_interval_ms) {
		const version::release& expected = version::client_release;
		const bool outdated = std::tie(their_major, their_minor, their_patch)
			< std::tie(expected.major, expected.minor, expected.patch);
		const bool build_differs = their_build_high != version::build_id_high()
			|| their_build_low != version::build_id_low();
		if (outdated || build_differs) {
			game.m_client_list[client_h]->m_last_version_warning_time = time;
		}
		if (outdated)
		{
			hb::server::notify_sender::send_notice(game, client_h, "notice.client.outdated",
				{ { "major", static_cast<std::int64_t>(their_major) },
				  { "minor", static_cast<std::int64_t>(their_minor) },
				  { "patch", static_cast<std::int64_t>(their_patch) },
				  { "expected", version::release_version(version::component::client) } });
		}
		if (build_differs) {
			hb::logger::log("Client {} runs Build {}+{}, server is Build {} (notice only)",
				game.m_client_list[client_h]->m_char_name, their_build_high, their_build_low, version::build_id());
		}
	}
}

} // namespace hb::server::connection_monitor
