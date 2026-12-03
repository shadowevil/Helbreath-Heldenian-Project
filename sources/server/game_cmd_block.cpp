#include "game_cmd_block.h"
#include "game.h"
#include "notify_sender.h"
#include "db/player_store.h"
#include <cstring>
#include "string_compat.h"

bool GameCmdBlock::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	if (args == nullptr || args[0] == '\0')
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.block.usage");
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

	if (hb_stricmp(char_name, game->m_client_list[client_h]->m_char_name) == 0)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.block.cannot_block_self");
		return true;
	}

	char account_name[11] = {};
	if (!resolve_character_to_account(char_name, account_name, sizeof(account_name)))
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.block.character_not_found",
			{{"name", char_name}});
		return true;
	}

	if (game->m_client_list[client_h]->m_blocked_accounts.count(account_name) > 0)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.block.already_blocked",
			{{"name", char_name}});
		return true;
	}

	game->m_client_list[client_h]->m_blocked_accounts.insert(account_name);
	game->m_client_list[client_h]->m_blocked_accounts_list.push_back(
		std::make_pair(std::string(account_name), std::string(char_name)));
	game->m_client_list[client_h]->m_block_list_dirty = true;

	hb::server::notify_sender::send_notice(*game, client_h, "notice.block.success",
		{{"name", char_name}});

	return true;
}
