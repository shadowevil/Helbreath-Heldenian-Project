#include "cmd_give_item.h"
#include "server_console.h"
#include "game.h"
#include "forced_logout.h"
#include "item_manager.h"
#include "item.h"
#include "item/item_enums.h"
#include <cstring>
#include <cstdlib>
#include "log.h"
#include "server_log_channels.h"
#include "string_compat.h"
using namespace hb::server::config;

/// <summary>Reads the player name, item id, amount and optional +N of a giveitem line; false (usage printed) when one is missing.</summary>
static bool parse_give_item_args(const char* args, char (&player_name)[32], int& item_id, int& amount, int& made_plus)
{
	if (args == nullptr || args[0] == '\0')
	{
		hb::console::error("Usage: giveitem <playername> <item_id> <amount> [+N]");
		return false;
	}
	const char* p = args;
	int i = 0;
	while (*p != '\0' && *p != ' ' && *p != '\t' && i < (int)(sizeof(player_name) - 1))
	{
		player_name[i++] = *p++;
	}
	player_name[i] = '\0';

	while (*p == ' ' || *p == '\t')
		p++;

	if (*p == '\0')
	{
		hb::console::error("Usage: giveitem <playername> <item_id> <amount> [+N]");
		return false;
	}

	item_id = std::atoi(p);
	while (*p != '\0' && *p != ' ' && *p != '\t')
		p++;

	while (*p == ' ' || *p == '\t')
		p++;

	if (*p == '\0')
	{
		hb::console::error("Usage: giveitem <playername> <item_id> <amount> [+N]");
		return false;
	}

	amount = std::atoi(p);
	while (*p != '\0' && *p != ' ' && *p != '\t')
		p++;
	made_plus = std::atoi(p); // skips the spaces; none is 0
	return true;
}

/// <summary>Returns the client index of the online player with that character name, or 0.</summary>
static int find_client_by_char_name(CGame* game, const char* player_name)
{
	int client_h = 0;
	for(int j = 1; j < MaxClients; j++)
	{
		if (game->m_client_list[j] != nullptr &&
			hb_stricmp(game->m_client_list[j]->m_char_name, player_name) == 0)
		{
			client_h = j;
			break;
		}
	}
	return client_h;
}

/// <summary>Gives a stack as one item with the count, or soft-linked items in bulk; false (printed) when it fails.</summary>
static bool give_item_to_player(CGame* game, int client_h, int item_id, int amount, bool true_stack, int made_plus, int& created)
{
	if (true_stack)
	{
		// True stacks: single item with count = amount (arrows, materials, gold)
		CItem* item = new CItem;
		if (game->m_item_manager->init_item_attr(item, item_id) == false)
		{
			delete item;
			hb::console::error("Failed to initialize item ID: {}.", item_id);
			return false;
		}
		item->m_instance.count = amount;

		if (game->m_item_manager->add_item(client_h, item, 0) == false)
		{
			hb::console::error("Failed to give item: player inventory full.");
			return false;
		}
		created = amount;
	}
	else
	{
		// Soft-linked items: individual items, one bulk notification
		created = game->m_item_manager->add_client_bulk_item_list(client_h, item_id, amount, made_plus);
	}
	return true;
}

void CmdGiveItem::execute(CGame* game, const char* args)
{
	char player_name[32];
	std::memset(player_name, 0, sizeof(player_name));
	int item_id = 0;
	int amount = 0;
	int made_plus = 0;
	if (!parse_give_item_args(args, player_name, item_id, amount, made_plus))
		return;


	int client_h = find_client_by_char_name(game, player_name);

	if (client_h == 0 || hb::server::forced_logout::is_untouchable(*game, client_h, hb::shared::owner_class::Player))
	{
		hb::console::error("Player '{}' not found.", player_name);
		return;
	}

	if (item_id < 0 || item_id >= MaxItemTypes || game->m_item_config_list[item_id] == nullptr)
	{
		hb::console::error("Invalid item ID: {}.", item_id);
		return;
	}

	if (!game->m_item_config_list[item_id]->can_be_made(made_plus))
	{
		hb::console::error("Item {} cannot be made with +{}.", item_id, made_plus);
		return;
	}

	if (amount < 1) amount = 1;
	bool is_gold = (item_id == hb::shared::item::ItemId::Gold);
	if (!is_gold && amount > 1000) amount = 1000;

	const char* item_name = game->m_item_config_list[item_id]->m_name;
	bool true_stack = game->m_item_config_list[item_id]->is_stackable() || is_gold;

	int created = 0;

	if (!give_item_to_player(game, client_h, item_id, amount, true_stack, made_plus, created))
		return;

	hb::console::success("Gave {}x {} +{} (ID: {}) to {}.", created, item_name, made_plus, item_id, player_name);
	hb::logger::log<hb::log_channel::commands>("giveitem: {}x {} +{} (ID: {}) to {}", created, item_name, made_plus, item_id, player_name);
}
