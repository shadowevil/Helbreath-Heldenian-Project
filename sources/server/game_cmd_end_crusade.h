#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

/// <summary>The /endcrusadetotalwar command: ends a running crusade with no winner.</summary>
/// <tags>gm command, war</tags>
/// <remarks>2.20 command. Its 2.20 gate was admin level >= 3.</remarks>
class GameCmdEndCrusade : public GameChatCommand
{
public:
	const char* get_name() const override { return "endcrusadetotalwar"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster; }
	bool execute(CGame* game, int client_h, const char* args) override;
};
