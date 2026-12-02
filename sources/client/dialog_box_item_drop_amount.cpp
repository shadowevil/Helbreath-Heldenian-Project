#include "dialog_box_item_drop_amount.h"
#include "game.h"
#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "global_def.h"
#include "lan_eng.h"
#include "localization.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include <format>
#include <string>
#include "text_input_manager.h"
#include "text_field_renderer.h"
#include "dialog_box_exchange.h"
#include "dialog_box_npc_action_query.h"
#include "dialog_box_sell_list.h"
#include "event_list_manager.h"
#include "input.h"
#include "packet_send_helpers.h"
#include "ui_edges.h"
#include "entity/owner_type.h"
#include <algorithm>
#include <charconv>
#include <climits>
#include <cstdlib>

using namespace hb::shared::net;

DialogBox_ItemDropAmount::DialogBox_ItemDropAmount(CGame* game)
	: IDialogBox(DialogBoxId::ItemDropExternal, game)
{
	set_default_rect(0 , 0 , 215, 87);
}

void DialogBox_ItemDropAmount::on_update()
{
	if (!m_item.holds(player())) disable_this_dialog();
}

void DialogBox_ItemDropAmount::on_draw()
{
	short sX = m_x;
	short sY = m_y;
	std::string txt;


	draw_kit_background(kit_frame::gold_box, sX, sY, 215, 87);   // the Game2 frame 5 box's size

	if (!m_item.holds(player())) return; // on_update closes it

	switch (m_mode)
	{
	case mode::input:
	{
		auto itemInfo = item_name_formatter::get().format(player().m_item_list[m_item_index].get());

		if (m_label.empty())
			txt = hb::client::tr("ui.item_drop.amount.drop_item", {{"item_name", std::format("{}", itemInfo.name.c_str())}});
		else
			txt = hb::client::tr("ui.item_drop.amount.give_item",
				{{"item_name", std::format("{}", itemInfo.name.c_str())},
				 {"recipient_name", std::format("{}", m_label)}});

		if (m_max_amount < 1000)
			put_string_up(sX + 30, sY + 20, txt, hb::client::dialog_text::style(hb::client::dialog_text::role::label));

		put_string(sX + 30, sY + 35, hb::client::tr("ui.item.transfer.quantity_prompt"), hb::client::dialog_text::role::label);

		if (m_game->get_dialog_box_manager().get_top_id() != DialogBoxId::ItemDropExternal)
			hb::shared::text::draw_text(GameFont::Default, sX + 40, sY + 57, m_game->m_amount_string.c_str(), hb::client::dialog_text::style(hb::client::dialog_text::role::value));

		txt = std::format("__________ (0 ~ {})", player().m_item_list[m_item_index]->m_instance.count);
		put_string(sX + 38, sY + 62, txt.c_str(), hb::client::dialog_text::role::label);
		break;
	}

	case mode::selected:
	{
		auto itemInfo2 = item_name_formatter::get().format(player().m_item_list[m_item_index].get());

		if (m_label.empty())
			txt = hb::client::tr("ui.item_drop.amount.drop_item", {{"item_name", std::format("{}", itemInfo2.name.c_str())}});
		else
			txt = hb::client::tr("ui.item_drop.amount.give_item",
				{{"item_name", std::format("{}", itemInfo2.name.c_str())},
				 {"recipient_name", std::format("{}", m_label)}});

		if (m_max_amount < 1000)
			put_string_up(sX + 30, sY + 20, txt, hb::client::dialog_text::style(hb::client::dialog_text::role::label));

		put_string(sX + 30, sY + 35, hb::client::tr("ui.item.transfer.quantity_prompt"), hb::client::dialog_text::role::label);
		hb::shared::text::draw_text(GameFont::Default, sX + 40, sY + 57, m_game->m_amount_string.c_str(), hb::client::dialog_text::style(hb::client::dialog_text::role::value));

		txt = std::format("__________ (0 ~ {})", player().m_item_list[m_item_index]->m_instance.count);
		put_string(sX + 38, sY + 62, txt.c_str(), hb::client::dialog_text::role::label);
		break;
	}
	}
}

bool DialogBox_ItemDropAmount::on_click()
{
	// Click handling for this dialog is done elsewhere (text input handling)
	return false;
}

bool DialogBox_ItemDropAmount::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (!is_enabled())
	{
		if (!m_item.take(player(), type)) return false;
		m_mode = mode::input;
		m_item_index = type;
		text_input_manager::get().end_input();
		m_game->m_amount_string = std::to_string(v1);
		text_input_manager::get().start_input(m_x + 40, m_y + 57, CGame::AmountStringMaxLen, m_game->m_amount_string, false, hb::client::digits_only);
	}
	else
	{
		if (m_mode == mode::input)
		{
			text_input_manager::get().end_input();
			text_input_manager::get().start_input(m_x + 40, m_y + 57, CGame::AmountStringMaxLen, m_game->m_amount_string, false, hb::client::digits_only);
		}
	}
	return true;
}

void DialogBox_ItemDropAmount::submit(bool skill_in_use)
{
	if (skill_in_use || blocked_by_dialog())
	{
		add_event_list(hb::client::tr("ui.item.transfer.transaction_pending"), 10);
		return;
	}

	int amount = 0;
	const bool item_there = m_item.holds(player()) && (player().m_hp > 0);
	if (item_there && !read_amount(player().m_item_list[m_item.slot]->m_instance.count, amount)) return;

	disable_dialog_box(DialogBoxId::ItemDropExternal);
	if (amount != 0) take_amount(amount);
}

bool DialogBox_ItemDropAmount::blocked_by_dialog() const
{
	const auto& dialogs = m_game->get_dialog_box_manager();
	const auto* npc = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
	const bool npc_about_item = npc->m_mode == DialogBox_NpcActionQuery::mode::give_to_player
		|| npc->m_mode == DialogBox_NpcActionQuery::mode::sell_to_shop;
	return (npc->is_enabled() && npc_about_item) || dialogs.is_enabled(DialogBoxId::ItemDropConfirm)
		|| dialogs.is_enabled(DialogBoxId::SellOrRepair) || dialogs.is_enabled(DialogBoxId::Manufacture);
}

bool DialogBox_ItemDropAmount::read_amount(uint64_t item_count, int& amount) const
{
	const std::string& text = m_game->m_amount_string;
	uint64_t typed = 0;
	if (std::from_chars(text.data(), text.data() + text.size(), typed).ec != std::errc{}) return false;
	amount = static_cast<int>(std::min({typed, item_count, static_cast<uint64_t>(INT_MAX)}));
	return true;
}

void DialogBox_ItemDropAmount::take_amount(int amount)
{
	if (!has_target())
	{
		drop_on_ground(amount);
		return;
	}

	const int distance_x = std::abs(m_drop_x - player().m_player_x);
	const int distance_y = std::abs(m_drop_y - player().m_player_y);
	if ((distance_x == 0) && (distance_y == 0)) add_event_list(hb::client::tr("ui.item.transfer.self_target"), 10);
	else if ((distance_x <= 8) && (distance_y <= 8)) send_to_target(amount);
	else add_event_list(hb::client::tr("ui.item.transfer.target_too_far"), 10);
}

void DialogBox_ItemDropAmount::send_to_target(int amount)
{
	namespace owner = hb::shared::owner;
	switch (m_drop_target_type)
	{
	case 1: case 2: case 3: case 4: case 5: case 6: open_npc_menu(1, m_drop_x, m_drop_y, amount); break;
	case owner::Howard:                             open_npc_menu(3, m_drop_x, m_drop_y, amount); break;
	case owner::ShopKeeper: case owner::Tom:        open_npc_menu(2, 0, 0, amount); break;
	case 1000: offer_in_exchange(amount); break;
	case 1001: put_on_sell_list(amount); break;
	case 1002: deposit_in_bank(amount); break;
	default:   send_give(m_drop_target_id, amount); break;
	}
}

void DialogBox_ItemDropAmount::drop_on_ground(int amount)
{
	auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemAmount>(CommonType::ItemDrop);
	pkt.item_index = static_cast<uint8_t>(m_item_index);
	pkt.amount = amount;
	send_game_packet(pkt);
	inventory_manager::get().lock_for_reply(m_item_index);
}

void DialogBox_ItemDropAmount::open_npc_menu(int menu_mode, int target_x, int target_y, int amount)
{
	auto* menu = get_dialog_box_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery);
	menu->enable_with_target(menu_mode, m_item_index, m_drop_target_type, amount, m_game->m_comm_object_id, target_x, target_y, m_target_name);
	short menu_x = static_cast<short>(hb::shared::input::get_mouse_x() - 117);
	short menu_y = static_cast<short>(hb::shared::input::get_mouse_y() - 50);
	hb::client::ui_edges().place_inside(menu_x, menu_y, 235, 100);
	menu->m_x = menu_x;
	menu->m_y = menu_y;
	inventory_manager::get().lock_item(m_item_index);
}

void DialogBox_ItemDropAmount::offer_in_exchange(int amount)
{
	const auto* trade = get_dialog_box_as<DialogBox_Exchange>(DialogBoxId::Exchange);
	if (!trade->is_enabled() || trade->find_empty_slot(0, 4) == -1) return;
	auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemAmount>(CommonType::set_exchange_item);
	pkt.item_index = static_cast<uint8_t>(m_item_index);
	pkt.amount = amount;
	send_game_packet(pkt);
	inventory_manager::get().lock_for_reply(m_item_index);
}

void DialogBox_ItemDropAmount::put_on_sell_list(int amount)
{
	auto* list = get_dialog_box_as<DialogBox_SellList>(DialogBoxId::SellList);
	if (!list->is_enabled()) return;
	if (list->add_item(m_item_index, amount)) inventory_manager::get().lock_item(m_item_index);
	else add_event_list(hb::client::tr("ui.item.transfer.ground_item_limit"), 10);
}

void DialogBox_ItemDropAmount::deposit_in_bank(int amount)
{
	const auto& give = m_game->get_dialog_box_manager().m_give_item;
	if (inventory_manager::get().get_bank_item_count() >= m_game->m_max_bank_items) add_event_list(hb::client::tr("ui.bank.deposit.storage_full"), 10);
	else send_give(give.object_id, amount);
}

void DialogBox_ItemDropAmount::send_give(int object_id, int amount)
{
	auto pkt = hb::net::make_common_request<hb::net::PacketRequestGiveItem>(CommonType::GiveItemToChar);
	pkt.item_index = static_cast<uint8_t>(m_item_index);
	pkt.amount = amount;
	pkt.target_object_id = static_cast<uint16_t>(object_id);
	send_game_packet(pkt);
	inventory_manager::get().lock_for_reply(m_item_index);
}

bool DialogBox_ItemDropAmount::on_disable()
{
	text_input_manager::get().end_input();
	if (m_item.holds(player())) inventory_manager::get().unlock_item(m_item.slot);
	m_item.clear();
	return true;
}
