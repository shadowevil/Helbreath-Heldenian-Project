#include "game_cmd_save_all.h"
#include "game.h"
#include "log.h"
#include "server_log_channels.h"
#include <format>
#include <string>
#include "player_persistence.h"

using namespace hb::shared::net;

bool GameCmdSaveAll::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	const hb::server::player_persistence::save_counts counts = hb::server::player_persistence::save_all_players(*game);

	std::string text = std::format("Saved {} player(s), {} failed.", counts.saved, counts.failed);
	game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, text.data());

	hb::logger::log<hb::log_channel::commands>("saveall (in-game): {} saved {} player(s), {} failed",
		game->m_client_list[client_h]->m_char_name, counts.saved, counts.failed);

	return true;
}
