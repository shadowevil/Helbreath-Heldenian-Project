#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

/// <summary>The /begincrusadetotalwar command: starts a crusade now, and says so when one is already running or already ran today.</summary>
/// <tags>gm command, war</tags>
/// <remarks>2.20 command. Its 2.20 gate was admin level >= 3, deliberately lowered in 2002.</remarks>
class GameCmdBeginCrusade : public GameChatCommand
{
public:
	const char* get_name() const override { return "begincrusadetotalwar"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster; }
	bool execute(CGame* game, int client_h, const char* args) override;
};
