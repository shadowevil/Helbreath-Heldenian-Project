#pragma once

#include "server_command.h"

class CmdShowChat : public ServerCommand
{
public:
	const char* get_name() const override { return "showchat"; }
	const char* GetDescription() const override { return "Print the latest chat lines from logistics.db"; }
	const char* GetHelp() const override { return "Usage: showchat [count]\n  Prints the last count chat lines (default 30, at most 500) from logistics.db chat_messages."; }
	void execute(CGame* game, const char* args) override;
};
