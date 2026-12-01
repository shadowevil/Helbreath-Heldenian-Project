#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

/// <summary>The /event command: "/event name parameters" starts or ends a world event (crusade, heldenian); anything else prints the usage.</summary>
/// <tags>gm command, war, crusade, heldenian, event</tags>
/// <remarks>One command for every event (d-124). A new event is a function and a row in game_cmd_event.cpp's table.</remarks>
class GameCmdEvent : public GameChatCommand
{
public:
	const char* get_name() const override { return "event"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster; }
	bool execute(CGame* game, int client_h, const char* args) override;
};
