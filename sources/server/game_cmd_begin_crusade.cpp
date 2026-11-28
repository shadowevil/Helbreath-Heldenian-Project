#include "game_cmd_begin_crusade.h"
#include "game.h"
#include "war_manager.h"
#include "log.h"
#include "server_log_channels.h"

using namespace hb::shared::net;

bool GameCmdBeginCrusade::execute(CGame* game, int client_h, const char* args)
{
	CClient* client = game->m_client_list[client_h];
	if (client == nullptr)
		return true;

	if (game->m_is_crusade_mode)
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "A crusade is already in progress.");
		return true;
	}

	game->m_war_manager->global_start_crusade_mode();

	// global_start_crusade_mode returns without starting when a crusade already ran on this day of the week (2.20 guard)
	if (!game->m_is_crusade_mode)
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Crusade not started: one already ran today.");
		hb::logger::log<hb::log_channel::commands>("GM Order({}): begincrusadetotalwar refused, a crusade already ran today", client->m_char_name);
		return true;
	}

	game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Crusade started.");
	return true;
}
