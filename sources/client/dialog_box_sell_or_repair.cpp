#include "dialog_box_sell_or_repair.h"
#include "game.h"
#include "client_items.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "item_sprite_metadata.h"
#include "global_def.h"
#include "sprite_id.h"
#include "lan_eng.h"
#include "localization.h"
#include "net_messages.h"
#include "packet_send_helpers.h"

#include <format>
#include <string>
#include "input.h"

using namespace hb::shared::net;
using namespace hb::client::sprite_id;
using hb::shared::item::EquipPos;
using hb::shared::item::to_int;
DialogBox_SellOrRepair::DialogBox_SellOrRepair(CGame* game)
	: IDialogBox(DialogBoxId::SellOrRepair, game)
{
	set_default_rect(497 , 57 , 258, 339);
}

void DialogBox_SellOrRepair::on_update()
{
	// An answered confirm (sold, repaired or refused) has nothing more to show
	const bool pending = m_mode == mode::sell_pending || m_mode == mode::repair_pending;
	if (!m_item.holds(player()) || (pending && !inventory_manager::get().is_awaiting_reply(m_item.slot))) disable_this_dialog();
}

void DialogBox_SellOrRepair::on_draw()
{
	if (!m_item.holds(player())) return; // on_update closes it
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
	short sX, sY;
	uint32_t time = m_game->m_cur_time;
	std::string txt;
	// A long name's first row goes above, clear of the item's picture
	const auto put_name = [&](const std::string& name, bool is_special) {
		put_aligned_string_up(sX + 25, sX + 240, sY + 60, name, is_special
			? hb::shared::text::TextStyle::with_drop_shadow(GameColors::UIItemName_Special)
			: hb::client::dialog_text::style(hb::client::dialog_text::role::label));
	};

	int item_id;
	uint8_t item_color;

	sX = m_x;
	sY = m_y;

	switch (m_mode) {
	case mode::sell:
	{
		draw_tall_frame(tall_frame::rivet, sX, sY, 11);   // "Item for Sale"

		item_id = m_item_index;

		item_color = player().m_item_list[item_id]->m_instance.item_color;
		{
			CItem* sell_cfg = hb::client::get_item_config(m_game, player().m_item_list[item_id]->m_id_num);
			auto sell_draw = hb::client::get_item_draw(m_game, sell_cfg, item_atlas::pack);
			sell_draw.sprite->draw(sX + 62 + 15, sY + 84 + 30, sell_draw.frame, m_game->m_color_palette.tint(item_color));
		}

		auto itemInfo = item_name_formatter::get().format(player().m_item_list[item_id].get());
		put_name(itemInfo.name, itemInfo.is_special);
		for (const tooltip_effect& effect : itemInfo.effects) add_hint_line(effect.label + effect.value);

		txt = hb::client::tr("ui.shop.confirm.durability", {{"current_durability", std::format("{}", m_sell_price)}});
		put_string(sX + 95 + 15, sY + 53 + 60, txt.c_str(), hb::client::dialog_text::role::label);
		txt = hb::client::tr("ui.shop.confirm.sale_value", {{"gold", std::format("{}", m_secondary_price)}});
		put_string(sX + 95 + 15, sY + 53 + 75, txt.c_str(), hb::client::dialog_text::role::label);
		put_string(sX + 55, sY + 190, hb::client::tr("ui.sell_or_repair.sell.confirm"), hb::client::dialog_text::role::label);

		if (mouse_in(btn_confirm))
			draw_text_button(sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 39);
		else draw_text_button(sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 38);

		if (mouse_in(btn_cancel))
			draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 17);
		else draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 16);
		break;
	}

	case mode::repair:
	{
		draw_tall_frame(tall_frame::rivet, sX, sY, 10);   // "Repair Item"
		item_id = m_item_index;
		item_color = player().m_item_list[item_id]->m_instance.item_color;
		{
			CItem* rep_cfg = hb::client::get_item_config(m_game, player().m_item_list[item_id]->m_id_num);
			auto rep_draw = hb::client::get_item_draw(m_game, rep_cfg, item_atlas::pack);
			rep_draw.sprite->draw(sX + 62 + 15, sY + 84 + 30, rep_draw.frame, m_game->m_color_palette.tint(item_color));
		}
		auto itemInfo2 = item_name_formatter::get().format(player().m_item_list[item_id].get());
		put_name(itemInfo2.name, itemInfo2.is_special);
		for (const tooltip_effect& effect : itemInfo2.effects) add_hint_line(effect.label + effect.value);
		txt = hb::client::tr("ui.shop.confirm.durability", {{"current_durability", std::format("{}", m_sell_price)}});
		put_string(sX + 95 + 15, sY + 53 + 60, txt.c_str(), hb::client::dialog_text::role::label);
		txt = hb::client::tr("ui.shop.confirm.repair_cost", {{"gold", std::format("{}", m_secondary_price)}});
		put_string(sX + 95 + 15, sY + 53 + 75, txt.c_str(), hb::client::dialog_text::role::label);
		put_string(sX + 55, sY + 190, hb::client::tr("ui.sell_or_repair.repair.confirm"), hb::client::dialog_text::role::label);

		if (mouse_in(btn_confirm))
			draw_text_button(sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 43);
		else draw_text_button(sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 42);

		if (mouse_in(btn_cancel))
			draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 17);
		else draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 16);
		break;
	}

	case mode::sell_pending:
		draw_tall_frame(tall_frame::rivet, sX, sY, 11);   // "Item for Sale"

		put_string(sX + 55, sY + 100, hb::client::tr("ui.sell_or_repair.sell.processing"), hb::client::dialog_text::role::label);
		put_string(sX + 55, sY + 120, hb::client::tr("ui.sell_or_repair.transaction_pending.line_1"), hb::client::dialog_text::role::label);
		put_string(sX + 55, sY + 135, hb::client::tr("ui.sell_or_repair.transaction_pending.line_2"), hb::client::dialog_text::role::label);
		break;

	case mode::repair_pending:
		draw_tall_frame(tall_frame::rivet, sX, sY, 10);   // "Repair Item"

		put_string(sX + 55, sY + 100, hb::client::tr("ui.sell_or_repair.repair.processing"), hb::client::dialog_text::role::label);
		put_string(sX + 55, sY + 120, hb::client::tr("ui.sell_or_repair.transaction_pending.line_1"), hb::client::dialog_text::role::label);
		put_string(sX + 55, sY + 135, hb::client::tr("ui.sell_or_repair.transaction_pending.line_2"), hb::client::dialog_text::role::label);
		break;
	}
}

bool DialogBox_SellOrRepair::on_click()
{
	if (!m_item.holds(player()))
	{
		disable_this_dialog();
		return true;
	}

	switch (m_mode) {
	case mode::sell:
	{
		if (mouse_in(btn_confirm)) {
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemAmount>(CommonType::ReqSellItemConfirm);
			pkt.item_index = static_cast<uint8_t>(m_item_index);
			pkt.amount = m_item_count;
			m_game->send_game_packet(pkt);
			inventory_manager::get().lock_for_reply(m_item_index);
			m_mode = mode::sell_pending;
			return true;
		}
		if (mouse_in(btn_cancel)) {
			m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::SellOrRepair);
			return true;
		}
		break;
	}

	case mode::repair:
	{
		if (mouse_in(btn_confirm)) {
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemIndex>(CommonType::ReqRepairItemConfirm);
			pkt.item_index = static_cast<uint8_t>(m_item_index);
			m_game->send_game_packet(pkt);
			inventory_manager::get().lock_for_reply(m_item_index);
			m_mode = mode::repair_pending;
			return true;
		}
		if (mouse_in(btn_cancel)) {
			m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::SellOrRepair);
			return true;
		}
		break;
	}
	}

	return false;
}

bool DialogBox_SellOrRepair::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	if (!m_item.take(player(), static_cast<int>(v1))) return false;
	m_mode = static_cast<mode>(type);
	m_item_index = static_cast<int>(v1);
	m_sell_price = v2;
	inventory_manager::get().lock_item(m_item.slot);
	if (type == 2)
	{
		auto* saleDlg = get_dialog_box(DialogBoxId::SaleMenu);
		if (saleDlg) { m_x = saleDlg->m_x; m_y = saleDlg->m_y; }
	}
	return true;
}

bool DialogBox_SellOrRepair::on_disable()
{
	const int slot = m_item.holds(player()) ? m_item.slot : -1;
	m_item.clear();
	m_item_index = -1; // no longer held by this dialog
	inventory_manager::get().unlock_unless_held(slot);
	return true;
}
