#include "dialog_box_warning_msg.h"
#include "game.h"
#include "inventory_manager.h"
#include "lan_eng.h"
#include "localization.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "input.h"
using namespace hb::client::sprite_id;

DialogBox_WarningMsg::DialogBox_WarningMsg(CGame* game)
	: IDialogBox(DialogBoxId::WarningBattleArea, game)
{
	set_default_rect(0 , 0 , 310, 170);
}

void DialogBox_WarningMsg::on_draw()
{
	short sX = m_x;
	short sY = m_y;

	draw_notice_frame(sX, sY, hb::client::tr("ui.battle_area.title"), 40);
	put_string(sX + 30, sY + 57, hb::client::tr("ui.battle_area.warning.line_1"), hb::client::dialog_text::role::warning);
	put_string(sX + 30, sY + 74, hb::client::tr("ui.battle_area.warning.line_2"), hb::client::dialog_text::role::warning);
	put_string(sX + 30, sY + 92, hb::client::tr("ui.battle_area.civilian_instructions.line_1"), hb::client::dialog_text::role::warning);
	put_string(sX + 30, sY + 110, hb::client::tr("ui.battle_area.civilian_instructions.line_2"), hb::client::dialog_text::role::warning);

	if (mouse_in(btn_ok))
		draw_text_button(sX + 122, sY + 127, 1);
	else
		draw_text_button(sX + 122, sY + 127, 0);
}

bool DialogBox_WarningMsg::on_click()
{
	if (mouse_in(btn_ok))
	{
		disable_this_dialog();
		return true;
	}

	return false;
}

bool DialogBox_WarningMsg::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	m_item_index = type;
	return true;
}

bool DialogBox_WarningMsg::on_disable()
{
	{ int idx = m_item_index;
	inventory_manager::get().unlock_item(idx); }
	return true;
}
