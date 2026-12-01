#include "game_cmd_create_item.h"
#include "game.h"
#include "item_manager.h"
#include "item.h"
#include "item/item_enums.h"
#include <cstring>
#include <cstdio>

using namespace hb::shared::net;
using namespace hb::server::config;
bool GameCmdCreateItem::execute(CGame* game, int client_h, const char* args)
{
	if (game->m_client_list[client_h] == nullptr)
		return true;

	int item_id = 0, amount = 1, made_plus = 0;
	if (args == nullptr || args[0] == '\0' || sscanf(args, "%d %d %d", &item_id, &amount, &made_plus) < 1)
	{
		game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Usage: /createitem <item_id> [amount] [+N]");
		return true;
	}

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

	if (true_stack)
	{
		CItem* item = new CItem();
		if (game->m_item_manager->init_item_attr(item, item_id))
		{
			item->m_instance.count = amount;
			int erase_req = 0;
			if (game->m_item_manager->add_client_item_list(client_h, item, &erase_req))
			{
				game->m_item_manager->send_item_notify_msg(client_h, Notify::ItemObtained, item, 0);
				if (erase_req == 1) delete item;
				created = amount;
			}
			else
			{
				delete item;
				game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Inventory full.");
				return true;
			}
		}
		else
		{
			delete item;
			game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, "Failed to create item.");
			return true;
		}
	}
	else
	{
		created = game->m_item_manager->add_client_bulk_item_list(client_h, item_id, amount, made_plus);
	}

	char buf[128];
	std::snprintf(buf, sizeof(buf), "Created %d x %s (ID: %d).", created, item_name, item_id);
	game->send_notify_msg(0, client_h, Notify::NoticeMsg, 0, 0, 0, buf);

	return true;
}
