#include "dialog_box_text.h"
#include "config_manager.h"
#include "game.h"
#include "panel_kit.h"
#include "dialog_text_content.h"
#include "localization.h"
#include "input.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "screen_on_game.h"
#include "audio_manager.h"
#include <algorithm>
#include <string_view>
using namespace hb::client::sprite_id;

DialogBox_Text::DialogBox_Text(CGame* game)
	: IDialogBox(DialogBoxId::Text, game)
{
	set_default_rect(20 , 65 , 258, 339);
}

void DialogBox_Text::draw_row(int x1, int x2, int y, std::string_view row)
{
	using namespace hb::client::dialog_text;

	// The first character may be a colour marker: '_' value, ';' body
	role::type row_role = role::label;
	if (row.starts_with('_') || row.starts_with(';'))
	{
		row_role = row.front() == '_' ? role::value : role::body;
		row.remove_prefix(1);
	}
	if (config_manager::get().is_dialog_transparency_enabled())
		row_role = role::value;
	put_aligned_string(x1, x2, y, row, row_role);
}

void DialogBox_Text::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short z = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
	char lb = hb::shared::input::is_mouse_button_down(hb::shared::input::MouseButton::Left) ? 1 : 0;
	short sX = m_x;
	short sY = m_y;

	draw_tall_frame(tall_frame::stone, sX, sY, -1, tall_panel::scrollbar);

	const int text_x1 = sX + 24;
	const int text_x2 = sX + 236;
	const auto [left, right] = visible_span(text_x1, text_x2);
	m_rows.update(m_game->on_game()->m_msg_text_list, right - left, "_;");
	const int total_lines = m_rows.count();

	if (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::Text && z != 0)
	{
		m_scroll_view -= z / 60;

	}

	m_scroll_view = static_cast<short>(std::clamp<int>(m_scroll_view, 0, (std::max)(0, total_lines - 17)));

	if (total_lines > 17)
		draw_tall_scrollbar(sX, sY, static_cast<float>(m_scroll_view) / static_cast<float>(total_lines - 17));

	for (int i = 0; i < 17; i++)
		draw_row(text_x1, text_x2, sY + 50 + i * 13, m_rows.row(i + m_scroll_view));

	if (lb != 0 && total_lines > 17)
	{
		if (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::Text)
		{
			if (mouse_in(area_scroll))
			{
				double d1 = static_cast<double>(mouse_y - (sY + 35));
				double d2 = static_cast<double>(total_lines - 17);
				double d3 = (d1 * d2) / 274.0;
				int pointer_loc = static_cast<int>(d3);
				if (pointer_loc > total_lines - 17)
					pointer_loc = total_lines - 17;
				m_scroll_view = pointer_loc;
			}
		}
	}
	else
	{
		m_is_scroll_selected = false;
	}

	if (mouse_in(btn_close))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

bool DialogBox_Text::on_click()
{
	if (mouse_in(btn_close))
	{
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Text);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

PressResult DialogBox_Text::on_press()
{
	if (mouse_in(area_scroll))
		return PressResult::ScrollClaimed;

	return PressResult::Normal;
}

void DialogBox_Text::set_news(std::string_view text)
{
	m_news.emplace(text);
}

bool DialogBox_Text::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	// A typed request replaces the contents of an open dialog (crusade start text over the login text); type 0 keeps it
	if (is_enabled() && type == 0) return true;
	++m_content_generation;
	switch (type) {
	case 0:
		m_mode = 0;
		m_scroll_view = 0;
		break;
	case 1000:
		hb::client::set_dialog_text(m_game, m_news ? *m_news : hb::client::tr("news.unavailable"));
		m_mode = 0;
		m_scroll_view = 0;
		break;
	default:
		hb::client::load_text_dlg_contents(m_game, type);
		m_mode = 0;
		m_scroll_view = 0;
		break;
	}
	return true;
}
