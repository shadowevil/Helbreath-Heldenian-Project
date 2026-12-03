#include "game_cmd_unblock.h"
#include "game.h"
#include "notify_sender.h"
#include <cstring>
#include <algorithm>
#include "string_compat.h"

/// <summary>Removes a character from the player's block list by name (first word, at most 10 characters, case-insensitive) and marks the list for saving.</summary>
/// <tags>block list, chat, social</tags>
bool GameCmdUnblock::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	if (args == nullptr || args[0] == '\0')
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.unblock.usage");
		return true;
	}

	char char_name[hb::shared::limits::CharNameLen] = {};
	size_t nameLen = std::strlen(args);
	if (nameLen > 10) nameLen = 10;
	for (size_t i = 0; i < nameLen; i++)
	{
		if (args[i] == ' ' || args[i] == '\t')
			break;
		char_name[i] = args[i];
	}

	if (char_name[0] == '\0')
		return true;

	auto& blockList = game->m_client_list[client_h]->m_blocked_accounts_list;
	auto it = std::find_if(blockList.begin(), blockList.end(),
		[&](const std::pair<std::string, std::string>& entry) {
			return hb_stricmp(entry.second.c_str(), char_name) == 0;
		});

	if (it == blockList.end())
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.unblock.not_blocked",
			{{"name", char_name}});
		return true;
	}

	game->m_client_list[client_h]->m_blocked_accounts.erase(it->first);
	blockList.erase(it);
	game->m_client_list[client_h]->m_block_list_dirty = true;

	hb::server::notify_sender::send_notice(*game, client_h, "notice.unblock.success",
		{{"name", char_name}});

	return true;
}
