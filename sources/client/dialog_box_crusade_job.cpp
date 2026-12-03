#include "dialog_box_crusade_job.h"
#include "bitmap1_text_styles.h"
#include "game.h"
#include "packet_send_helpers.h"

#include "game_fonts.h"
#include "global_def.h"
#include "text_lib_ext.h"
#include "localization.h"
#include "input.h"
#include "audio_manager.h"

using namespace hb::shared::net;
using namespace hb::client::sprite_id;

DialogBox_CrusadeJob::DialogBox_CrusadeJob(CGame* game)
	: IDialogBox(DialogBoxId::CrusadeJob, game)
{
	set_default_rect(520 , 65 , 258, 339);
}

void DialogBox_CrusadeJob::draw_mode_select_job(short sX, short sY)
{
	const int x1 = sX + text_x1;
	const int x2 = sX + text_x2;
	// Each line keeps its own break and wraps only when wider than the box (the first is), the rest following it.
	// JOB1 is the widest (41 chars); with it on two rows JOB4 ends at y 140, above the Soldier link at 150
	int y = put_wrapped_string(x1, x2, sY + 45 + 20, hb::client::tr("ui.crusade.assignment.selection.introduction"));
	y = put_wrapped_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.selection.instructions.line_1"));
	y = put_wrapped_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.selection.instructions.line_2"));
	put_wrapped_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.selection.instructions.line_3"));

	if (player().m_citizen)
	{
		if (mouse_in(link_job_1))
			put_aligned_string(x1, x2, sY + 150, hb::client::tr("ui.crusade.assignment.soldier.label"), hb::client::dialog_text::role::button_hover);
		else
			put_aligned_string(x1, x2, sY + 150, hb::client::tr("ui.crusade.assignment.soldier.label"), hb::client::dialog_text::role::button);
	}

	// Two rows clear the Help button at y 296 even if the first wraps (the last row then ends at 295)
	y = put_wrapped_string(x1, x2, sY + 290 - 40, hb::client::tr("ui.crusade.assignment.selection.help.line_1"));
	put_wrapped_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.selection.help.line_2"));

	if (mouse_in(btn_help))
		hb::shared::text::draw_text(GameFont::Bitmap1, sX + help_x, sY + 296, hb::client::tr("ui.button.help"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
	else
		hb::shared::text::draw_text(GameFont::Bitmap1, sX + help_x, sY + 296, hb::client::tr("ui.button.help"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
}

void DialogBox_CrusadeJob::draw_mode_confirm(short sX, short sY)
{
	const int x1 = sX + text_x1;
	const int x2 = sX + text_x2;
	// One flow from y 110 (unwrapped: 110, 125, 145, the link at 160, 175, 190, as the original): a line wider than
	// the box wraps and moves everything below it, the link's hit rect included
	int y = put_wrapped_string(x1, x2, sY + 90 + 20, hb::client::tr("ui.crusade.assignment.result.introduction"));

	switch (player().m_crusade_duty)
	{
	case 1: y = put_wrapped_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.result.soldier")); break;
	case 2: y = put_wrapped_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.result.constructor")); break;
	case 3: y = put_wrapped_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.result.commander")); break;
	default: y += 15; break;
	}

	y = put_wrapped_string(x1, x2, y + 5, hb::client::tr("ui.crusade.assignment.result.help.line_1"));

	m_details_y = y - sY;
	if (mouse_in(link_details()))
		put_aligned_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.result.help.line_2"), hb::client::dialog_text::role::button_hover);
	else
		put_aligned_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.result.help.line_2"), hb::client::dialog_text::role::button);

	y = put_wrapped_string(x1, x2, y + 15, hb::client::tr("ui.crusade.assignment.result.change.line_1"));
	put_wrapped_string(x1, x2, y, hb::client::tr("ui.crusade.assignment.result.change.line_2"));

	if (mouse_in(btn_ok))
		draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
	else
		draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_CrusadeJob::on_draw()
{
	short sX = m_x;
	short sY = m_y;

	draw_tall_frame(tall_frame::stone, sX, sY);

	switch (m_mode)
	{
	case mode::select_job:
		draw_mode_select_job(sX, sY);
		break;
	case mode::confirm:
		draw_mode_confirm(sX, sY);
		break;
	}
}

bool DialogBox_CrusadeJob::on_click()
{
	switch (m_mode)
	{
	case mode::select_job: return click_select_job();
	case mode::confirm: return click_confirm();
	}

	return false;
}

bool DialogBox_CrusadeJob::click_select_job()
{
	if (!player().m_citizen)
	{
		disable_dialog_box(DialogBoxId::CrusadeJob);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if (mouse_in(link_job_1))
	{
		{
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestCrusadeDuty>(CommonType::RequestSelectCrusadeDuty);
			pkt.duty = 1;
			m_game->send_game_packet(pkt);
		}
		disable_dialog_box(DialogBoxId::CrusadeJob);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if (mouse_in(btn_help))
	{
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Text);
		m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 813, 0, 0);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_CrusadeJob::click_confirm()
{
	if (mouse_in(link_details()))
	{
		switch (player().m_crusade_duty)
		{
		case 1: m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 803, 0, 0); break;
		case 2: m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 805, 0, 0); break;
		case 3: m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 808, 0, 0); break;
		}
		return true;
	}

	if (mouse_in(btn_ok))
	{
		disable_dialog_box(DialogBoxId::CrusadeJob);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_CrusadeJob::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if ((player().m_hp <= 0) || (player().m_citizen == false))
		return false;
	if (!is_enabled())
	{
		m_mode = static_cast<mode>(type);
		m_x = 520;
		m_y = 65;
		m_npc_type = static_cast<int>(v1);
	}
	return true;
}
