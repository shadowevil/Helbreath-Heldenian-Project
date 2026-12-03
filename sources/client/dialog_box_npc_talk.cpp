#include "dialog_box_npc_talk.h"
#include "bitmap1_text_styles.h"
#include "game.h"
#include "localization.h"
#include "panel_kit.h"
#include "game_fonts.h"
#include "server_text.h"
#include "text_lib_ext.h"
#include "input.h"
#include "net_messages.h"
#include "packet_send_helpers.h"
#include "screen_on_game.h"
#include "audio_manager.h"
#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>



using namespace hb::shared::net;
using namespace hb::client::sprite_id;
DialogBox_NpcTalk::DialogBox_NpcTalk(CGame* game)
	: IDialogBox(DialogBoxId::NpcTalk, game)
{
	set_default_rect(497 , 57 , 258, 339);
}

void DialogBox_NpcTalk::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	char lb = hb::shared::input::is_mouse_button_down(hb::shared::input::MouseButton::Left) ? 1 : 0;
	short sX = m_x;
	short sY = m_y;

	draw_tall_frame(tall_frame::rivet, sX, sY, -1, tall_panel::scrollbar);

	const auto [left, right] = visible_span(sX, sX + m_size_x);
	m_rows.update(m_game->on_game()->m_msg_text_list2, right - left);
	const int total_lines = m_rows.count();
	m_scroll_view = static_cast<short>(std::clamp<int>(m_scroll_view, 0, (std::max)(0, total_lines - visible_rows)));

	draw_buttons(sX, sY);
	draw_text_content(sX, sY);

	draw_scroll_bar(sX, sY, total_lines);
	handle_scroll_bar_drag(sX, sY, mouse_x, mouse_y, total_lines, lb);
}

void DialogBox_NpcTalk::draw_buttons(short sX, short sY)
{
	switch (m_mode)
	{
	case mode::ok_only:
		if (mouse_in(btn_right))
			hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
		else
			hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
		break;

	case mode::accept_decline:
		if (mouse_in(btn_left))
			hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 33);
		else
			hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 32);

		if (mouse_in(btn_right))
			hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 41);
		else
			hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 40);
		break;

	case mode::next:
		if (mouse_in(link_next))
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 190, sY + 270, hb::client::tr("ui.button.next"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
		else
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 190, sY + 270, hb::client::tr("ui.button.next"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
		break;
	}
}

void DialogBox_NpcTalk::draw_text_content(short sX, short sY)
{
	for (int i = 0; i < visible_rows; i++)
		put_aligned_string(sX, sX + m_size_x, sY + 57 + i * 15, m_rows.row(i + m_scroll_view), hb::client::dialog_text::role::label);
}

void DialogBox_NpcTalk::draw_scroll_bar(short sX, short sY, int total_lines)
{
	if (total_lines > visible_rows)
		draw_tall_scrollbar(sX, sY, static_cast<float>(m_scroll_view) / static_cast<float>(total_lines - visible_rows));
}

void DialogBox_NpcTalk::handle_scroll_bar_drag(short sX, short sY, short mouse_x, short mouse_y, int total_lines, char lb)
{
	if (lb != 0 && total_lines > visible_rows)
	{
		if (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::NpcTalk)
		{
			if (mouse_in(area_scroll))
			{
				double d1 = static_cast<double>(mouse_y - (sY + 40));
				double d2 = static_cast<double>(total_lines - visible_rows);
				double d3 = (d1 * d2) / 274.0;
				int pointer_loc = static_cast<int>(d3);

				m_scroll_view = static_cast<short>(std::clamp(pointer_loc, 0, total_lines - visible_rows));
			}
		}
	}
	else
	{
		m_is_scroll_selected = false;
	}
}

bool DialogBox_NpcTalk::on_click()
{
	switch (m_mode)
	{
	case mode::ok_only:
		if (mouse_in(btn_right))
		{
			m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::NpcTalk);
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		break;

	case mode::accept_decline:
		if (mouse_in(btn_left))
		{
			m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::QuestAccepted));
			m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::NpcTalk);
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		if (mouse_in(btn_right))
		{
			m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::NpcTalk);
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		break;

	case mode::next:
		if (mouse_in(btn_right))
		{
			m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::NpcTalk);
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		break;
	}

	return false;
}

PressResult DialogBox_NpcTalk::on_press()
{
	if (mouse_in(area_scroll))
	{
		return PressResult::ScrollClaimed;
	}

	return PressResult::Normal;
}

bool DialogBox_NpcTalk::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	m_mode = static_cast<mode>(type);
	m_scroll_view = 0;
	m_text_line_count = load_talk_text(string);
	m_dialog_id = static_cast<int>(v1) + 20;
	return true;
}

int DialogBox_NpcTalk::load_talk_text(std::string_view key)
{
	auto& lines = m_game->on_game()->m_msg_text_list2;
	for (std::string& line : lines) line.clear();

	const std::string text = hb::client::server_text::text(key);

	// One row per non-empty line of the text, as the contents files were read
	int count = 0;
	for (const std::string_view line : hb::client::split_lines(text))
	{
		if (count >= static_cast<int>(lines.size())) break;
		if (!line.empty()) lines[static_cast<std::size_t>(count++)] = std::string(line);
	}
	return count;
}

bool DialogBox_NpcTalk::on_disable()
{
	if (m_dialog_id == 500)
	{
		m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::GetMagicAbility));
	}
	return true;
}
