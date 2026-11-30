#include "dialog_box_soldier.h"
#include "game.h"
#include "network_message_manager.h"
#include "teleport_manager.h"
#include "map_names.h"
#include "lan_eng.h"
#include "global_def.h"
#include "sprite_id.h"
#include "config_manager.h"
#include "net_messages.h"
#include "packet_send_helpers.h"

#include "game_fonts.h"
#include "text_lib_ext.h"
#include <format>
#include <string>
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"

using namespace hb::shared::net;
using namespace hb::client::sprite_id;
DialogBox_Soldier::DialogBox_Soldier(CGame* game)
	: IDialogBox(DialogBoxId::CrusadeSoldier, game)
{
	set_default_rect(20 , 20 , 310, 386);
}

void DialogBox_Soldier::on_update()
{
	uint32_t time = GameClock::get_time_ms();
	if ((time - m_game->on_game()->m_commander_command_requested_time) > 1000 * 10)
	{
		NetworkMessageHandlers::request_map_status(m_game, "middleland", 1);
		m_game->on_game()->m_commander_command_requested_time = time;
	}
}

void DialogBox_Soldier::on_draw()
{
	short sX = m_x;
	short sY = m_y;

	draw_crusade_frame(17, sX, sY, config_manager::get().is_dialog_transparency_enabled());   // "Soldier Menu"
	draw_new_dialog_box(InterfaceNdCrusade, sX, sY, 21, false, config_manager::get().is_dialog_transparency_enabled());   // the map

	switch (m_mode) {
	case mode::overview: draw_overview(sX, sY); break;
	case mode::teleport: draw_teleport(sX, sY); break;
	}

	switch (m_mode) {
	case mode::overview:
	case mode::teleport:
		draw_map(sX, sY);
		break;
	}
}

void DialogBox_Soldier::draw_overview(short sX, short sY)
{
	if (teleport_manager::get().get_loc_x() != -1)
	{
		std::string locationBuf;
		locationBuf = std::format(DRAW_DIALOGBOX_SOLDIER1, hb::client::map_names::get_official_map(m_game, teleport_manager::get().get_map_name()).name, teleport_manager::get().get_loc_x(), teleport_manager::get().get_loc_y());
		put_crusade_status(sX, sY, 40, locationBuf);
	}
	else put_crusade_status(sX, sY, 40, DRAW_DIALOGBOX_SOLDIER2);

	draw_button(btn_left, sX + 20, sY + 340, 15, 1);
	draw_button(btn_right, sX + 244, sY + 340, 18, 4);

	if (mouse_in(btn_left))
		draw_mouse_hint(DRAW_DIALOGBOX_SOLDIER3);
	else if (mouse_in(btn_right))
		draw_mouse_hint(DRAW_DIALOGBOX_SOLDIER4);
}

void DialogBox_Soldier::draw_teleport(short sX, short sY)
{
	put_crusade_status(sX, sY, 40, DRAW_DIALOGBOX_SOLDIER5);

	draw_button(btn_left, sX + 20, sY + 340, 15, 1);
	draw_button(btn_middle, sX + 194, sY + 340, 19, 20);
	draw_button(btn_right, sX + 244, sY + 340, 18, 4);

	if (mouse_in(btn_left))
		draw_mouse_hint(DRAW_DIALOGBOX_SOLDIER6);
	else if (mouse_in(btn_middle))
		draw_mouse_hint(DRAW_DIALOGBOX_SOLDIER7);
	else if (mouse_in(btn_right))
		draw_mouse_hint(DRAW_DIALOGBOX_SOLDIER8);
}

void DialogBox_Soldier::draw_map(short sX, short sY)
{
	const hb::client::crusade_map::map_view view = hb::client::crusade_map::status_map_view(m_game->m_status_map_name);
	if (view.size_x != 0)
	{
		draw_map_markers(sX, sY, view);
	}
	if (view.size_x > 0 && view.size_y > 0 && mouse_in(area_map))
	{
		draw_map_readout(sX, sY, view);
	}
}

void DialogBox_Soldier::draw_map_markers(short sX, short sY, const hb::client::crusade_map::map_view& view)
{
	clip_content(sX, sY, kit_layout::crusade_map);   // the markers
	for (int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++)
		if (m_game->on_game()->m_crusade_structure_info[i].type == 42)
		{
			draw_structure(sX, sY, view, i);
		}
	if (teleport_manager::get().get_loc_x() != -1)
	{
		const hb::client::kit_point at = hb::client::crusade_map::to_map(view, teleport_manager::get().get_loc_x(), teleport_manager::get().get_loc_y());
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 42, false, true);
	}
	if (m_game->m_map_name == "middleland")
	{
		const hb::client::kit_point at = hb::client::crusade_map::to_map(view, player().m_player_x, player().m_player_y);
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 43);
	}
}

void DialogBox_Soldier::draw_structure(short sX, short sY, const hb::client::crusade_map::map_view& view, int i)
{
	const hb::client::kit_point at = hb::client::crusade_map::to_map(view, m_game->on_game()->m_crusade_structure_info[i].x, m_game->on_game()->m_crusade_structure_info[i].y);
	switch (m_game->on_game()->m_crusade_structure_info[i].type) {
	case 42:
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 40);
		break;
	}
}

void DialogBox_Soldier::draw_map_readout(short sX, short sY, const hb::client::crusade_map::map_view& view)
{
	const short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	const short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	double v1, v2, v3;
	int tX, tY;
	v1 = static_cast<double>(mouse_x - (sX + 15));
	v2 = static_cast<double>(view.map_x);
	v3 = (v2 * v1) / view.size_x;
	tX = static_cast<int>(v3);
	v1 = static_cast<double>(mouse_y - (sY + 60));
	v2 = static_cast<double>(view.map_y);
	v3 = (v2 * v1) / view.size_y;
	tY = static_cast<int>(v3);
	if (tX < 30) tX = 30;
	if (tY < 30) tY = 30;
	if (tX > view.map_x - 30) tX = view.map_x - 30;
	if (tY > view.map_y - 30) tY = view.map_y - 30;
	std::string coordBuf;
	coordBuf = std::format("{},{}", tX, tY);
	const frame_layer layer(*this);   // the readout follows the mouse past the map's edge
	hb::shared::text::draw_text(GameFont::SprFont3_2, mouse_x + 10, mouse_y - 10, coordBuf.c_str(), hb::shared::text::TextStyle::with_two_point_shadow(GameColors::Yellow4x));
}

void DialogBox_Soldier::draw_button(const ui_rect& area, int x, int y, int hover_frame, int frame)
{
	if (mouse_in(area))
		m_game->m_sprite[InterfaceNdCrusade]->draw(x, y, hover_frame);
	else m_game->m_sprite[InterfaceNdCrusade]->draw(x, y, frame);
}

bool DialogBox_Soldier::on_click()
{
	if (m_game->on_game()->m_is_crusade_mode == false) return false;

	switch (m_mode) {
	case mode::overview: click_overview(); break;
	case mode::teleport: click_teleport(); break;
	}
	return false;
}

void DialogBox_Soldier::click_overview()
{
	if (mouse_in(btn_left))
	{
		if (teleport_manager::get().get_loc_x() == -1)
		{
			hb::client::set_top_msg(m_game, m_game->m_game_msg_list[15].c_str(), 5);
		}
		else if (m_game->m_map_name == teleport_manager::get().get_map_name())
		{
			hb::client::set_top_msg(m_game, m_game->m_game_msg_list[16].c_str(), 5);
		}
		else
		{
			m_mode = mode::teleport;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		}
	}
	if (mouse_in(btn_right))
	{
		open_help(803);
	}
}

void DialogBox_Soldier::click_teleport()
{
	if (mouse_in(btn_tp_wide))
	{
		// Guild teleport waits for the guild rebuild (d-071)
		disable_dialog_box(DialogBoxId::CrusadeSoldier);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_middle))
	{
		m_mode = mode::overview;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_right))
	{
		open_help(804);
	}
}

void DialogBox_Soldier::open_help(int text_id)
{
	disable_dialog_box(DialogBoxId::Text);
	enable_dialog_box(DialogBoxId::Text, text_id, 0, 0);
	audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
}
