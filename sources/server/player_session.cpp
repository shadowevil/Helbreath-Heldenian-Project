#include "player_session.h"
#include "game.h"
#include "client.h"
#include "map.h"
#include "log.h"
#include "server_log_channels.h"
#include "action/health.h"
#include "string_compat.h"
#include <cstring>
#include "player_stats.h"
#include "teleport_handler.h"

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;
namespace health = hb::server::action::health;
namespace hp_cause = hb::server::action::hp_cause;

namespace hb::server::player_session
{

int force_player_disconnect(CGame& game, int num)
{
	int cnt;

	cnt = 0;
	for(int i = 1; i < MaxClients; i++)
		if (game.m_client_list[i] != 0) {
			if (game.m_client_list[i]->m_is_init_complete)
				game.delete_client(i, true, true);
			else game.delete_client(i, false, false);
			cnt++;
			if (cnt >= num) break;
		}

	return cnt;
}

void force_disconnect_account(CGame& game, char* account_name, uint16_t count)
{
	

	for(int i = 1; i < MaxClients; i++)
		if ((game.m_client_list[i] != 0) && (hb_strnicmp(game.m_client_list[i]->m_account_name, account_name, hb::shared::limits::AccountNameLen - 1) == 0)) {
			hb::logger::log("Client {}: force disconnect char={} account={} count={}", i, game.m_client_list[i]->m_char_name, game.m_client_list[i]->m_account_name, count);


			game.send_notify_msg(0, i, Notify::ForceDisconn, count, 0, 0, 0);
		}
}

void request_restart_handler(CGame& game, int client_h)
{
	char  tmp_map[32];

	if (game.m_client_list[client_h] == 0) return;

	if (game.m_client_list[client_h]->m_is_killed) {

		strcpy(tmp_map, game.m_client_list[client_h]->m_map_name);
		std::memset(game.m_client_list[client_h]->m_map_name, 0, sizeof(game.m_client_list[client_h]->m_map_name));

		if (strcmp(game.m_client_list[client_h]->m_location, "NONE") == 0) {
			strcpy(game.m_client_list[client_h]->m_map_name, "default");
		}
		else {
			if ((strcmp(game.m_client_list[client_h]->m_location, "aresden") == 0) || (strcmp(game.m_client_list[client_h]->m_location, "arehunter") == 0)) {
				if (game.m_is_crusade_mode) {
					if (game.m_client_list[client_h]->m_dead_penalty_time > 0) {
						std::memset(game.m_client_list[client_h]->m_locked_map_name, 0, sizeof(game.m_client_list[client_h]->m_locked_map_name));
						strcpy(game.m_client_list[client_h]->m_locked_map_name, "aresden");
						game.m_client_list[client_h]->m_locked_map_time = 60 * 5;
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10; // v2.04
					}
					else {
						memcpy(game.m_client_list[client_h]->m_map_name, "resurr1", 7);
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10;
					}
				}
				if (strcmp(tmp_map, "elvine") == 0) {
					memcpy(game.m_client_list[client_h]->m_map_name, "elvjail", 7);
					strcpy(game.m_client_list[client_h]->m_locked_map_name, "elvjail");
					game.m_client_list[client_h]->m_locked_map_time = 60 * 3;
				}
				else if (game.m_client_list[client_h]->m_level > 80)
					memcpy(game.m_client_list[client_h]->m_map_name, "resurr1", 7);
				else memcpy(game.m_client_list[client_h]->m_map_name, "arefarm", 7);
			}
			else {
				if (game.m_is_crusade_mode) {
					if (game.m_client_list[client_h]->m_dead_penalty_time > 0) {
						std::memset(game.m_client_list[client_h]->m_locked_map_name, 0, sizeof(game.m_client_list[client_h]->m_locked_map_name));
						strcpy(game.m_client_list[client_h]->m_locked_map_name, "elvine");
						game.m_client_list[client_h]->m_locked_map_time = 60 * 5;
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10; // v2.04
					}
					else {
						memcpy(game.m_client_list[client_h]->m_map_name, "resurr2", 7);
						game.m_client_list[client_h]->m_dead_penalty_time = 60 * 10;
					}
				}
				if (strcmp(tmp_map, "aresden") == 0) {
					memcpy(game.m_client_list[client_h]->m_map_name, "arejail", 7);
					strcpy(game.m_client_list[client_h]->m_locked_map_name, "arejail");
					game.m_client_list[client_h]->m_locked_map_time = 60 * 3;

				}
				else if (game.m_client_list[client_h]->m_level > 80)
					memcpy(game.m_client_list[client_h]->m_map_name, "resurr2", 7);
				else memcpy(game.m_client_list[client_h]->m_map_name, "elvfarm", 7);
			}
		}

		game.m_client_list[client_h]->m_is_killed = false;
		health::set(game, health::player(client_h), hb::server::player_stats::get_max_hp(game, client_h), hp_cause::revive);
		game.m_client_list[client_h]->m_hunger_status = 100;

		std::memset(tmp_map, 0, sizeof(tmp_map));
		strcpy(tmp_map, game.m_client_list[client_h]->m_map_name);
		hb::server::teleport_handler::request_teleport_handler(game, client_h, "2   ", tmp_map, -1, -1);
	}
}

void request_resurrect_player(CGame& game, int client_h, bool resurrect)
{
	short sX, sY;

	if (game.m_client_list[client_h] == 0) return;

	sX = game.m_client_list[client_h]->m_x;
	sY = game.m_client_list[client_h]->m_y;

	if (resurrect == false) {
		game.m_client_list[client_h]->m_is_being_resurrected = false;
		return;
	}

	if (game.m_client_list[client_h]->m_is_being_resurrected == false) {
		try
		{
			hb::logger::warn<log_channel::security>("(!!!) Player({}) Tried To Use Resurrection Hack", game.m_client_list[client_h]->m_char_name);
			game.delete_client(client_h, true, true, true, true);
		}
		catch (...)
		{
		}
		return;
	}

	hb::logger::log("Resurrect Player! {}", game.m_client_list[client_h]->m_char_name);

	game.m_client_list[client_h]->m_is_killed = false;
	health::set(game, health::player(client_h), hb::server::player_stats::get_max_hp(game, client_h) / 2, hp_cause::revive);
	game.m_client_list[client_h]->m_mp = hb::server::player_stats::get_max_mp(game, client_h);
	game.m_client_list[client_h]->m_sp = hb::server::player_stats::get_max_sp(game, client_h);
	game.send_notify_msg(0, client_h, Notify::Sp, 0, 0, 0, 0);
	game.m_client_list[client_h]->m_hunger_status = 100;

	game.m_client_list[client_h]->m_is_being_resurrected = false;

	hb::server::teleport_handler::request_teleport_handler(game, client_h, "2   ", game.m_client_list[client_h]->m_map_name, game.m_client_list[client_h]->m_x, game.m_client_list[client_h]->m_y);
}

} // namespace hb::server::player_session
