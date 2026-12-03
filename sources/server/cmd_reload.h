#pragma once

#include "server_command.h"

class CmdReload : public ServerCommand
{
public:
	const char* get_name() const override { return "reload"; }
	const char* GetDescription() const override { return "Reload config tables from database or JSON"; }
	const char* GetHelp() const override { return "Usage: reload <items|magic|skills|npcs|shops|config|formulas|all>\n  Reloads configuration at runtime.\n  config: reloads server.json + server.local.json ([live] keys; restart keys are logged).\n  formulas: reloads the formula files (formulas/*.json), pushes to clients; a bad file keeps the current formulas.\n  items/magic/skills/npcs: reloads from world.db, pushes to clients.\n  shops: reloads NPC shop inventories (server-side only)."; }
	void execute(CGame* game, const char* args) override;
};
