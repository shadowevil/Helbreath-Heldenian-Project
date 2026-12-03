#pragma once

#include "claude_testing.h"

#ifdef DEF_CLAUDE_TESTING
#include "server_command.h"
#include "game_chat_command.h"
#include "admin_level.h"

class CmdTraffic : public ServerCommand
{
public:
	const char* get_name() const override { return "traffic"; }
	const char* GetDescription() const override { return "Print a character's outbound traffic per second over the last 10 s (Debug)"; }
	const char* GetHelp() const override
	{
		return "Usage: traffic <charname>\n"
			"  Per message id: messages/s and framed bytes/s, then frames/s, writes/s and written bytes/s\n"
			"  of the character's socket over the last 10 complete seconds (fewer on a younger connection).";
	}
	void execute(CGame* game, const char* args) override;
};

/// <summary>The GM chat command "/traffic charname": sends the same report to the requesting GM as notice lines, for the agent bridge.</summary>
class GameCmdTraffic : public GameChatCommand
{
public:
	const char* get_name() const override { return "traffic"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster; }
	bool execute(CGame* game, int client_h, const char* args) override;
};
#endif
