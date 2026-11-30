#include "dialog_box_text.h"
#include "config_manager.h"
#include "game.h"
#include "input.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "screen_on_game.h"
#include "audio_manager.h"
using namespace hb::client::sprite_id;
// game_limits::max_text_dlg_lines is in game_constants.h (via game.h)

DialogBox_Text::DialogBox_Text(CGame* game)
	: IDialogBox(DialogBoxId::Text, game)
{
	set_default_rect(20 , 65 , 258, 339);
}

int DialogBox_Text::get_total_lines() const
{
	int total_lines = 0;
	for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
	{
		if (!m_game->on_game()->m_msg_text_list[i].empty())
			total_lines++;
	}
	return total_lines;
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

	int total_lines = get_total_lines();

	if (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::Text && z != 0)
	{
		m_scroll_view -= z / 60;

	}

	if (m_scroll_view < 0)
		m_scroll_view = 0;
	if (total_lines > 17 && m_scroll_view > total_lines - 17)
		m_scroll_view = total_lines - 17;

	if (total_lines > 17)
		draw_tall_scrollbar(sX, sY, static_cast<float>(m_scroll_view) / static_cast<float>(total_lines - 17));

	short view = m_scroll_view;
	for (int i = 0; i < 17; i++)
	{
		if ((i + view) < game_limits::max_text_dlg_lines && !m_game->on_game()->m_msg_text_list[i + view].empty())
		{
			const std::string& line = m_game->on_game()->m_msg_text_list[i + view];
			if (config_manager::get().is_dialog_transparency_enabled() == false)
			{
				switch (line.front())
				{
				case '_':
					hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 50 + i * 13, sX + 236 - (sX + 24), 15, line.c_str() + 1, hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
					break;
				case ';':
					hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 50 + i * 13, sX + 236 - (sX + 24), 15, line.c_str() + 1, hb::client::dialog_text::style(hb::client::dialog_text::role::body), hb::shared::text::Align::TopCenter);
					break;
				default:
					hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 50 + i * 13, sX + 236 - (sX + 24), 15, line.c_str(), hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
					break;
				}
			}
			else
			{
				hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 50 + i * 13, sX + 236 - (sX + 24), 15, line.c_str(), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
			}
		}
	}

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
		m_game->draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
	else
		m_game->draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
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

bool DialogBox_Text::on_enable(int type, int64_t v1, int v2, const char* string)
{
	// A typed request replaces the contents of an open dialog (crusade start text over the login text); type 0 keeps it
	if (is_enabled() && type == 0) return true;
	switch (type) {
	case 0:
		m_mode = 0;
		m_scroll_view = 0;
		break;
	default:
		m_game->load_text_dlg_contents(type);
		m_mode = 0;
		m_scroll_view = 0;
		break;
	}
	return true;
}
