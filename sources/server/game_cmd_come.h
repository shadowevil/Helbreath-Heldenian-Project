#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

class GameCmdCome : public GameChatCommand
{
public:
	const char* get_name() const override { return "come"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster + 1; }
	/// <summary>Handles "/come playername": teleports an online player to the caller; for an offline player, rewrites the saved position to the caller's location.</summary>
	/// <tags>gm command, summon, teleport</tags>
	/// <remarks>An offline player's new position takes effect at the next login.</remarks>
	bool execute(CGame* game, int client_h, const char* args) override;
};
