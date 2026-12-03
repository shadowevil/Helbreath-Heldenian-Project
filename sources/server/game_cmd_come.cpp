#include "game_cmd_come.h"
#include "game.h"
#include "notify_sender.h"
#include "db/player_store.h"
#include "server_command.h"
#include "unsaved_sessions.h"
#include "wire_text.h"
#include <optional>

bool GameCmdCome::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	if (args == nullptr || args[0] == '\0')
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.come_usage");
		return true;
	}

	const auto& gm_map = game->m_client_list[client_h]->m_map_name;
	const short gm_x = game->m_client_list[client_h]->m_x;
	const short gm_y = game->m_client_list[client_h]->m_y;

	int target_h = hb::server::admin::find_client_by_name(*game, args);
	if (target_h != 0 && game->m_client_list[target_h] != nullptr)
	{
		if (hb::server::admin::gm_teleport_to(*game, target_h, gm_map, gm_x, gm_y))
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

	auto* db = hb::server::db::open_player_database();
	if (db == nullptr)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.player_database_open_failed");
		return true;
	}

	const auto account_name = resolve_character_to_account(args);
	if (!account_name)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.player_not_found");
		return true;
	}

	// A parked session can still save its own coordinates when the database recovers.
	const auto saved_name = game->m_unsaved_sessions->blocks_character(args) ? std::nullopt
		: update_character_location(db, *account_name, args, hb::server::wire_text(gm_map), gm_x, gm_y);
	if (!saved_name)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.come_summon_failed");
		return true;
	}

	hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.come_offline_success",
		{{"name", *saved_name}});

	return true;
}
