#include "dialog_box_noticement.h"
#include "game.h"
#include "game_fonts.h"
#include "localization.h"
#include "server_text.h"
#include "text_lib.h"
#include <algorithm>
#include <cstdint>
#include <optional>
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

void DialogBox_Noticement::set_shutdown_info(std::uint8_t mode, std::uint16_t seconds, std::string_view title_key,
	std::optional<std::int64_t> count, std::string_view default_body_key, std::string_view message)
{
	m_mode = mode;
	m_countdown_seconds = seconds;
	m_title_key = title_key;
	m_title_count = count;
	m_default_body_key = default_body_key;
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

	namespace text = hb::client::server_text;
	const std::string title = m_title_count ? text::format_count(m_title_key, *m_title_count) : text::text(m_title_key);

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
	const std::string default_message = m_custom_message.empty()
		? hb::client::server_text::text(m_default_body_key) : std::string{};
	std::string_view rest = m_custom_message.empty() ? default_message : m_custom_message;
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
	put_aligned_string(x1, x2, y + shown * line_h, hb::client::tr("ui.noticement.overflow"), hb::client::dialog_text::role::value);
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
	m_mode = static_cast<std::uint8_t>(type);
	m_countdown_seconds = static_cast<std::uint16_t>(v1);
	m_param = v2;
	return true;
}
