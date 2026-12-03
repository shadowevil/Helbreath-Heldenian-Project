#include "game_cmd_give_item.h"
#include "game.h"
#include "notify_sender.h"
#include "wire_text.h"
#include "forced_logout.h"
#include "item_manager.h"
#include "item.h"
#include "item/item_enums.h"
#include <cstdint>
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
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.give_item.usage");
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
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.give_item.usage");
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
		hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.give_item.player_not_found");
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
				hb::server::notify_sender::send_notice(*game, client_h, "notice.gm.give_item.inventory_full");
				return false;
			}
		}
		else
		{
			delete item;
			hb::server::notify_sender::send_notice(*game, client_h, "notice.item.create_failed");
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

	const auto item_name = hb::server::notify_sender::base_item_name(static_cast<std::int16_t>(item_id));
	bool true_stack = game->m_item_config_list[item_id]->is_stackable() || is_gold;

	int created = 0;

	if (!give_item_to_target(game, client_h, target_h, item_id, amount, true_stack, made_plus, created))
		return true;

	const auto target_name = hb::server::wire_text(game->m_client_list[target_h]->m_char_name);
	hb::server::notify_sender::send_counted_notice(*game, client_h, "notice.gm.give_item.given", static_cast<std::int64_t>(created),
		{{"item", item_name}, {"item_id", static_cast<std::int64_t>(item_id)}, {"target", target_name}});

	if (created > 0)
	{
		hb::server::notify_sender::send_counted_notice(*game, target_h, "notice.gm.give_item.received", static_cast<std::int64_t>(created),
			{{"item", item_name}});
	}

	return true;
}
