#include "game_cmd_end_crusade.h"
#include "game.h"
#include "war_manager.h"

using namespace hb::shared::net;

bool GameCmdEndCrusade::execute(CGame* game, int client_h, const char* args)
{
	CClient* client = game->m_client_list[client_h];
	if (client == nullptr)
		return true;

	if (!game->m_is_crusade_mode)
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "No crusade is in progress.");
		return true;
	}

	// winner side 0 = no winner, as 2.20 passes
	game->m_war_manager->manual_end_crusade_mode(0);

	game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Crusade ended.");
	return true;
}
