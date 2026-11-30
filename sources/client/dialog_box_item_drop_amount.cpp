#include "dialog_box_item_drop_amount.h"
#include "game.h"
#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "global_def.h"
#include "lan_eng.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include <format>
#include <string>
#include "text_input_manager.h"
#include "text_field_renderer.h"

DialogBox_ItemDropAmount::DialogBox_ItemDropAmount(CGame* game)
	: IDialogBox(DialogBoxId::ItemDropExternal, game)
{
	set_default_rect(0 , 0 , 215, 87);
}

void DialogBox_ItemDropAmount::on_draw()
{
	short sX = m_x;
	short sY = m_y;
	std::string txt;


	draw_kit_background(kit_frame::gold_box, sX, sY, 215, 87);   // the Game2 frame 5 box's size

	switch (m_mode)
	{
	case mode::input:
	{
		auto itemInfo = item_name_formatter::get().format(player().m_item_list[m_item_index].get());

		if (m_label[0] == '\0')
			txt = std::format(DRAW_DIALOGBOX_QUERY_DROP_ITEM_AMOUNT1, itemInfo.name.c_str());
		else
			txt = std::format(DRAW_DIALOGBOX_QUERY_DROP_ITEM_AMOUNT2, itemInfo.name.c_str(), m_label);

		if (m_max_amount < 1000)
			put_string_up(sX + 30, sY + 20, txt, hb::client::dialog_text::style(hb::client::dialog_text::role::label));

		put_string(sX + 30, sY + 35, DRAW_DIALOGBOX_QUERY_DROP_ITEM_AMOUNT3, hb::client::dialog_text::role::label);

		if (m_game->get_dialog_box_manager().get_top_id() != DialogBoxId::ItemDropExternal)
			hb::shared::text::draw_text(GameFont::Default, sX + 40, sY + 57, m_game->m_amount_string.c_str(), hb::client::dialog_text::style(hb::client::dialog_text::role::value));

		txt = std::format("__________ (0 ~ {})", player().m_item_list[m_item_index]->m_instance.count);
		put_string(sX + 38, sY + 62, txt.c_str(), hb::client::dialog_text::role::label);
		break;
	}

	case mode::selected:
	{
		auto itemInfo2 = item_name_formatter::get().format(player().m_item_list[m_item_index].get());

		if (m_label[0] == '\0')
			txt = std::format(DRAW_DIALOGBOX_QUERY_DROP_ITEM_AMOUNT1, itemInfo2.name.c_str());
		else
			txt = std::format(DRAW_DIALOGBOX_QUERY_DROP_ITEM_AMOUNT2, itemInfo2.name.c_str(), m_label);

		if (m_max_amount < 1000)
			put_string_up(sX + 30, sY + 20, txt, hb::client::dialog_text::style(hb::client::dialog_text::role::label));

		put_string(sX + 30, sY + 35, DRAW_DIALOGBOX_QUERY_DROP_ITEM_AMOUNT3, hb::client::dialog_text::role::label);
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

bool DialogBox_ItemDropAmount::on_enable(int type, int64_t v1, int v2, const char* string)
{
	if (!is_enabled())
	{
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

bool DialogBox_ItemDropAmount::on_disable()
{
	if (m_mode == mode::input) {
		text_input_manager::get().end_input();
		{ int idx = m_item_index;
		inventory_manager::get().unlock_item(idx); }
	}
	return true;
}
