#include "game_cmd_goto.h"
#include "game.h"
#include "db/player_store.h"
#include <cstring>
#include <cstdio>
#include "server_command.h"

using namespace hb::shared::net;
/// <summary>Teleports the GM next to the named player: to the live position when the player is online, otherwise to the last-logout position stored in the player database.</summary>
/// <tags>gm command, teleport, offline player</tags>
bool GameCmdGoto::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	if (args == nullptr || args[0] == '\0')
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Usage: /goto <playername>");
		return true;
	}

	int target_h = hb::server::admin::find_client_by_name(*game, args);
	if (target_h != 0 && game->m_client_list[target_h] != nullptr)
	{
		if (hb::server::admin::gm_teleport_to(*game, client_h, game->m_client_list[target_h]->m_map_name,
			game->m_client_list[target_h]->m_x, game->m_client_list[target_h]->m_y))
		{
			char buf[64];
			std::snprintf(buf, sizeof(buf), "Teleported to %s.", game->m_client_list[target_h]->m_char_name);
			game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, buf);
		}
		else
		{
			game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Teleport failed (invalid map).");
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

	if (hb::server::admin::gm_teleport_to(*game, client_h, state.map_name, static_cast<short>(state.map_x), static_cast<short>(state.map_y)))
	{
		char buf[64];
		std::snprintf(buf, sizeof(buf), "Teleported to %s's last position (offline).", state.character_name);
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, buf);
	}
	else
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Teleport failed (invalid map).");
	}

	return true;
}
