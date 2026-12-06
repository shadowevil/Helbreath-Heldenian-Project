#include "player_modes.h"

#include <cstring>
#include <string_view>
#include "game.h"
#include "client.h"
#include "map.h"
#include "login_server.h"
#include "packet/shared_packets.h"
#include "entity_stream.h"

using namespace hb::shared::net;
using namespace hb::shared::action;
using namespace hb::server::net;
using namespace hb::server::config;

namespace hb::server::player_modes
{

void toggle_combat_mode_handler(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;
	if (game.m_client_list[client_h]->m_is_killed) return;
	if (game.m_client_list[client_h]->m_skill_using_status[19]) return;

	if (!game.m_client_list[client_h]->m_appearance.is_walking) {
		game.m_client_list[client_h]->m_appearance.is_walking = true;
	}
	else {
		game.m_client_list[client_h]->m_appearance.is_walking = false;
	}

	hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);

}

void toggle_safe_attack_mode_handler(CGame& game, int client_h) //v1.1
{
	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;
	if (game.m_client_list[client_h]->m_is_killed) return;

	if (game.m_client_list[client_h]->m_is_safe_attack_mode)
		game.m_client_list[client_h]->m_is_safe_attack_mode = false;
	else game.m_client_list[client_h]->m_is_safe_attack_mode = true;

	game.send_notify_msg(0, client_h, Notify::SafeAttackMode, 0, 0, 0, 0);
}

void request_change_play_mode(CGame& game, int client_h)
{

	if (game.m_client_list[client_h] == 0) return;
	if (game.m_client_list[client_h]->m_player_kill_count > 0) return;
	if (game.m_client_list[client_h]->m_is_init_complete == false) return;

	if (memcmp(game.m_client_list[client_h]->m_map_name, "cityhall", 8) != 0) return;

	if (game.m_client_list[client_h]->m_level < 100 ||
		game.m_client_list[client_h]->m_is_player_civil) {
		if (memcmp(game.m_client_list[client_h]->m_location, "aresden", 7) == 0) strcpy(game.m_client_list[client_h]->m_location, "arehunter");
		else if (memcmp(game.m_client_list[client_h]->m_location, "elvine", 6) == 0) strcpy(game.m_client_list[client_h]->m_location, "elvhunter");
		else if (memcmp(game.m_client_list[client_h]->m_location, "arehunter", 9) == 0) strcpy(game.m_client_list[client_h]->m_location, "aresden");
		else if (memcmp(game.m_client_list[client_h]->m_location, "elvhunter", 9) == 0) strcpy(game.m_client_list[client_h]->m_location, "elvine");

		if (game.m_client_list[client_h]->m_is_player_civil)
			game.m_client_list[client_h]->m_is_player_civil = false;
		else game.m_client_list[client_h]->m_is_player_civil = true;

		game.send_notify_msg(0, client_h, Notify::ChangePlayMode, 0, 0, 0, game.m_client_list[client_h]->m_location);
		hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, 100, 0, 0, 0);
	}

	g_login->local_save_player_data(client_h);
}

void set_playing_status(CGame& game, int client_h)
{
	if (game.m_client_list[client_h] == 0) return;

	const std::string_view location = game.m_client_list[client_h]->m_location;

	game.m_client_list[client_h]->m_side = 0;
	game.m_client_list[client_h]->m_is_own_location = false;
	game.m_client_list[client_h]->m_is_player_civil = false;

	// "In own town" follows the map's location name, not its map name (2.20 Game.cpp:52866-52890, d-170): farms, barracks, huntzones and town dungeons count.
	const std::string_view map_location = game.m_map_list[game.m_client_list[client_h]->m_map_index]->m_location_name;
	if (location.substr(0, 3) == map_location.substr(0, 3)) {
		game.m_client_list[client_h]->m_is_own_location = true;
	}

	if (location.starts_with("are"))
		game.m_client_list[client_h]->m_side = 1;
	else if (location.starts_with("elv"))
		game.m_client_list[client_h]->m_side = 2;
	else {
		if (map_location == "elvine" || map_location == "aresden") {
			game.m_client_list[client_h]->m_is_own_location = true;
		}
		game.m_client_list[client_h]->m_is_neutral = true;
	}

	if (location.starts_with("arehunter") || location.starts_with("elvhunter")) {
		game.m_client_list[client_h]->m_is_player_civil = true;
	}

	if (memcmp(game.m_client_list[client_h]->m_map_name, "bisle", 5) == 0) {
		game.m_client_list[client_h]->m_is_player_civil = false;
	}

	if (memcmp(game.m_client_list[client_h]->m_map_name, "bsmith", 6) == 0 ||
		memcmp(game.m_client_list[client_h]->m_map_name, "gldhall", 7) == 0 ||
		memcmp(game.m_client_list[client_h]->m_map_name, "gshop", 5) == 0)
		game.m_client_list[client_h]->m_is_processing_allowed = true;
	else
		game.m_client_list[client_h]->m_is_processing_allowed = false;

	if (memcmp(game.m_client_list[client_h]->m_map_name, "wrhus", 5) == 0 ||
		memcmp(game.m_client_list[client_h]->m_map_name, "arewrhus", 8) == 0 ||
		memcmp(game.m_client_list[client_h]->m_map_name, "elvwrhus", 8) == 0)
		game.m_client_list[client_h]->m_is_inside_warehouse = true;
	else
		game.m_client_list[client_h]->m_is_inside_warehouse = false;

	if (memcmp(game.m_client_list[client_h]->m_map_name, "wzdtwr", 6) == 0)
		game.m_client_list[client_h]->m_is_inside_wizard_tower = true;
	else
		game.m_client_list[client_h]->m_is_inside_wizard_tower = false;
}

void force_change_play_mode(CGame& game, int client_h, bool notify)
{
	if (game.m_client_list[client_h] == 0) return;

	if (memcmp(game.m_client_list[client_h]->m_location, "arehunter", 9) == 0)
		strcpy(game.m_client_list[client_h]->m_location, "aresden");
	else if (memcmp(game.m_client_list[client_h]->m_location, "elvhunter", 9) == 0)
		strcpy(game.m_client_list[client_h]->m_location, "elvine");

	if (game.m_client_list[client_h]->m_is_player_civil)
		game.m_client_list[client_h]->m_is_player_civil = false;

	if (notify) {
		game.send_notify_msg(0, client_h, Notify::ChangePlayMode, 0, 0, 0, game.m_client_list[client_h]->m_location);
		hb::server::entity_stream::send_event_to_near_client_type_a(game, client_h, hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
	}
}

} // namespace hb::server::player_modes
