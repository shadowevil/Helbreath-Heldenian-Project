#pragma once

#include "game_chat_command.h"
#include "admin_level.h"

class GameCmdGiveItem : public GameChatCommand
{
public:
	const char* get_name() const override { return "giveitem"; }
	int get_default_level() const override { return hb::shared::admin::Administrator; }
	/// <summary>Handles "/giveitem name item_id [amount]": puts the item in an online player's inventory, tells the caller and the receiver.</summary>
	/// <tags>gm command, inventory</tags>
	/// <remarks>Same amount and stacking rules as /createitem; the name is the first word, at most 10 characters.</remarks>
	bool execute(CGame* game, int client_h, const char* args) override;
};
