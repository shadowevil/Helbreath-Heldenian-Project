#pragma once

// HH-0207 measurement: a character's outbound traffic over the last 10 s. Debug only, like the socket tally it reads (d-027).
#include "claude_testing.h"

#ifdef DEF_CLAUDE_TESTING
#include "server_command.h"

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
#endif
