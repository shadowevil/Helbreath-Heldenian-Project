#include "dialog_box_bank.h"
#include "cursor_target.h"
#include "dialog_box_item_drop_amount.h"
#include "dialog_box_npc_action_query.h"
#include "game.h"
#include "client_items.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "item_sprite_metadata.h"
#include "input.h"
#include "localization.h"
#include "text_input_manager.h"
#include "packet/shared_packets.h"
#include "packet_send_helpers.h"
#include "audio_manager.h"
#include "balance_constants.h"
#include "ui_edges.h"
#include <algorithm>
#include <string>


using namespace hb::shared::net;
using namespace hb::shared::item;
using namespace hb::client::sprite_id;

DialogBox_Bank::DialogBox_Bank(CGame* game)
	: IDialogBox(DialogBoxId::Bank, game)
{
	set_default_rect(60 , 50 , 258, 339);
	m_item_count = 13; // Number of visible item lines in scrollable list
}

void DialogBox_Bank::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short z = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
	char lb = hb::shared::input::is_mouse_button_down(hb::shared::input::MouseButton::Left) ? 1 : 0;
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
	short sX = m_x;
	short sY = m_y;
	short size_x = m_size_x - 5;

	draw_tall_frame(tall_frame::rivet, sX, sY, 21, tall_panel::scrollbar);

	switch (m_mode) {
	case mode::waiting:
		put_string(sX + 30 + 15, sY + 70, hb::client::tr("ui.bank.withdraw.pending"), hb::client::dialog_text::role::value);
		put_left_wrapped_string(sX + 30 + 15, sY + 85, hb::client::tr("ui.bank.withdraw.wait"), hb::client::dialog_text::role::value);
		break;

	case mode::list:
		draw_item_list(sX, sY, size_x);
		break;
	}
}

void DialogBox_Bank::draw_item_list(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	bool flag = false;
	int loc = 45;


	for (int i = 0; i < m_item_count; i++) {
		int itemIndex = i + m_scroll_offset;
		if ((itemIndex < hb::shared::limits::MaxBankItems) && (player().m_bank_list[itemIndex] != 0)) {
			auto itemInfo = item_name_formatter::get().format(player().m_bank_list[itemIndex].get());

			if ((mouse_x > sX + 30) && (mouse_x < sX + 210) && (mouse_y >= sY + 110 + i * 15) && (mouse_y <= sY + 124 + i * 15)) {
				flag = true;
				put_aligned_string(sX, sX + size_x, sY + 110 + i * 15, itemInfo.name.c_str(), hb::client::dialog_text::role::value);
				draw_item_details(sX, sY, size_x, itemIndex, loc);
			}
			else {
				if (itemInfo.is_special)
					put_aligned_string(sX, sX + size_x, sY + 110 + i * 15, itemInfo.name.c_str(), hb::shared::text::TextStyle::with_drop_shadow(GameColors::UIItemName_Special));
				else
					put_aligned_string(sX, sX + size_x, sY + 110 + i * 15, itemInfo.name.c_str(), hb::client::dialog_text::role::value);
			}
		}
	}

	int total_lines = 0;
	for (int i = 0; i < hb::shared::limits::MaxBankItems; i++)
		if (player().m_bank_list[i] != 0) total_lines++;

	draw_scrollbar(sX, sY, total_lines);

	if (!flag) {
		put_aligned_string(sX, sX + size_x, sY + 45, hb::client::tr("ui.bank.instructions.deposit"));
		put_aligned_string(sX, sX + size_x, sY + 60, hb::client::tr("ui.bank.instructions.withdraw"));
		put_aligned_string(sX, sX + size_x, sY + 75, hb::client::tr("ui.bank.instructions.withdraw_list"));
	}
}

void DialogBox_Bank::draw_item_details(short sX, short sY, short size_x, int item_index, int loc)
{

	CItem* item = player().m_bank_list[item_index].get();
	CItem* cfg = hb::client::get_item_config(m_game, item->m_id_num);
	auto itemInfo2 = item_name_formatter::get().format(item);

	if (itemInfo2.is_special)
		put_aligned_string(sX + 70, sX + size_x, sY + loc, itemInfo2.name.c_str(), hb::shared::text::TextStyle::with_drop_shadow(GameColors::UIItemName_Special));
	else
		put_aligned_string(sX + 70, sX + size_x, sY + loc, itemInfo2.name.c_str(), hb::client::dialog_text::role::value);

	auto effect = itemInfo2.effect_text();
	auto extra = itemInfo2.extra_text();
	// The detail rows have no room to wrap above the list: when one is shortened, the hint has them all
	if (!shows_whole_line(sX + 70, sX + size_x, itemInfo2.name) || !shows_whole_line(sX + 70, sX + size_x, effect)
		|| !shows_whole_line(sX + 70, sX + size_x, extra)) {
		add_hint_line(itemInfo2.name);
		if (!effect.empty())
			add_hint_line(effect);
		if (!extra.empty())
			add_hint_line(extra);
	}
	if (!effect.empty()) {
		loc += 15;
		put_aligned_string(sX + 70, sX + size_x, sY + loc, effect.c_str(), hb::client::dialog_text::role::disabled);
	}
	if (!extra.empty()) {
		loc += 15;
		put_aligned_string(sX + 70, sX + size_x, sY + loc, extra.c_str(), hb::client::dialog_text::role::disabled);
	}

	if (cfg == nullptr) return;

	const hb::shared::item::item_numbers numbers = cfg->numbers(item->m_instance.made_plus());
	if (numbers.level != 0) {
		loc += 15;
		const auto level_label = hb::client::tr("ui.item.requirements.level", {{"level", std::to_string(numbers.level)}});
		put_aligned_string(sX + 70, sX + size_x, sY + loc, level_label, hb::client::dialog_text::role::disabled);
	}

	// Weight for equipment (use cfg base weight, apply light attribute from item)
	int bank_light = item->get_light_percent();
	int eff_weight = (bank_light > 0) ? numbers.weight * (100 - bank_light) / 100 : numbers.weight;
	int wups = hb::shared::balance::weight_units_per_stone;
	if ((cfg->get_equip_pos() != EquipPos::None) &&
		(eff_weight >= hb::shared::balance::equip_str_threshold)) {
		loc += 15;
		int _wWeight = 0;
		if (eff_weight % wups) _wWeight = 1;
		const auto strength_label = hb::client::tr("ui.item.requirements.strength",
			{{"strength", std::to_string(eff_weight / wups + _wWeight)}});
		put_aligned_string(sX + 70, sX + size_x, sY + loc, strength_label, hb::client::dialog_text::role::disabled);
	}

	auto bank_draw = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
	bank_draw.sprite->draw(sX + 60, sY + 68, bank_draw.frame, m_game->m_color_palette.tint(item->m_instance.item_color));
}

void DialogBox_Bank::draw_scrollbar(short sX, short sY, int total_lines)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short z = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
	char lb = hb::shared::input::is_mouse_button_down(hb::shared::input::MouseButton::Left) ? 1 : 0;
	double d1, d2, d3;

	if (total_lines > m_item_count) {
		d1 = static_cast<double>(m_scroll_offset);
		d2 = static_cast<double>(total_lines - m_item_count);
		draw_tall_scrollbar(sX, sY, static_cast<float>(d1 / d2));
	}

	if (lb != 0 && (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::Bank) && total_lines > m_item_count) {
		if ((mouse_x >= sX + 230) && (mouse_x <= sX + 260) && (mouse_y >= sY + 40) && (mouse_y <= sY + 320)) {
			d1 = static_cast<double>(mouse_y - (sY + 35));
			d2 = static_cast<double>(total_lines - m_item_count);
			d3 = (d1 * d2) / 274.0f;
			m_scroll_offset = static_cast<int>(d3 + 0.5);
		}
		else if ((mouse_x >= sX + 230) && (mouse_x <= sX + 260) && (mouse_y > sY + 10) && (mouse_y < sY + 40)) {
			m_scroll_offset = 0;
		}
	}
	else {
		m_is_scroll_selected = false;
	}

	if (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::Bank && z != 0) {
		if (total_lines > 50)
			m_scroll_offset = m_scroll_offset - z / 30;
		else {
			if (z > 0) m_scroll_offset--;
			if (z < 0) m_scroll_offset++;
		}
	}

	if (total_lines > m_item_count && m_scroll_offset > total_lines - m_item_count)
		m_scroll_offset = total_lines - m_item_count;
	if (total_lines <= m_item_count)
		m_scroll_offset = 0;
	if (m_scroll_offset < 0)
		m_scroll_offset = 0;
}

bool DialogBox_Bank::on_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;

	switch (m_mode) {
	case mode::waiting:
		break;

	case mode::list:
		for (int i = 0; i < m_item_count; i++) {
			if ((mouse_x > sX + 30) && (mouse_x < sX + 210) && (mouse_y >= sY + 110 + i * 15) && (mouse_y <= sY + 124 + i * 15)) {
				int itemIndex = m_scroll_offset + i;
				if ((itemIndex < hb::shared::limits::MaxBankItems) && (player().m_bank_list[itemIndex] != 0)) {
					if (inventory_manager::get().get_total_item_count() >= 50) {
						add_event_list(hb::client::tr("ui.bank.withdraw.bag_full"), 10);
						return true;
					}
					{
			hb::net::PacketRequestRetrieveItem req{};
			req.header.msg_id = MsgId::RequestRetrieveItem;
			req.header.msg_type = MsgType::Confirm;
			req.item_slot = static_cast<uint16_t>(itemIndex);
			send_game_packet(req);
		}
					m_mode = mode::waiting;
					audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
				}
				return true;
			}
		}
		break;
	}

	return false;
}

bool DialogBox_Bank::on_double_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (CursorTarget::GetSelectedType() == SelectedObjectType::Item)
		return on_item_drop();

	return false;
}

bool DialogBox_Bank::on_item_drop()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	auto& give = m_game->get_dialog_box_manager().m_give_item;
	const int item_index = CursorTarget::get_selected_id();

	if (player().m_Controller.get_command() < 0) {
		return false;
	}
	if (item_index < 0 || item_index >= hb::shared::limits::MaxItems || player().m_item_list[item_index] == nullptr) {
		return false;
	}
	if (inventory_manager::get().is_locked(item_index)) {
		return false;
	}

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropExternal))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::NpcActionQuery) &&
		(m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery)->m_mode == DialogBox_NpcActionQuery::mode::give_to_player ||
		 m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery)->m_mode == DialogBox_NpcActionQuery::mode::sell_to_shop))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::SellOrRepair))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropConfirm))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}

	CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[item_index]->m_id_num);
	if ((!cfg || cfg->is_stackable()) &&
		(player().m_item_list[item_index]->m_instance.count > 1))
	{
		auto* dropDlg = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal);
		dropDlg->m_x = mouse_x - 140;
		dropDlg->m_y = static_cast<short>(std::max(mouse_y - 70, hb::client::ui_edges().top));
		dropDlg->m_drop_x = player().m_player_x + 1;
		dropDlg->m_drop_y = player().m_player_y + 1;
		dropDlg->m_drop_target_type = 1002; // NPC
		dropDlg->m_target_name = std::string{};
		m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::ItemDropExternal, item_index,
			static_cast<int64_t>(player().m_item_list[item_index]->m_instance.count), 0);
	}
	else
	{
		if (inventory_manager::get().get_bank_item_count() >= m_game->m_max_bank_items)
		{
			add_event_list(hb::client::tr("ui.bank.deposit.storage_full"), 10);
		}
		else
		{
			{
				auto pkt = hb::net::make_common_request<hb::net::PacketRequestGiveItem>(CommonType::GiveItemToChar);
				pkt.item_index = static_cast<uint8_t>(item_index);
				pkt.amount = 1;
				pkt.target_object_id = static_cast<uint16_t>(give.object_id);
				send_game_packet(pkt);
				inventory_manager::get().lock_for_reply(item_index);
			}
		}
	}

	return true;
}

PressResult DialogBox_Bank::on_press()
{
	if (mouse_in(area_scroll))
	{
		return PressResult::ScrollClaimed;
	}

	return PressResult::Normal;
}

bool DialogBox_Bank::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	text_input_manager::get().end_input();
	if (!is_enabled()) {
		m_mode = mode::list;
		m_scroll_offset = 0;
		enable_dialog_box(DialogBoxId::Inventory, 0, 0, 0);
	}
	return true;
}

bool DialogBox_Bank::on_disable()
{
	if (m_mode == mode::waiting) return false;
	return true;
}
