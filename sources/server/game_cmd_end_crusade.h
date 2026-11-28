#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

// 2.20 /endcrusadetotalwar: ends a running crusade with no winner (2.20 gate was admin level >= 3)
class GameCmdEndCrusade : public GameChatCommand
{
public:
	const char* get_name() const override { return "endcrusadetotalwar"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster; }
	bool execute(CGame* game, int client_h, const char* args) override;
};
