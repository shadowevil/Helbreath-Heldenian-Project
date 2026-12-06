#include "game_cmd_gm.h"
#include "game.h"
#include "notify_sender.h"
#include <cstring>
#include "string_compat.h"
#include "entity_stream.h"
#include "online_list.h"
#include "spectate.h"


using namespace hb::shared::action;

bool GameCmdGM::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	if (args == nullptr || args[0] == '\0')
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.mode_usage");
		return true;
	}

	if (hb_stricmp(args, "on") == 0)
	{
		game->m_client_list[client_h]->m_is_gm_mode = true;
		game->m_client_list[client_h]->m_status.gm_mode = true;
		hb::server::entity_stream::send_event_to_near_client_type_a(*game, static_cast<short>(client_h), hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		hb::server::online_list::player_changed(*game, client_h, game->m_client_list[client_h]->m_is_admin_invisible);
		hb::server::online_list::viewer_changed(*game, client_h);
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.mode_enabled");
		return true;
	}
	else if (hb_stricmp(args, "off") == 0)
	{
		game->m_client_list[client_h]->m_is_gm_mode = false;
		game->m_client_list[client_h]->m_status.gm_mode = false;
		hb::server::spectate::on_privilege_changed(*game, client_h);
		hb::server::entity_stream::send_event_to_near_client_type_a(*game, static_cast<short>(client_h), hb::shared::owner_class::Player, Type::NullAction, 0, 0, 0);
		hb::server::online_list::player_changed(*game, client_h, game->m_client_list[client_h]->m_is_admin_invisible);
		hb::server::online_list::viewer_changed(*game, client_h);
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.mode_disabled");
		return true;
	}
	else
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.mode_usage");
		return true;
	}
}
