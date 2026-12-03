#include "dialog_box_quest.h"
#include "game.h"
#include "panel_kit.h"
#include "client_npc_config.h"
#include "map_names.h"
#include "lan_eng.h"
#include "localization.h"
#include <string_view>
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

	draw_tall_frame(tall_frame::rivet, sX, sY, 4);   // "Quest"

	switch (m_mode) {
	case mode::details:
		draw_details(sX, sY, size_x);
		break;

	case mode::unavailable:
		put_aligned_string(sX, sX + size_x, sY + 50 + 115 - 30, hb::client::tr("ui.quest.canceled"), hb::client::dialog_text::role::label);
		break;
	}

	if (mouse_in(btn_ok))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_Quest::draw_details(short sX, short sY, short size_x)
{
	switch (m_game->on_game()->m_quest.quest_type) {
	case 0:
		put_aligned_string(sX, sX + size_x, sY + 50 + 115 - 30, hb::client::tr("ui.quest.no_active_quest"), hb::client::dialog_text::role::label);
		break;

	case 1: // Hunt
		draw_hunt(sX, sY, size_x);
		break;

	case 7:
		draw_go_place(sX, sY, size_x);
		break;
	}
}

void DialogBox_Quest::draw_hunt(short sX, short sY, short size_x)
{
	std::string txt;
	std::string_view temp;

	// Two rows from 40, ending above the "Rest Monster" row at 70. QUEST2 is exactly as wide as the panel shows
	// (222 px), so its narrower box makes it wrap: one row would leave no slack at a fractional UI scale
	if (m_game->on_game()->m_quest.is_quest_completed == false)
		put_wrapped_string(sX + 24, sX + size_x - 24, sY + 40, hb::client::tr("ui.quest.hunt.in_progress"), hb::client::dialog_text::role::label);
	else
		put_wrapped_string(sX, sX + size_x, sY + 40, hb::client::tr("ui.quest.hunt.complete"), hb::client::dialog_text::role::label);

	txt = std::format("Rest Monster : {}", m_game->on_game()->m_quest.current_count);
	put_aligned_string(sX, sX + size_x, sY + 50 + 20, txt.c_str(), hb::client::dialog_text::role::label);

	temp = quest_giver();
	txt = hb::client::tr("ui.quest.quest_giver", {{"quest_giver", std::format("{}", temp)}});
	put_aligned_string(sX, sX + size_x, sY + 50 + 45, txt.c_str(), hb::client::dialog_text::role::label);

	const std::string target_name = hb::client::get_npc_config_name_by_id(m_game, m_game->on_game()->m_quest.target_type);
	txt = hb::client::tr("ui.quest.hunt.objective",
		{{"count", std::to_string(m_game->on_game()->m_quest.target_count)}, {"target", target_name}});
	put_aligned_string(sX, sX + size_x, sY + 50 + 60, txt.c_str(), hb::client::dialog_text::role::label);

	draw_place(sX, sY, size_x);
}

void DialogBox_Quest::draw_go_place(short sX, short sY, short size_x)
{
	std::string txt;
	std::string_view temp;

	if (m_game->on_game()->m_quest.is_quest_completed == false)
		put_aligned_string(sX, sX + size_x, sY + 50, hb::client::tr("ui.quest.observation.in_progress"), hb::client::dialog_text::role::label);
	else
		put_aligned_string(sX, sX + size_x, sY + 50, hb::client::tr("ui.quest.observation.complete"), hb::client::dialog_text::role::label);

	temp = quest_giver();
	txt = hb::client::tr("ui.quest.quest_giver", {{"quest_giver", std::format("{}", temp)}});
	put_aligned_string(sX, sX + size_x, sY + 50 + 45, txt.c_str(), hb::client::dialog_text::role::label);

	put_aligned_string(sX, sX + size_x, sY + 50 + 60, hb::client::tr("ui.quest.observation.objective"), hb::client::dialog_text::role::label);

	draw_place(sX, sY, size_x);
}

std::string_view DialogBox_Quest::quest_giver() const
{
	if (m_game->on_game()->m_quest.who == 4)
		return "William";
	return {};
}

void DialogBox_Quest::draw_place(short sX, short sY, short size_x)
{
	std::string txt;

	if (m_game->on_game()->m_quest.target_name.starts_with("NONE")) {
		txt = hb::client::tr("ui.quest.location.anywhere");
		put_aligned_string(sX, sX + size_x, sY + 50 + 75, txt.c_str(), hb::client::dialog_text::role::label);
	}
	else {
		txt = hb::client::tr("ui.quest.location.map",
			{{"map", hb::client::map_names::get_display_title(m_game->on_game()->m_quest.target_name)}});
		put_aligned_string(sX, sX + size_x, sY + 50 + 75, txt.c_str(), hb::client::dialog_text::role::label);

		if (m_game->on_game()->m_quest.x != 0) {
			txt = hb::client::tr("ui.quest.location.position",
				{{"x", std::to_string(m_game->on_game()->m_quest.x)},
				 {"y", std::to_string(m_game->on_game()->m_quest.y)},
				 {"range", std::to_string(m_game->on_game()->m_quest.range)}});
			put_aligned_string(sX, sX + size_x, sY + 50 + 90, txt.c_str(), hb::client::dialog_text::role::label);
		}
	}

	txt = hb::client::tr("ui.quest.contribution", {{ "amount", std::to_string(m_game->on_game()->m_quest.contribution) }});
	put_aligned_string(sX, sX + size_x, sY + 50 + 105, txt.c_str(), hb::client::dialog_text::role::label);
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

bool DialogBox_Quest::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	m_mode = static_cast<mode>(type);
	auto* charDlg = get_dialog_box(DialogBoxId::CharacterInfo);
	if (charDlg) { m_x = charDlg->m_x + 20; m_y = charDlg->m_y + 20; }
	return true;
}
