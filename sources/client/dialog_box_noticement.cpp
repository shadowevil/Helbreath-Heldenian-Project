#include "dialog_box_noticement.h"
#include "game.h"
#include "game_fonts.h"
#include "lan_eng.h"
#include "text_lib.h"
#include <format>
#include <string>
#include "input.h"
#include "audio_manager.h"

DialogBox_Noticement::DialogBox_Noticement(CGame* game)
	: IDialogBox(DialogBoxId::Noticement, game)
{
	set_default_rect(0, 0, 315, 171);
}

void DialogBox_Noticement::set_shutdown_info(uint16_t seconds, const char* message)
{
	m_seconds_remaining = seconds;
	if (message != nullptr && message[0] != '\0')
		m_custom_message = message;
}

void DialogBox_Noticement::on_draw()
{
	// Center the notice box on screen (same method as Connecting overlay)
	const hb::client::kit_point size = kit_layout::notice_size;
	short sX = static_cast<short>((LOGICAL_WIDTH() - size.x) / 2);
	short sY = static_cast<short>((LOGICAL_HEIGHT() - size.y) / 2);
	short size_x = static_cast<short>(size.x);

	// Update stored position for click handling
	m_x = sX;
	m_y = sY;
	m_size_x = size_x;
	m_size_y = static_cast<short>(size.y);

	using namespace hb::shared::text;
	constexpr int pad_left = 18;
	constexpr int pad_right = 18;
	int text_width = size_x - pad_left - pad_right;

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

	draw_kit_notice_frame(m_game->get_panel_kit(), sX, sY, title, 38);

	// Custom message or default warning (word-wrapped)
	int msg_y = sY + 52;
	int msg_height = m_size_y - 52 - 40; // Leave room for OK button

	if (!m_custom_message.empty())
	{
		draw_text_wrapped(GameFont::Default, sX + pad_left, msg_y, text_width, msg_height,
			m_custom_message.c_str(), hb::client::dialog_text::style(hb::client::dialog_text::role::value), Align::TopCenter);
	}
	else
	{
		draw_text_wrapped(GameFont::Default, sX + pad_left, msg_y, text_width, msg_height,
			DRAW_DIALOGBOX_NOTICEMSG1, hb::client::dialog_text::style(hb::client::dialog_text::role::value), Align::TopCenter);
	}

	// OK button
	if (mouse_in(btn_ok))
		draw_text_button(sX + 210, sY + 127, 1);
	else
		draw_text_button(sX + 210, sY + 127, 0);
}

bool DialogBox_Noticement::on_click()
{
	// OK button
	if (mouse_in(btn_ok))
	{
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		disable_this_dialog();
		return true;
	}

	return false;
}

bool DialogBox_Noticement::on_enable(int type, int64_t v1, int v2, const char* string)
{
	if (is_enabled()) return true;
	m_mode = type;
	m_countdown_seconds = static_cast<int>(v1);
	m_param = v2;
	return true;
}
