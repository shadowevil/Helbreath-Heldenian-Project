#pragma once

#include "claude_testing.h"

#ifdef DEF_CLAUDE_TESTING
#include "server_command.h"
#include "game_chat_command.h"
#include "admin_level.h"
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::server
{

/// <summary>The lines of a traffic report; ok is false when the lines are an error (usage, or no such character online).</summary>
struct traffic_report
{
	bool ok = false;
	std::vector<std::string> lines;
};

/// <summary>Builds a report of the outbound traffic of the character named by the first word of args, over the last 10 s.</summary>
/// <tags>measurement, socket tally, outbound</tags>
/// <remarks>HH-0207 measurement, Debug only like the socket tally it reads (d-027). The console command "traffic" and the GM chat command "/traffic" share this report. With a requester, a character hidden from that requester (entity_stream::hidden_from) is reported as not found; the console passes none.</remarks>
traffic_report build_traffic_report(const CGame& game, std::string_view args, std::optional<int> requester_h = std::nullopt);

} // namespace hb::server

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
