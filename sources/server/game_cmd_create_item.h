#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

class GameCmdCreateItem : public GameChatCommand
{
public:
	const char* get_name() const override { return "createitem"; }
	int get_default_level() const override { return hb::shared::admin::Administrator; }
	/// <summary>Handles "/createitem item_id [amount]": puts the item in the caller's inventory and reports what was created.</summary>
	/// <tags>gm command, inventory</tags>
	/// <remarks>Amount is limited to 1000, except gold. Stackable items and gold become one stack with count = amount; any other item is created one by one with a single bulk notification.</remarks>
	bool execute(CGame* game, int client_h, const char* args) override;
};
