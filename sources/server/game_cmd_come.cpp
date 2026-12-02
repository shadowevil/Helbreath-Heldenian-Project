#include "game_cmd_come.h"
#include "game.h"
#include "notify_sender.h"
#include "db/player_store.h"
#include <cstring>
#include "server_command.h"

bool GameCmdCome::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	if (args == nullptr || args[0] == '\0')
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.come_usage");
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
			hb::server::notify_sender::send_notice(*game, target_h, "notice.gm.come_summoned");

			hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.come_online_success",
				{{"name", game->m_client_list[target_h]->m_char_name}});
		}
		else
		{
			hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.come_summon_failed");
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

	std::memset(state.map_name, 0, sizeof(state.map_name));
	std::memcpy(state.map_name, gmMap, 10);
	state.map_x = gmX;
	state.map_y = gmY;

	insert_character_state(db, state);

	hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.come_offline_success",
		{{"name", state.character_name}});

	return true;
}
