#include "game_cmd_invis.h"
#include "game.h"
#include "notify_sender.h"
#include "entity_stream.h"
#include "online_list.h"
#include "spectate.h"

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
	hb::server::online_list::player_changed(*game, client_h, !now_invisible);
	hb::server::online_list::viewer_changed(*game, client_h);
	// A GM watching this one that may not see invisible GMs moves on (HH-0679)
	hb::server::spectate::on_privilege_changed(*game, client_h);

	hb::server::notify_sender::send_notice(*game, client_h,
		now_invisible ? "notice.gm.invis_enabled" : "notice.gm.invis_disabled");

	return true;
}
