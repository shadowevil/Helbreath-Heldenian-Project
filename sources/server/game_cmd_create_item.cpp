#include "game_cmd_create_item.h"
#include "game.h"
#include "notify_sender.h"
#include "wire_text.h"
#include "item_manager.h"
#include "item.h"
#include "item/item_enums.h"
#include <cstdint>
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
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.create_item.usage");
		return true;
	}

	if (item_id < 0 || item_id >= MaxItemTypes || game->m_item_config_list[item_id] == nullptr)
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.item.invalid_id");
		return true;
	}

	if (!game->m_item_config_list[item_id]->can_be_made(made_plus))
	{
		hb::server::notify_sender::send_notice(*game, client_h, "notice.item.unsupported_plus");
		return true;
	}

	if (amount < 1) amount = 1;
	bool is_gold = (item_id == hb::shared::item::ItemId::Gold);
	if (!is_gold && amount > 1000) amount = 1000;

	const auto item_name = hb::server::wire_text(game->m_item_config_list[item_id]->m_name);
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
				hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.create_item.inventory_full");
				return true;
			}
		}
		else
		{
			delete item;
			hb::server::notify_sender::send_notice(*game, client_h, "notice.item.create_failed");
			return true;
		}
	}
	else
	{
		created = game->m_item_manager->add_client_bulk_item_list(client_h, item_id, amount, made_plus);
	}

	hb::server::notify_sender::send_counted_notice(*game, client_h, "notice.gm.create_item.created", static_cast<std::int64_t>(created),
		{{"item", item_name}, {"item_id", static_cast<std::int64_t>(item_id)}});

	return true;
}
