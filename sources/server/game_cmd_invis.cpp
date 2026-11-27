#include "game_cmd_invis.h"
#include "game.h"
#include "entity_stream.h"
#include <cstring>


using namespace hb::shared::net;

bool GameCmdInvis::execute(CGame* game, int client_h, const char* args)
{
	CClient* client = game->m_client_list[client_h];
	if (client == nullptr)
		return true;

	if (client->m_is_admin_invisible)
	{
		// Toggle OFF: the viewers it was hidden from hold no such entity, so it re-enters their view with its body
		client->m_is_admin_invisible = false;
		hb::server::entity_stream::reintroduce_player(*game, client_h);

		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Admin invisibility disabled.");
	}
	else
	{
		// Toggle ON: leave every viewer's view BEFORE setting the flag, or hidden_from would filter the leave out
		game->send_event_to_near_client_type_a(client_h, hb::shared::owner_class::Player, MsgType::Reject, 0, 0, 0);

		client->m_is_admin_invisible = true;

		// Higher-level admins (and the owner) get it back, flagged invisible + GM
		hb::server::entity_stream::reintroduce_player(*game, client_h);

		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Admin invisibility enabled.");
	}

	return true;
}
