#include "game_cmd_come.h"
#include "game.h"
#include "db/player_store.h"
#include <cstring>
#include <cstdio>
#include "server_command.h"

using namespace hb::shared::net;
bool GameCmdCome::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	if (args == nullptr || args[0] == '\0')
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Usage: /come <playername>");
		return true;
	}

	const char* gmMap = game->m_client_list[client_h]->m_map_name;
	short gmX = game->m_client_list[client_h]->m_x;
	short gmY = game->m_client_list[client_h]->m_y;

	int target_h = hb::server::admin::find_client_by_name(*game, args);
	if (target_h != 0 && game->m_client_list[target_h] != nullptr)
	{
		if (hb::server::admin::gm_teleport_to(*game, target_h, gmMap, gmX, gmY))
		{
			game->send_notify_msg(0, target_h, Notify::NoticeMsg, 0, 0, 0, "You have been summoned by a GM.");

			char buf[64];
			std::snprintf(buf, sizeof(buf), "Summoned %s to your location.", game->m_client_list[target_h]->m_char_name);
			game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, buf);
		}
		else
		{
			game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Summon failed.");
		}
		return true;
	}

	char account_name[12];
	std::memset(account_name, 0, sizeof(account_name));
	if (!resolve_character_to_account(args, account_name, sizeof(account_name)))
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Player not found.");
		return true;
	}

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr)
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Failed to open the player database.");
		return true;
	}

	character_state state{};
	bool loaded = load_character_state(db, args, state);
	if (!loaded)
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Failed to load character data.");
		return true;
	}

	std::memset(state.map_name, 0, sizeof(state.map_name));
	std::memcpy(state.map_name, gmMap, 10);
	state.map_x = gmX;
	state.map_y = gmY;

	insert_character_state(db, state);

	char buf[80];
	std::snprintf(buf, sizeof(buf), "Updated %s's saved location (takes effect on next login).", state.character_name);
	game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, buf);

	return true;
}
