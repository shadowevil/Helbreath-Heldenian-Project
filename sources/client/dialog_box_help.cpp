#include "dialog_box_help.h"
#include "game.h"
#include "localization.h"
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"
#include <string_view>
using namespace hb::client::sprite_id;

DialogBox_Help::DialogBox_Help(CGame* game)
	: IDialogBox(DialogBoxId::Help, game)
{
	set_default_rect(518 , 65 , 258, 339);
}

bool DialogBox_Help::is_mouse_over_item(short mouse_x, short mouse_y, short sX, short sY, int item)
{
	return (mouse_x >= sX + 25) && (mouse_x <= sX + 248) &&
	       (mouse_y >= sY + 50 + 15 * item) && (mouse_y < sY + 50 + 15 * (item + 1));
}

void DialogBox_Help::draw_help_item(short sX, short size_x, short sY, int item, std::string_view text, bool highlight)
{
	if (highlight)
		put_aligned_string(sX, sX + size_x, sY + 50 + 15 * item, text, hb::client::dialog_text::role::button_hover);
	else
		put_aligned_string(sX, sX + size_x, sY + 50 + 15 * item, text, hb::client::dialog_text::role::button);
}

void DialogBox_Help::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;
	short size_x = m_size_x;

	draw_tall_frame(tall_frame::rivet, sX, sY);

	draw_help_item(sX, size_x, sY, 0, hb::client::tr("help.news.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 0));
	draw_help_item(sX, size_x, sY, 1, hb::client::tr("help.story.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 1));
	draw_help_item(sX, size_x, sY, 2, hb::client::tr("help.movement.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 2));
	draw_help_item(sX, size_x, sY, 3, hb::client::tr("help.combat.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 3));
	draw_help_item(sX, size_x, sY, 4, hb::client::tr("help.interface.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 4));
	draw_help_item(sX, size_x, sY, 5, hb::client::tr("help.magic.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 5));
	draw_help_item(sX, size_x, sY, 6, hb::client::tr("help.points_and_skills.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 6));
	draw_help_item(sX, size_x, sY, 7, hb::client::tr("help.guild.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 7));
	draw_help_item(sX, size_x, sY, 8, hb::client::tr("help.items.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 8));
	draw_help_item(sX, size_x, sY, 9, hb::client::tr("help.communication.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 9));
	draw_help_item(sX, size_x, sY, 10, hb::client::tr("help.crusade.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 10));
	draw_help_item(sX, size_x, sY, 11, hb::client::tr("help.commands.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 11));
	draw_help_item(sX, size_x, sY, 12, hb::client::tr("help.faq.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 12));
	draw_help_item(sX, size_x, sY, 13, hb::client::tr("help.beginner_guide.label"), is_mouse_over_item(mouse_x, mouse_y, sX, sY, 13));

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) &&
	    (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
		draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
	else
		draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

bool DialogBox_Help::on_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 0)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 1000, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 1)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 900, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 2)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 901, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 3)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 902, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 4)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 903, 0, 0);
		m_game->on_game()->m_is_f1_help_window_enabled = true;
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 5)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 904, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 6)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 905, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 7)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 906, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 8)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 907, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 9)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 908, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 10)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 909, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 11)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 910, 0, 0);
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 12)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 911, 0, 0); // FAQ
		return true;
	}

	if (is_mouse_over_item(mouse_x, mouse_y, sX, sY, 13)) {
		disable_dialog_box(DialogBoxId::Text);
		enable_dialog_box(DialogBoxId::Text, 912, 0, 0);
		return true;
	}

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) &&
	    (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y)) {
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		disable_this_dialog();
		return true;
	}

	return false;
}
