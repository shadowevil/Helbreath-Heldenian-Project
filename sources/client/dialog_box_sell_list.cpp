#include "dialog_box_sell_list.h"
#include "cursor_target.h"
#include "dialog_box_item_drop_amount.h"
#include "game.h"
#include "client_items.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "global_def.h"
#include "lan_eng.h"
#include "localization.h"
#include <format>
#include <string>
#include "input.h"
#include "packet/shared_packets.h"
#include "audio_manager.h"
#include "ui_edges.h"
#include <algorithm>

using namespace hb::shared::net;
using namespace hb::shared::item;
using namespace hb::client::sprite_id;

DialogBox_SellList::DialogBox_SellList(CGame* game)
	: IDialogBox(DialogBoxId::SellList, game)
{
	set_default_rect(170 , 70 , 258, 339);
}

void DialogBox_SellList::remove_entry(int i)
{
	if (m_items[i].item.holds(player())) inventory_manager::get().unlock_item(m_items[i].index);
	std::copy(m_items + i + 1, m_items + game_limits::max_sell_list, m_items + i);
	m_items[game_limits::max_sell_list - 1] = {};
}

void DialogBox_SellList::remove_lost_entries()
{
	for (int i = game_limits::max_sell_list - 1; i >= 0; i--)
		if (m_items[i].index != -1 && !m_items[i].item.holds(player())) remove_entry(i);
}

void DialogBox_SellList::on_update()
{
	remove_lost_entries();
}

void DialogBox_SellList::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
	short sX = m_x;
	short sY = m_y;
	short size_x = m_size_x;

	draw_tall_frame(tall_frame::rivet, sX, sY, 11);   // "Item for Sale"

	int empty_count = 0;
	draw_item_list(sX, sY, size_x, mouse_x, mouse_y, empty_count);

	if (empty_count == game_limits::max_sell_list) {
		draw_empty_list_message(sX, sY, size_x);
	}

	bool has_items = (empty_count < game_limits::max_sell_list);
	draw_buttons(sX, sY, mouse_x, mouse_y, has_items);
}

void DialogBox_SellList::draw_item_list(short sX, short sY, short size_x, short mouse_x, short mouse_y, int& empty_count)
{
	std::string txt;
	int row = 0;

	for (int i = 0; i < game_limits::max_sell_list; i++)
	{
		if (m_items[i].item.holds(player()))
		{
			int item_index = m_items[i].index;
			auto itemInfo = item_name_formatter::get().format(player().m_item_list[item_index].get());
			auto effect = itemInfo.effect_text();
			auto extra = itemInfo.extra_text();

			bool hover = (mouse_x > sX + 25) && (mouse_x < sX + 250) && (mouse_y >= sY + 55 + row * 15) && (mouse_y <= sY + 55 + 14 + row * 15);

			const int row_y = sY + 55 + row * 15;
			const hb::shared::text::TextStyle style = hover ? hb::client::dialog_text::style(hb::client::dialog_text::role::selected)
				: itemInfo.is_special ? hb::shared::text::TextStyle::with_drop_shadow(GameColors::UIItemName_Special)
				: hb::client::dialog_text::style(hb::client::dialog_text::role::label);

			// Multiple items: itemInfo.name already includes the count prefix
			if (m_items[i].amount > 1 || (effect.empty() && extra.empty()))
			{
				put_aligned_string(sX, sX + size_x, row_y, itemInfo.name, style);
			}
			else
			{
				if (!effect.empty() && !extra.empty())
					txt = std::format("({}, {})", effect, extra);
				else
					txt = std::format("({}{})", effect, extra);

				const std::string one_row = itemInfo.name + txt;
				if ((itemInfo.name.size() + effect.size() + extra.size()) < 36 && shows_whole_line(sX, sX + size_x, one_row))
				{
					put_aligned_string(sX, sX + size_x, row_y, one_row, style);
				}
				else
				{
					// Name and effects do not fit on the row: the hint has them, so no row moves under the mouse
					put_aligned_string(sX, sX + size_x, row_y, itemInfo.name, style);
					if (hover)
					{
						add_hint_line(itemInfo.name);
						if (!effect.empty())
							add_hint_line(effect);
						if (!extra.empty())
							add_hint_line(extra);
					}
				}
			}
		}
		else
		{
			empty_count++;
		}
		row++;
	}
}

void DialogBox_SellList::draw_empty_list_message(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 55 + 30 + 282 - 117 - 170, hb::client::tr("ui.sell_list.add_instructions.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 55 + 45 + 282 - 117 - 170, hb::client::tr("ui.sell_list.add_instructions.line_2"));
	put_aligned_string(sX, sX + size_x, sY + 55 + 60 + 282 - 117 - 170, hb::client::tr("ui.sell_list.add_instructions.line_3"));
	put_aligned_string(sX, sX + size_x, sY + 55 + 75 + 282 - 117 - 170, hb::client::tr("ui.sell_list.exhausted_item"));
	put_aligned_string(sX, sX + size_x, sY + 55 + 95 + 282 - 117 - 170, hb::client::tr("ui.sell_list.remove_instructions.line_1"));
	put_aligned_string(sX, sX + size_x, sY + 55 + 110 + 282 - 117 - 170, hb::client::tr("ui.sell_list.remove_instructions.line_2"));
	put_aligned_string(sX, sX + size_x, sY + 55 + 125 + 282 - 117 - 170, hb::client::tr("ui.sell_list.remove_instructions.line_3"));
	put_aligned_string(sX, sX + size_x, sY + 55 + 155 + 282 - 117 - 170, hb::client::tr("ui.sell_list.drop_target"));
}

void DialogBox_SellList::draw_buttons(short sX, short sY, short mouse_x, short mouse_y, bool has_items)
{
	// Sell button (only enabled when there are items)
	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) &&
		(mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y) && has_items)
		draw_text_button(sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 39);
	else
		draw_text_button(sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 38);

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) &&
		(mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 17);
	else
		draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 16);
}

bool DialogBox_SellList::on_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;

	remove_lost_entries();

	// Check if clicking on an item in the list to remove it
	for (int i = 0; i < game_limits::max_sell_list; i++)
	{
		if ((mouse_x > sX + 25) && (mouse_x < sX + 250) && (mouse_y >= sY + 55 + i * 15) && (mouse_y <= sY + 55 + 14 + i * 15))
		{
			if (m_items[i].index != -1)
			{
				remove_entry(i);
				audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			}
			return true;
		}
	}

	if ((mouse_x >= sX + 30) && (mouse_x <= sX + 30 + ui_layout::btn_size_x) &&
		(mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		{
		hb::net::PacketRequestSellItemList req{};
		req.header.msg_id = MsgId::RequestSellItemList;
		req.header.msg_type = 0;
		for (int i = 0; i < game_limits::max_sell_list; i++) {
			req.entries[i].index = static_cast<uint8_t>(get_entry(i).index);
			req.entries[i].amount = get_entry(i).amount;
		}
		m_game->send_game_packet(req);
		for (const SellEntry& entry : m_items) inventory_manager::get().lock_for_reply(entry.index);
	}
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		disable_this_dialog();
		return true;
	}

	if ((mouse_x >= sX + 154) && (mouse_x <= sX + 154 + ui_layout::btn_size_x) &&
		(mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		disable_this_dialog();
		return true;
	}

	return false;
}

bool DialogBox_SellList::on_item_drop()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int item_id = CursorTarget::get_selected_id();
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return false;
	if (player().m_item_list[item_id] == nullptr) return false;
	if (inventory_manager::get().warn_if_locked(item_id)) return false;
	if (player().m_Controller.get_command() < 0) return false;

	for (int i = 0; i < game_limits::max_sell_list; i++)
	{
		if (m_items[i].index == item_id)
		{
			add_event_list(hb::client::tr("ui.sell_list.duplicate_item"), 10);
			return false;
		}
	}

	if (player().m_item_list[item_id]->m_id_num == hb::shared::item::ItemId::Gold)
	{
		const std::string item_name = item_name_formatter::get().format(player().m_item_list[item_id]->m_id_num).name;
		const std::string msg = hb::client::tr("notice.shop.item_unsellable", {{"item_name", item_name}});
		add_event_list(msg.c_str(), 10);
		return false;
	}

	if (player().m_item_list[item_id]->m_instance.cur_durability == 0)
	{
		std::string G_cTxt;
		auto itemInfo2 = item_name_formatter::get().format(player().m_item_list[item_id].get());
		G_cTxt = hb::client::tr("notice.shop.item_exhausted", {{"item_name", std::format("{}", itemInfo2.name.c_str())}});
		add_event_list(G_cTxt.c_str(), 10);
		return false;
	}

	CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[item_id]->m_id_num);
	if ((!cfg || cfg->is_stackable()) &&
		(player().m_item_list[item_id]->m_instance.count > 1))
	{
		auto* dropDlg = m_game->get_dialog_box_manager().get_dialog_as<DialogBox_ItemDropAmount>(DialogBoxId::ItemDropExternal);
		dropDlg->m_x = mouse_x - 140;
		dropDlg->m_y = static_cast<short>(std::max(mouse_y - 70, hb::client::ui_edges().top));
		dropDlg->m_drop_x = player().m_player_x + 1;
		dropDlg->m_drop_y = player().m_player_y + 1;
		dropDlg->m_drop_target_type = 1001;
		dropDlg->m_target_name = std::string{};
		m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::ItemDropExternal, item_id, static_cast<int64_t>(player().m_item_list[item_id]->m_instance.count), 0);
		inventory_manager::get().lock_item(item_id);
	}
	else
	{
		if (add_item(item_id, 1))
		{
			inventory_manager::get().lock_item(item_id);
			return true;
		}
		add_event_list(hb::client::tr("ui.sell_list.item_limit"), 10);
	}

	return true;
}

bool DialogBox_SellList::on_disable()
{
	for (int i = 0; i < game_limits::max_sell_list; i++)
	{
		if (m_items[i].item.holds(player())) inventory_manager::get().unlock_item(m_items[i].index);
		m_items[i] = {};
	}
	return true;
}

void DialogBox_SellList::reset()
{
	for (int i = 0; i < game_limits::max_sell_list; i++)
	{
		m_items[i] = {};
	}
}

bool DialogBox_SellList::add_item(int index, int amount)
{
	for (int i = 0; i < game_limits::max_sell_list; i++)
	{
		if (m_items[i].index == -1)
		{
			if (!m_items[i].item.take(player(), index)) return false;
			m_items[i].index = index;
			m_items[i].amount = amount;
			return true;
		}
	}
	return false;
}

const DialogBox_SellList::SellEntry& DialogBox_SellList::get_entry(int i) const
{
	return m_items[i];
}
