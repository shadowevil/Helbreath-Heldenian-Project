#pragma once

#include "game_chat_command.h"

class GameCmdBlock : public GameChatCommand
{
public:
	const char* get_name() const override { return "block"; }
	/// <summary>Handles "/block CharName": adds the character's account to the caller's block list; refuses yourself, an unknown character and one already blocked.</summary>
	/// <tags>block list, chat, whisper</tags>
	/// <remarks>The name is the first word, at most 10 characters; the block is kept per account, not per character.</remarks>
	bool execute(CGame* game, int client_h, const char* args) override;
};
