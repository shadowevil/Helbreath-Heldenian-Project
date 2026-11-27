#pragma once

// HH-0207 measurement: a character's outbound traffic over the last 10 s. Debug only, like the socket tally it reads (d-027).
// Two front ends share one report: the server console command "traffic" and the GM chat command "/traffic".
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

// The report's lines; ok is false when they are an error (usage, or no such character online).
struct traffic_report
{
	bool ok = false;
	std::vector<std::string> lines;
};

// Builds the report for the character named by the first word of args. With a requester, a character hidden from
// that requester (entity_stream::hidden_from) is reported as not found; the console passes none.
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

// "/traffic <charname>": the same report, sent to the requesting GM as notice lines (for the agent bridge).
class GameCmdTraffic : public GameChatCommand
{
public:
	const char* get_name() const override { return "traffic"; }
	int get_default_level() const override { return hb::shared::admin::GameMaster; }
	bool execute(CGame* game, int client_h, const char* args) override;
};
#endif
