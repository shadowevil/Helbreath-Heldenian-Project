#include "game_cmd_goto.h"
#include "game.h"
#include "notify_sender.h"
#include "db/player_store.h"
#include <cstring>
#include "server_command.h"

/// <summary>Teleports the GM next to the named player: to the live position when the player is online, otherwise to the last-logout position stored in the player database.</summary>
/// <tags>gm command, teleport, offline player</tags>
bool GameCmdGoto::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	if (args == nullptr || args[0] == '\0')
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.goto_usage");
		return true;
	}

	int target_h = hb::server::admin::find_client_by_name(*game, args);
	if (target_h != 0 && game->m_client_list[target_h] != nullptr)
	{
		if (hb::server::admin::gm_teleport_to(*game, client_h, game->m_client_list[target_h]->m_map_name,
			game->m_client_list[target_h]->m_x, game->m_client_list[target_h]->m_y))
		{
			hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.goto_online_success",
				{{"name", game->m_client_list[target_h]->m_char_name}});
		}
		else
		{
			hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.goto_invalid_map");
		}
		return true;
	}

	char account_name[12];
	std::memset(account_name, 0, sizeof(account_name));
	if (!resolve_character_to_account(args, account_name, sizeof(account_name)))
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.player_not_found");
		return true;
	}

	hb::server::db::player_db* db = hb::server::db::open_player_database();
	if (db == nullptr)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.player_database_open_failed");
		return true;
	}

	character_state state{};
	bool loaded = load_character_state(db, args, state);

	if (!loaded)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.character_load_failed");
		return true;
	}

	if (hb::server::admin::gm_teleport_to(*game, client_h, state.map_name, static_cast<short>(state.map_x), static_cast<short>(state.map_y)))
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.goto_offline_success",
			{{"name", state.character_name}});
	}
	else
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.goto_invalid_map");
	}

	return true;
}
