#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

/// <summary>/spectate &lt;name&gt; | next | prev | leave: a GM in GM mode watches another player's game, read-only
/// (HH-0679; hb::server::spectate).</summary>
/// <tags>chat command, spectate, game master</tags>
class GameCmdSpectate : public GameChatCommand
{
public:
	const char* get_name() const override { return "spectate"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster; }
	bool execute(CGame* game, int client_h, const char* args) override;
};
