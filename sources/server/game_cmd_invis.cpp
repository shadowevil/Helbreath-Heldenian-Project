#include "game_cmd_invis.h"
#include "game.h"
#include "entity_stream.h"
#include <cstring>


using namespace hb::shared::net;

/// <summary>Toggles the GM's admin invisibility and tells the GM which state is now active.</summary>
/// <tags>gm command, invisibility, entity stream</tags>
/// <remarks>The flag is set before reconcile_subject runs: that call gives a leave to every viewer that may no longer see
/// the player and the body to every viewer that may now, and the published state refreshes the invisible and GM status
/// for the viewers that kept it (and the owner).</remarks>
bool GameCmdInvis::execute(CGame* game, int client_h, const char* args)
{
	CClient* client = game->m_client_list[client_h];
	if (client == nullptr)
		return true;

	const bool now_invisible = !client->m_is_admin_invisible;
	client->m_is_admin_invisible = now_invisible;
	const hb::server::action::entity_ref self{client_h, hb::shared::owner_class::Player};
	hb::server::entity_stream::reconcile_subject(*game, self);
	hb::server::entity_stream::publish(*game, self, {hb::shared::action::Type::NullAction});

	game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0,
		now_invisible ? "Admin invisibility enabled." : "Admin invisibility disabled.");

	return true;
}
