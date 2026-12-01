#include "game_cmd_give_item.h"
#include "game.h"
#include "forced_logout.h"
#include "item_manager.h"
#include "item.h"
#include "item/item_enums.h"
#include <cstring>
#include <cstdio>
#include "server_command.h"

using namespace hb::shared::net;
using namespace hb::server::config;
/// <summary>Reads the name, item id and optional amount and +N of a /giveitem line; false (usage sent) when they are missing.</summary>
static bool read_give_item_args(CGame* game, int client_h, const char* args, char (&name)[12], int& item_id, int& amount, int& made_plus)
{
	if (args == nullptr || args[0] == '\0')
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Usage: /giveitem <name> <item_id> [amount] [+N]");
		return false;
	}


	const char* cur = args;
	int name_len = 0;
	while (*cur != '\0' && *cur != ' ' && *cur != '\t' && name_len < 10)
	{
		name[name_len++] = *cur++;
	}
	while (*cur == ' ' || *cur == '\t') cur++;

	if (sscanf(cur, "%d %d %d", &item_id, &amount, &made_plus) < 1)
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Usage: /giveitem <name> <item_id> [amount] [+N]");
		return false;
	}
	return true;
}

/// <summary>Finds the online player by name; 0 (and the sender told) when there is none.</summary>
static int find_give_target(CGame* game, int client_h, const char* name)
{
	int target_h = hb::server::admin::find_client_by_name(*game, name);
	if (target_h == 0 || hb::server::forced_logout::is_untouchable(*game, target_h, hb::shared::owner_class::Player))
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Player not found or offline.");
		return 0;
	}
	return target_h;
}

/// <summary>Gives a stack as one item with the count, or soft-linked items in bulk; false (sender told) when it fails.</summary>
static bool give_item_to_target(CGame* game, int client_h, int target_h, int item_id, int amount, bool true_stack, int made_plus, int& created)
{
	if (true_stack)
	{
		CItem* item = new CItem();
		if (game->m_item_manager->init_item_attr(item, item_id))
		{
			item->m_instance.count = amount;
			int erase_req = 0;
			if (game->m_item_manager->add_client_item_list(target_h, item, &erase_req))
			{
				game->m_item_manager->send_item_notify_msg(target_h, Notify::ItemObtained, item, 0);
				if (erase_req == 1) delete item;
				created = amount;
			}
			else
			{
				delete item;
				game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Target's inventory is full.");
				return false;
			}
		}
		else
		{
			delete item;
			game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Failed to create item.");
			return false;
		}
	}
	else
	{
		created = game->m_item_manager->add_client_bulk_item_list(target_h, item_id, amount, made_plus);
	}
	return true;
}

bool GameCmdGiveItem::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	char name[12];
	std::memset(name, 0, sizeof(name));
	int item_id = 0, amount = 1, made_plus = 0;
	if (!read_give_item_args(game, client_h, args, name, item_id, amount, made_plus))
		return true;

	int target_h = find_give_target(game, client_h, name);
	if (target_h == 0)
		return true;

	if (item_id < 0 || item_id >= MaxItemTypes || game->m_item_config_list[item_id] == nullptr)
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Invalid item ID.");
		return true;
	}

	if (!game->m_item_config_list[item_id]->can_be_made(made_plus))
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "That item cannot be made with that +N.");
		return true;
	}

	if (amount < 1) amount = 1;
	bool is_gold = (item_id == hb::shared::item::ItemId::Gold);
	if (!is_gold && amount > 1000) amount = 1000;

	const char* item_name = game->m_item_config_list[item_id]->m_name;
	bool true_stack = game->m_item_config_list[item_id]->is_stackable() || is_gold;

	int created = 0;

	if (!give_item_to_target(game, client_h, target_h, item_id, amount, true_stack, made_plus, created))
		return true;

	char buf[128];
	std::snprintf(buf, sizeof(buf), "Gave %d x %s (ID: %d) to %s.", created, item_name, item_id, game->m_client_list[target_h]->m_char_name);
	game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, buf);

	if (created > 0)
	{
		char buf2[128];
		std::snprintf(buf2, sizeof(buf2), "You received %d x %s from a GM.", created, item_name);
		game->send_notify_msg(0, target_h, Notify::NoticeMsg, 0, 0, 0, buf2);
	}

	return true;
}
