#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

// 2.20 /begincrusadetotalwar: starts a crusade now (2.20 gate was admin level >= 3, deliberately lowered in 2002)
class GameCmdBeginCrusade : public GameChatCommand
{
public:
	const char* get_name() const override { return "begincrusadetotalwar"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster; }
	bool execute(CGame* game, int client_h, const char* args) override;
};
