#include "game_cmd_invis.h"
#include "game.h"
#include "notify_sender.h"
#include "entity_stream.h"
#include "online_list.h"
#include "server_command.h"
#include "spectate.h"

namespace hb::server::admin
{
	bool may_use_invis(const CGame& game, const CClient& client)
	{
		const int required_level = get_command_required_level(game, "invis");
		return (required_level <= 0) || (client.m_admin_level >= required_level);
	}

	void set_admin_invisible(CGame& game, int client_h, bool invisible)
	{
		CClient* client = game.m_client_list[client_h];
		if ((client == nullptr) || (client->m_is_admin_invisible == invisible)) return;

		client->m_is_admin_invisible = invisible;
		const hb::server::action::entity_ref self{static_cast<short>(client_h), hb::shared::owner_class::Player};
		hb::server::entity_stream::reconcile_subject(game, self);
		hb::server::entity_stream::publish(game, self, {hb::shared::action::Type::NullAction});
		hb::server::online_list::player_changed(game, client_h, !invisible);
		hb::server::online_list::viewer_changed(game, client_h);
		// A GM watching this one that may not see invisible GMs moves on (HH-0679)
		hb::server::spectate::on_privilege_changed(game, client_h);
	}
}

/// <summary>Toggles the GM's admin invisibility and tells the GM which state is now active.</summary>
/// <tags>gm command, invisibility, entity stream</tags>
bool GameCmdInvis::execute(CGame* game, int client_h, const char* args)
{
	const CClient* client = game->m_client_list[client_h];
	if (client == nullptr)
		return true;

	const bool now_invisible = !client->m_is_admin_invisible;
	hb::server::admin::set_admin_invisible(*game, client_h, now_invisible);
	hb::server::notify_sender::send_notice(*game, client_h,
		now_invisible ? "notice.gm.invis_enabled" : "notice.gm.invis_disabled");

	return true;
}
