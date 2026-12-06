#pragma once

#include "game_chat_command.h"

/// <summary>/online: opens the caller's online list, the players by side; anyone may use it.</summary>
/// <tags>chat command, online list</tags>
class GameCmdOnline : public GameChatCommand
{
public:
	const char* get_name() const override { return "online"; }
	int get_default_level() const override { return 0; }
	bool audited() const override { return false; }   // read-only, and the open list repeats it every cooldown
	bool execute(CGame* game, int client_h, const char* args) override;
};
