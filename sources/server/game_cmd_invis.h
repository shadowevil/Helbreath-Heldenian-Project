#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

class CGame;
class CClient;

class GameCmdInvis : public GameChatCommand
{
public:
	const char* get_name() const override { return "invis"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster; }
	bool execute(CGame* game, int client_h, const char* args) override;
};

namespace hb::server::admin
{
	/// <summary>Whether the player's admin level reaches the /invis permission row, as the chat command gate checks it.</summary>
	/// <tags>admin invisible, permission, gm command</tags>
	[[nodiscard]] bool may_use_invis(const CGame& game, const CClient& client);

	/// <summary>Sets the player's admin invisibility and tells everyone it concerns: the viewers that may no longer see
	/// it (or may now), the /online lists, its own list, and the GMs watching it (HH-0679). The one path of /invis and
	/// of /spectate.</summary>
	/// <tags>admin invisible, entity stream, online list, spectate</tags>
	/// <remarks>The flag is set before reconcile_subject runs: that call gives a leave to every viewer that may no longer
	/// see the player and the body to every viewer that may now, and the published state refreshes the invisible and GM
	/// status for the viewers that kept it (and the owner).</remarks>
	void set_admin_invisible(CGame& game, int client_h, bool invisible);
}
