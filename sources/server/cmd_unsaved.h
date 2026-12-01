#pragma once

#include "server_command.h"

/// <summary>Lists the accounts whose last save failed, accepts their stored rows, and clears the unknown slots of the block file (HH-0505).</summary>
/// <tags>console, failed save, blocked account</tags>
class CmdUnsaved : public ServerCommand
{
public:
	const char* get_name() const override { return "unsaved"; }
	const char* GetDescription() const override { return "Accounts blocked because their last save failed"; }
	const char* GetHelp() const override
	{
		return "Usage: unsaved\n"
			"         Lists each blocked account with what was not saved and what is stored.\n"
			"       unsaved accept <account> confirm\n"
			"         Drops the unsaved data of the account and lets it enter with its stored rows.\n"
			"         The account is the part before the time in the list, escapes such as \\x20 as they stand.\n"
			"       unsaved accept all confirm\n"
			"         The same for every listed account that has no data in memory; not while the database is down.\n"
			"       unsaved discard-bad confirm\n"
			"         Clears the unknown slots of the block file and opens entry.";
	}
	void execute(CGame* game, const char* args) override;
};
