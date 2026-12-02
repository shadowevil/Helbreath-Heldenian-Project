#include "dialog_box_npc_action_query.h"
#include "game.h"
#include "client_items.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "packet_send_helpers.h"

#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "global_def.h"
#include "localization.h"
#include <string_view>
#include <string>
#include <cstdlib>
#include <utility>
#include <variant>
#include "input.h"

using namespace hb::shared::net;
using namespace hb::shared::item;
using namespace hb::client::sprite_id;

DialogBox_NpcActionQuery::DialogBox_NpcActionQuery(CGame* game)
	: IDialogBox(DialogBoxId::NpcActionQuery, game)
{
	set_default_rect(237 , 57 , 252, 87);
}

void DialogBox_NpcActionQuery::draw_highlighted_text(short sX, short sY, std::string_view text, short mouse_x, short mouse_y, short hitX1, short hitX2, short hitY1, short hitY2)
{
	if ((mouse_x > hitX1) && (mouse_x < hitX2) && (mouse_y > hitY1) && (mouse_y < hitY2)) {
		put_string(sX, sY, text, hb::client::dialog_text::role::button_hover);
	}
	else {
		put_string(sX, sY, text, hb::client::dialog_text::role::button);
	}
}

void DialogBox_NpcActionQuery::DrawMode0_NpcMenu(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	draw_kit_background(kit_frame::gold_box, sX, sY, 215, 87);   // the Game2 frame 5 box's size

	if (m_action_type == 90) {
		put_string(sX + 33 - 1, sY + 23 - 1, hb::client::tr("ui.npc_action.heldenian_staff_officer"), hb::client::dialog_text::role::value);
	}
	else {
		put_string(sX + 33 - 1, sY + 23 - 1, target_display_name(), hb::client::dialog_text::role::value);
	}

	if (m_action_type == 25) {
		draw_highlighted_text(sX + 28, sY + 55, hb::client::tr("ui.button.offer"), mouse_x, mouse_y, sX + 25, sX + 100, sY + 55, sY + 70);
	}
	else if (m_action_type == 20) {
		draw_highlighted_text(sX + 28, sY + 55, hb::client::tr("ui.button.withdraw"), mouse_x, mouse_y, sX + 25, sX + 100, sY + 55, sY + 70);
	}
	else if (m_action_type == 19) {
		draw_highlighted_text(sX + 28, sY + 55, hb::client::tr("ui.button.learn"), mouse_x, mouse_y, sX + 25, sX + 100, sY + 55, sY + 70);
	}
	else {
		draw_highlighted_text(sX + 28, sY + 55, hb::client::tr("ui.button.trade"), mouse_x, mouse_y, sX + 25, sX + 100, sY + 55, sY + 70);
	}

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::NpcTalk) == false) {
		draw_highlighted_text(sX + 125, sY + 55, hb::client::tr("ui.button.talk"), mouse_x, mouse_y, sX + 125, sX + 180, sY + 55, sY + 70);
	}
}

void DialogBox_NpcActionQuery::DrawMode1_GiveToPlayer(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	std::string txt, txt2;


	draw_kit_background(kit_frame::gold_box, sX, sY, 252, 87);   // the Game2 frame 6 box's size
	auto itemInfo = item_name_formatter::get().format(player().m_item_list[m_item_index].get());
	txt = hb::client::tr("ui.npc_action.item_to", {{"item", itemInfo.name}});
	txt2 = target_display_name();

	put_string_up(sX + 24, sY + 25, txt, hb::client::dialog_text::style(hb::client::dialog_text::role::label));
	put_string(sX + 24, sY + 40, txt2.c_str(), hb::client::dialog_text::role::label);

	draw_highlighted_text(sX + 28, sY + 55, hb::client::tr("ui.button.give"), mouse_x, mouse_y, sX + 25, sX + 100, sY + 55, sY + 70);
	draw_highlighted_text(sX + 155, sY + 55, hb::client::tr("ui.button.exchange"), mouse_x, mouse_y, sX + 155, sX + 210, sY + 55, sY + 70);
}

void DialogBox_NpcActionQuery::DrawMode2_SellToShop(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	std::string txt, txt2;


	draw_kit_background(kit_frame::gold_box, sX, sY, 215, 87);   // the Game2 frame 5 box's size
	auto itemInfo2 = item_name_formatter::get().format(player().m_item_list[m_item_index].get());

	txt = hb::client::tr("ui.npc_action.item_to", {{"item", itemInfo2.name}});
	txt2 = target_display_name();

	put_string_up(sX + 24, sY + 20, txt, hb::client::dialog_text::style(hb::client::dialog_text::role::label));
	put_string(sX + 24, sY + 35, txt2.c_str(), hb::client::dialog_text::role::label);

	draw_highlighted_text(sX + 28, sY + 55, hb::client::tr("ui.button.sell"), mouse_x, mouse_y, sX + 25, sX + 100, sY + 55, sY + 70);

	CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_item_index]->m_id_num);
	if (cfg && !cfg->is_stackable() &&
		m_owner_type == hb::shared::owner::Tom)
	{
		draw_highlighted_text(sX + 125, sY + 55, hb::client::tr("ui.button.repair"), mouse_x, mouse_y, sX + 125, sX + 180, sY + 55, sY + 70);
	}
}

void DialogBox_NpcActionQuery::DrawMode3_DepositToWarehouse(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	std::string txt, txt2;


	draw_kit_background(kit_frame::gold_box, sX, sY, 252, 87);   // the Game2 frame 6 box's size
	auto itemInfo3 = item_name_formatter::get().format(player().m_item_list[m_item_index].get());

	txt = hb::client::tr("ui.npc_action.item_to", {{"item", itemInfo3.name}});
	txt2 = target_display_name();

	put_aligned_string_up(sX, sX + 240, sY + 20, txt, hb::client::dialog_text::style(hb::client::dialog_text::role::label));
	put_aligned_string(sX, sX + 240, sY + 35, txt2.c_str(), hb::client::dialog_text::role::label);

	draw_highlighted_text(sX + 28, sY + 55, hb::client::tr("ui.button.deposit"), mouse_x, mouse_y, sX + 25, sX + 100, sY + 55, sY + 70);
}

void DialogBox_NpcActionQuery::DrawMode4_TalkToNpcOrUnicorn(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	draw_kit_background(kit_frame::gold_box, sX, sY, 215, 87);   // the Game2 frame 5 box's size

	put_string(sX + 35 - 1, sY + 25 - 1, target_display_name(), hb::client::dialog_text::role::value);

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::NpcTalk) == false) {
		draw_highlighted_text(sX + 125, sY + 55, hb::client::tr("ui.button.talk"), mouse_x, mouse_y, sX + 125, sX + 180, sY + 55, sY + 70);
	}
}

void DialogBox_NpcActionQuery::DrawMode5_ShopWithSell(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	draw_kit_background(kit_frame::gold_box, sX, sY, 252, 87);   // the Game2 frame 6 box's size

	put_string(sX + 33 - 1, sY + 23 - 1, target_display_name(), hb::client::dialog_text::role::value);

	if (m_action_type == 24) {
		// Repair All button (Blacksmith only)
		draw_highlighted_text(sX + 155, sY + 22, hb::client::tr("ui.button.repair_all"), mouse_x, mouse_y, sX + 155, sX + 210, sY + 22, sY + 37);
	}

	draw_highlighted_text(sX + 28, sY + 55, hb::client::tr("ui.button.trade"), mouse_x, mouse_y, sX + 25, sX + 100, sY + 55, sY + 70);

	draw_highlighted_text(sX + 28 + 75, sY + 55, hb::client::tr("ui.button.sell"), mouse_x, mouse_y, sX + 25 + 79, sX + 80 + 75, sY + 55, sY + 70);

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::NpcTalk) == false) {
		draw_highlighted_text(sX + 155, sY + 55, hb::client::tr("ui.button.talk"), mouse_x, mouse_y, sX + 155, sX + 210, sY + 55, sY + 70);
	}
}

void DialogBox_NpcActionQuery::DrawMode6_Gail(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	draw_kit_background(kit_frame::gold_box, sX, sY, 215, 87);   // the Game2 frame 5 box's size

	draw_highlighted_text(sX + 28, sY + 55, hb::client::tr("ui.button.trade"), mouse_x, mouse_y, sX + 25, sX + 100, sY + 55, sY + 70);

	put_string(sX + 33 - 1, sY + 23 - 1, hb::client::tr("ui.npc_action.heldenian_staff_officer"), hb::client::dialog_text::role::value);
}

bool DialogBox_NpcActionQuery::is_about_item() const
{
	return m_mode == mode::give_to_player || m_mode == mode::sell_to_shop || m_mode == mode::deposit_to_warehouse;
}

bool DialogBox_NpcActionQuery::item_slot_emptied() const
{
	return is_about_item() && !m_item.holds(player());
}

void DialogBox_NpcActionQuery::on_update()
{
	if (item_slot_emptied())
		disable_this_dialog();
}

void DialogBox_NpcActionQuery::on_draw()
{
	// on_update closes the menu; closing it here would change the order the manager is drawing in
	if (item_slot_emptied()) return;
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
	short sX = m_x;
	short sY = m_y;

	switch (m_mode) {
	case mode::npc_menu:              DrawMode0_NpcMenu(sX, sY); break;
	case mode::give_to_player:        DrawMode1_GiveToPlayer(sX, sY); break;
	case mode::sell_to_shop:          DrawMode2_SellToShop(sX, sY); break;
	case mode::deposit_to_warehouse:  DrawMode3_DepositToWarehouse(sX, sY); break;
	case mode::talk_to_npc:           DrawMode4_TalkToNpcOrUnicorn(sX, sY); break;
	case mode::shop_with_sell:        DrawMode5_ShopWithSell(sX, sY); break;
	case mode::gail:                  DrawMode6_Gail(sX, sY); break;
	}
}

bool DialogBox_NpcActionQuery::on_click()
{
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::Exchange) == true) {
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return true;
	}

	if (item_slot_emptied())
	{
		disable_this_dialog();
		return true;
	}

	switch (m_mode) {
	case mode::npc_menu:              return click_npc_menu();
	case mode::give_to_player:        return click_give_to_player();
	case mode::sell_to_shop:          return click_sell_to_shop();
	case mode::deposit_to_warehouse:  return click_deposit_to_warehouse();
	case mode::talk_to_npc:           return click_talk_to_npc();
	case mode::shop_with_sell:        return click_shop_with_sell();
	case mode::gail:                  return click_gail();
	}

	return false;
}

bool DialogBox_NpcActionQuery::mouse_on_link(int left, int right, int top, int bottom) const
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;

	return (mouse_x > sX + left) && (mouse_x < sX + right) && (mouse_y > sY + top) && (mouse_y < sY + bottom);
}

bool DialogBox_NpcActionQuery::click_npc_menu()
{
	if (mouse_on_link(25, 100, 55, 70))
	{
		open_shop();
		return true;
	}
	if ((m_game->get_dialog_box_manager().is_enabled(DialogBoxId::NpcTalk) == false) && mouse_on_link(125, 180, 55, 70))
	{
		talk_to_shop_npc();
		disable_this_dialog();
		return true;
	}

	return false;
}

bool DialogBox_NpcActionQuery::click_give_to_player()
{
	if (mouse_on_link(25, 100, 55, 70))
	{
		give_to_player(CommonType::GiveItemToChar, hb::client::tr("ui.npc_action.give_too_far"));
		return true;
	}
	if (mouse_on_link(155, 210, 55, 70))
	{
		give_to_player(CommonType::ExchangeItemToChar, hb::client::tr("ui.npc_action.exchange_too_far"));
		return true;
	}

	return false;
}

bool DialogBox_NpcActionQuery::click_sell_to_shop()
{
	if (mouse_on_link(25, 100, 55, 70))
	{
		sell_item();
		return true;
	}
	if (mouse_on_link(125, 180, 55, 70))
	{
		const CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_item_index]->m_id_num);
		if ((m_action_type == 1) && cfg)
		{
			repair_item();
			return true;
		}
	}

	return false;
}

bool DialogBox_NpcActionQuery::click_deposit_to_warehouse()
{
	if (mouse_on_link(25, 105, 55, 70))
	{
		deposit_item();
		return true;
	}

	return false;
}

bool DialogBox_NpcActionQuery::click_talk_to_npc()
{
	if ((m_game->get_dialog_box_manager().is_enabled(DialogBoxId::NpcTalk) == false) && mouse_on_link(125, 180, 55, 70))
	{
		switch (m_action_type)
		{
		case 21: talk_to(hb::client::tr("ui.npc_action.talking_to.guard")); break;
		case 32: talk_to(hb::client::tr("ui.npc_action.talking_to.unicorn")); break;
		case 67: talk_to(hb::client::tr("ui.npc_action.talking_to.mcgaffin")); break;
		case 68: talk_to(hb::client::tr("ui.npc_action.talking_to.perry")); break;
		case 69: talk_to(hb::client::tr("ui.npc_action.talking_to.devlin")); break;
		}
	}
	disable_this_dialog();
	return true;
}

bool DialogBox_NpcActionQuery::click_shop_with_sell()
{
	if (mouse_on_link(25, 100, 55, 70))
	{
		open_shop();
		return true;
	}
	if (mouse_on_link(25 + 75, 80 + 75, 55, 70))
	{
		enable_dialog_box(DialogBoxId::SellList, 0, 0, 0);
		disable_this_dialog();
		return true;
	}
	if ((m_game->get_dialog_box_manager().is_enabled(DialogBoxId::NpcTalk) == false) && mouse_on_link(155, 210, 55, 70))
	{
		talk_to_shop_npc();
		disable_this_dialog();
		return true;
	}
	if (mouse_on_link(155, 210, 22, 37))
	{
		if (m_action_type == 24)
		{
			send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::ReqRepairAll));
			disable_this_dialog();
			return true;
		}
	}

	return false;
}

bool DialogBox_NpcActionQuery::click_gail()
{
	if (mouse_on_link(25, 100, 55, 70))
	{
		enable_dialog_box(DialogBoxId::CommandHallMenu, 0, 0, 0);
		disable_this_dialog();
		return true;
	}

	return false;
}

void DialogBox_NpcActionQuery::open_shop()
{
	// The shop it opens buys from this NPC, so it needs the object id.
	m_game->get_dialog_box_manager().m_give_item.object_id = m_object_id;
	enable_dialog_box(static_cast<DialogBoxId::Type>(m_item_index), m_owner_type, 0, 0);
	disable_this_dialog();
}

void DialogBox_NpcActionQuery::talk_to(std::string_view message)
{
	auto pkt = hb::net::make_common_request<hb::net::PacketRequestTalkToNpc>(CommonType::TalkToNpc);
	pkt.npc_object_id = static_cast<uint16_t>(m_object_id);
	send_game_packet(pkt);
	add_event_list(message, 10);
}

void DialogBox_NpcActionQuery::talk_to_shop_npc()
{
	switch (m_item_index)
	{
	case 7: talk_to(hb::client::tr("ui.npc_action.talking_to.guildhall_officer")); break;
	case 11: talk_to_keeper(); break;
	case 13: talk_to(hb::client::tr("ui.npc_action.talking_to.cityhall_officer")); break;
	case 14: talk_to(hb::client::tr("ui.npc_action.talking_to.warehouse_keeper")); break;
	case 16: talk_to(hb::client::tr("ui.npc_action.talking_to.magician")); break;
	}
}

void DialogBox_NpcActionQuery::talk_to_keeper()
{
	switch (m_owner_type)
	{
	case 1: talk_to(hb::client::tr("ui.npc_action.talking_to.shop_keeper")); break;
	case 2: talk_to(hb::client::tr("ui.npc_action.talking_to.blacksmith_keeper")); break;
	}
}

void DialogBox_NpcActionQuery::send_give_item(uint16_t command)
{
	auto pkt = hb::net::make_common_request<hb::net::PacketRequestGiveItem>(command);
	pkt.item_index = static_cast<uint8_t>(m_item_index);
	pkt.amount = m_action_type;
	pkt.target_object_id = static_cast<uint16_t>(m_object_id);
	send_game_packet(pkt);
	inventory_manager::get().lock_for_reply(m_item_index);
}

void DialogBox_NpcActionQuery::give_to_player(uint16_t command, std::string_view too_far)
{
	int absX = abs(m_target_x - player().m_player_x);
	int absY = abs(m_target_y - player().m_player_y);
	if ((absX <= 4) && (absY <= 4))
	{
		send_give_item(command);
	}
	else
	{
		add_event_list(too_far, 10);
	}
	disable_this_dialog();
}

void DialogBox_NpcActionQuery::sell_item()
{
	if (player().m_item_list[m_item_index]->m_id_num == ItemId::Gold)
	{
		add_event_list(hb::client::tr("ui.npc_action.gold_sale_denied"), 10);
		disable_this_dialog();
		return;
	}
	auto pkt = hb::net::make_common_request<hb::net::PacketRequestSellQuote>(CommonType::ReqSellItem);
	pkt.item_index = static_cast<uint8_t>(m_item_index);
	pkt.amount = m_action_type;
	pkt.npc_object_id = static_cast<uint16_t>(m_object_id);
	send_game_packet(pkt);
	inventory_manager::get().lock_for_reply(m_item_index);
	disable_this_dialog();
}

void DialogBox_NpcActionQuery::repair_item()
{
	auto pkt = hb::net::make_common_request<hb::net::PacketRequestRepairQuote>(CommonType::ReqRepairItem);
	pkt.item_index = static_cast<uint8_t>(m_item_index);
	pkt.npc_object_id = static_cast<uint16_t>(m_object_id);
	send_game_packet(pkt);
	inventory_manager::get().lock_for_reply(m_item_index);
	disable_this_dialog();
}

void DialogBox_NpcActionQuery::deposit_item()
{
	int absX = abs(m_target_x - player().m_player_x);
	int absY = abs(m_target_y - player().m_player_y);
	if ((absX <= 8) && (absY <= 8))
	{
		if (inventory_manager::get().get_bank_item_count() >= m_game->m_max_bank_items)
		{
			add_event_list(hb::client::tr("ui.bank.deposit.storage_full"), 10);
		}
		else
		{
			send_give_item(CommonType::GiveItemToChar);
		}
	}
	else
	{
		add_event_list(hb::client::tr("ui.npc_action.target_too_far"), 10);
	}
	disable_this_dialog();
}

bool DialogBox_NpcActionQuery::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	m_mode = static_cast<mode>(type);
	m_item_index = static_cast<int>(v1);
	m_owner_type = v2;
	m_item.clear();
	if (is_about_item()) return m_item.take(player(), m_item_index);
	return true;
}

bool DialogBox_NpcActionQuery::on_disable()
{
	if (m_item.holds(player())) inventory_manager::get().unlock_item(m_item.slot);
	m_item.clear();
	return true;
}

std::string DialogBox_NpcActionQuery::target_display_name() const
{
	if (const auto* npc_config_id = std::get_if<short>(&m_target_name))
		return hb::client::get_npc_config_name_by_id(m_game, *npc_config_id);
	return std::get<std::string>(m_target_name);
}

void DialogBox_NpcActionQuery::enable_with_target(int mode, int64_t item_id, int owner_type,
	int action_type, int object_id,
	int target_x, int target_y,
	hb::client::npc_action_target_name target_name)
{
	disable_this_dialog(); // an open menu ends here, with its item's lock
	m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::NpcActionQuery, mode, item_id, owner_type);
	if (!is_enabled()) return;
	m_action_type = action_type;
	// The talk menus open without an object id; the NPC just clicked is the one in m_comm_object_id.
	m_object_id = (object_id != 0) ? object_id : m_game->m_comm_object_id;
	m_target_x = target_x;
	m_target_y = target_y;
	if (auto* name = std::get_if<std::string>(&target_name); name && name->size() > 31)
		name->resize(31);
	m_target_name = std::move(target_name);
}
