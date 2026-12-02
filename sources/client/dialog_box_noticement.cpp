#include "dialog_box_noticement.h"
#include "game.h"
#include "game_fonts.h"
#include "localization.h"
#include "text_lib.h"
#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include <vector>
#include "input.h"
#include "audio_manager.h"

DialogBox_Noticement::DialogBox_Noticement(CGame* game)
	: IDialogBox(DialogBoxId::Noticement, game)
{
	set_default_rect(0, 0, 315, 171);
}

void DialogBox_Noticement::set_shutdown_info(uint16_t seconds, std::string_view message)
{
	m_seconds_remaining = seconds;
	if (!message.empty())
		m_custom_message = message;
}

void DialogBox_Noticement::on_draw()
{
	// Center the notice box on screen (same method as Connecting overlay)
	const hb::client::kit_point size = kit_layout::notice_size;
	short sX = static_cast<short>((LOGICAL_WIDTH() - size.x) / 2);
	short sY = static_cast<short>((LOGICAL_HEIGHT() - size.y) / 2);
	short size_x = static_cast<short>(size.x);

	m_x = sX;
	m_y = sY;
	m_size_x = size_x;
	m_size_y = static_cast<short>(size.y);

	constexpr int pad_left = 18;
	constexpr int pad_right = 18;

	// Title line: countdown text (same font/color as Connecting overlay)
	std::string title;
	if (m_seconds_remaining == 0)
	{
		title = "Server shutting down now!";
	}
	else if (m_seconds_remaining >= 120)
	{
		int minutes = m_seconds_remaining / 60;
		title = std::format("Server shutting down in {} minute{}!", minutes, minutes != 1 ? "s" : "");
	}
	else
	{
		title = std::format("Server shutting down in {} second{}!", m_seconds_remaining, m_seconds_remaining != 1 ? "s" : "");
	}

	draw_notice_frame(sX, sY, title, 38);

	int msg_y = sY + 52;
	int msg_height = m_size_y - 52 - 40; // Leave room for OK button

	draw_message(sX + pad_left, sX + size_x - pad_right, msg_y, msg_height);

	if (mouse_in(btn_ok))
		draw_text_button(sX + 210, sY + 127, 1);
	else
		draw_text_button(sX + 210, sY + 127, 0);
}

void DialogBox_Noticement::draw_message(int x1, int x2, int y, int height)
{
	std::vector<std::string> lines;
	std::string_view rest = m_custom_message.empty() ? std::string_view(hb::client::tr("ui.noticement.safe_logout_default")) : std::string_view(m_custom_message);
	while (!rest.empty())
	{
		const std::size_t end = (std::min)(rest.find('\n'), rest.size());
		lines.emplace_back(rest.substr(0, end));
		rest.remove_prefix((std::min)(end + 1, rest.size()));
	}
	while (!lines.empty() && lines.back().empty())
		lines.pop_back();
	m_rows.update(lines, x2 - x1);

	const int line_h = (std::max)(hb::shared::text::get_line_height(GameFont::Default), 1);
	const int fit = (std::max)(height / line_h, 1);
	const bool whole = m_rows.count() <= fit;
	const int shown = whole ? m_rows.count() : fit - 1;
	for (int i = 0; i < shown; i++)
		put_aligned_string(x1, x2, y + i * line_h, m_rows.row(i), hb::client::dialog_text::role::value);
	if (whole)
		return;
	// Too long for the rows above the button: a marked end, and the whole message beside the mouse
	put_aligned_string(x1, x2, y + shown * line_h, "...", hb::client::dialog_text::role::value);
	if (mouse_in({x1 - m_x, y - m_y, x2 - x1, height}))
	{
		for (const std::string& line : lines)
			add_hint_line(line);
	}
}

bool DialogBox_Noticement::on_click()
{
	if (mouse_in(btn_ok))
	{
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		disable_this_dialog();
		return true;
	}

	return false;
}

bool DialogBox_Noticement::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	m_mode = type;
	m_countdown_seconds = static_cast<int>(v1);
	m_param = v2;
	return true;
}
