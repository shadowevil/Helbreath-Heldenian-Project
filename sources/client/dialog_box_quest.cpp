#include "dialog_box_quest.h"
#include "game.h"
#include "panel_kit.h"
#include "client_npc_config.h"
#include "map_names.h"
#include "lan_eng.h"
#include <format>
#include <string>
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"
using namespace hb::client::sprite_id;

DialogBox_Quest::DialogBox_Quest(CGame* game)
	: IDialogBox(DialogBoxId::Quest, game)
{
	set_default_rect(0 , 0 , 258, 339);
}

void DialogBox_Quest::on_draw()
{
	short sX = m_x;
	short sY = m_y;
	short size_x = m_size_x;
	std::string txt;

	char temp[21];

	draw_tall_frame(tall_frame::rivet, sX, sY, 4);   // "Quest"

	switch (m_mode) {
	case mode::details:
		switch (m_game->on_game()->m_quest.quest_type) {
		case 0:
			put_aligned_string(sX, sX + size_x, sY + 50 + 115 - 30, DRAW_DIALOGBOX_QUEST1, hb::client::dialog_text::role::label);
			break;

		case 1: // Hunt
			// Two rows from 40, ending above the "Rest Monster" row at 70. QUEST2 is exactly as wide as the panel shows
			// (222 px), so its narrower box makes it wrap: one row would leave no slack at a fractional UI scale
			if (m_game->on_game()->m_quest.is_quest_completed == false)
				put_wrapped_string(sX + 24, sX + size_x - 24, sY + 40, DRAW_DIALOGBOX_QUEST2, hb::client::dialog_text::role::label);
			else
				put_wrapped_string(sX, sX + size_x, sY + 40, DRAW_DIALOGBOX_QUEST3, hb::client::dialog_text::role::label);

			txt = std::format("Rest Monster : {}", m_game->on_game()->m_quest.current_count);
			put_aligned_string(sX, sX + size_x, sY + 50 + 20, txt.c_str(), hb::client::dialog_text::role::label);

			std::memset(temp, 0, sizeof(temp));
			switch (m_game->on_game()->m_quest.who) {
			case 1:
			case 2:
			case 3: break;
			case 4: std::snprintf(temp, sizeof(temp), "%s", "William"); break;
			case 5:
			case 6:
			case 7: break;
			}
			txt = std::format(DRAW_DIALOGBOX_QUEST5, temp);
			put_aligned_string(sX, sX + size_x, sY + 50 + 45, txt.c_str(), hb::client::dialog_text::role::label);

			std::snprintf(temp, sizeof(temp), "%s", hb::client::get_npc_config_name_by_id(m_game, m_game->on_game()->m_quest.target_type));
			txt = std::format(NPC_TALK_HANDLER16, m_game->on_game()->m_quest.target_count, temp);
			put_aligned_string(sX, sX + size_x, sY + 50 + 60, txt.c_str(), hb::client::dialog_text::role::label);

			if (m_game->on_game()->m_quest.target_name.starts_with("NONE")) {
				txt = DRAW_DIALOGBOX_QUEST31;
				put_aligned_string(sX, sX + size_x, sY + 50 + 75, txt.c_str(), hb::client::dialog_text::role::label);
			}
			else {
				txt = std::format(DRAW_DIALOGBOX_QUEST32, hb::client::map_names::get_official_map(m_game, m_game->on_game()->m_quest.target_name).name);
				put_aligned_string(sX, sX + size_x, sY + 50 + 75, txt.c_str(), hb::client::dialog_text::role::label);

				if (m_game->on_game()->m_quest.x != 0) {
					txt = std::format(DRAW_DIALOGBOX_QUEST33, m_game->on_game()->m_quest.x, m_game->on_game()->m_quest.y, m_game->on_game()->m_quest.range);
					put_aligned_string(sX, sX + size_x, sY + 50 + 90, txt.c_str(), hb::client::dialog_text::role::label);
				}
			}

			txt = std::format(DRAW_DIALOGBOX_QUEST34, m_game->on_game()->m_quest.contribution);
			put_aligned_string(sX, sX + size_x, sY + 50 + 105, txt.c_str(), hb::client::dialog_text::role::label);
			break;

		case 7:
			if (m_game->on_game()->m_quest.is_quest_completed == false)
				put_aligned_string(sX, sX + size_x, sY + 50, DRAW_DIALOGBOX_QUEST26, hb::client::dialog_text::role::label);
			else
				put_aligned_string(sX, sX + size_x, sY + 50, DRAW_DIALOGBOX_QUEST27, hb::client::dialog_text::role::label);

			std::memset(temp, 0, sizeof(temp));
			switch (m_game->on_game()->m_quest.who) {
			case 1:
			case 2:
			case 3: break;
			case 4: std::snprintf(temp, sizeof(temp), "%s", "William"); break;
			case 5:
			case 6:
			case 7: break;
			}
			txt = std::format(DRAW_DIALOGBOX_QUEST29, temp);
			put_aligned_string(sX, sX + size_x, sY + 50 + 45, txt.c_str(), hb::client::dialog_text::role::label);

			put_aligned_string(sX, sX + size_x, sY + 50 + 60, DRAW_DIALOGBOX_QUEST30, hb::client::dialog_text::role::label);

			if (m_game->on_game()->m_quest.target_name.starts_with("NONE")) {
				txt = DRAW_DIALOGBOX_QUEST31;
				put_aligned_string(sX, sX + size_x, sY + 50 + 75, txt.c_str(), hb::client::dialog_text::role::label);
			}
			else {
				txt = std::format(DRAW_DIALOGBOX_QUEST32, hb::client::map_names::get_official_map(m_game, m_game->on_game()->m_quest.target_name).name);
				put_aligned_string(sX, sX + size_x, sY + 50 + 75, txt.c_str(), hb::client::dialog_text::role::label);

				if (m_game->on_game()->m_quest.x != 0) {
					txt = std::format(DRAW_DIALOGBOX_QUEST33, m_game->on_game()->m_quest.x, m_game->on_game()->m_quest.y, m_game->on_game()->m_quest.range);
					put_aligned_string(sX, sX + size_x, sY + 50 + 90, txt.c_str(), hb::client::dialog_text::role::label);
				}
			}

			txt = std::format(DRAW_DIALOGBOX_QUEST34, m_game->on_game()->m_quest.contribution);
			put_aligned_string(sX, sX + size_x, sY + 50 + 105, txt.c_str(), hb::client::dialog_text::role::label);
			break;
		}
		break;

	case mode::unavailable:
		put_aligned_string(sX, sX + size_x, sY + 50 + 115 - 30, DRAW_DIALOGBOX_QUEST35, hb::client::dialog_text::role::label);
		break;
	}

	if (mouse_in(btn_ok))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

bool DialogBox_Quest::on_click()
{
	if (mouse_in(btn_ok)) {
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Quest);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_Quest::on_enable(int type, int64_t v1, int v2, const char* string)
{
	if (is_enabled()) return true;
	m_mode = static_cast<mode>(type);
	auto* charDlg = get_dialog_box(DialogBoxId::CharacterInfo);
	if (charDlg) { m_x = charDlg->m_x + 20; m_y = charDlg->m_y + 20; }
	return true;
}
