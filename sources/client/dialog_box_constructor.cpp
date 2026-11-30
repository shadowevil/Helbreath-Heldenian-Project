#include "dialog_box_constructor.h"
#include "dialog_box_commander.h"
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
DialogBox_Constructor::DialogBox_Constructor(CGame* game)
	: IDialogBox(DialogBoxId::CrusadeConstructor, game)
{
	set_default_rect(20 , 20 , 310, 386);
}

void DialogBox_Constructor::on_update()
{
	uint32_t time = GameClock::get_time_ms();
	if ((time - m_game->on_game()->m_commander_command_requested_time) > 1000 * 10)
	{
		NetworkMessageHandlers::request_map_status(m_game, "middleland", 1);
		m_game->on_game()->m_commander_command_requested_time = time;
	}
}

void DialogBox_Constructor::on_draw()
{
	short sX = m_x;
	short sY = m_y;

	draw_crusade_frame(16, sX, sY, config_manager::get().is_dialog_transparency_enabled());   // "Constructor Menu"

	switch (m_mode) {
	case mode::main: draw_main(sX, sY); break;
	case mode::select_building: draw_select_building(sX, sY); break;
	case mode::teleport: draw_teleport(sX, sY); break;
	}

	switch (m_mode) {
	case mode::main:
	case mode::teleport:
		draw_map(sX, sY);
		break;
	default:
		break;
	}
}

void DialogBox_Constructor::draw_main(short sX, short sY)
{
	if (player().m_construct_loc_x != -1)
	{
		std::string locationBuf;
		locationBuf = std::format(DRAW_DIALOGBOX_CONSTRUCTOR1, hb::client::map_names::get_official_map(m_game, m_game->m_construct_map_name).name, player().m_construct_loc_x, player().m_construct_loc_y);
		put_crusade_status(sX, sY, 40, locationBuf);
	}
	else put_crusade_status(sX, sY, 40, DRAW_DIALOGBOX_CONSTRUCTOR2);

	draw_new_dialog_box(InterfaceNdCrusade, sX, sY, 21, false, config_manager::get().is_dialog_transparency_enabled());

	draw_button(btn_construct, sX + 20, sY + 340, 24, 30);
	draw_button(btn_set_tp, sX + 70, sY + 340, 15, 1);
	draw_button(btn_help_main, sX + 244, sY + 340, 18, 4);

	if (mouse_in(btn_construct))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR3);
	else if (mouse_in(btn_set_tp))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR4);
	else if (mouse_in(btn_help_main))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR5);
}

void DialogBox_Constructor::draw_select_building(short sX, short sY)
{
	put_crusade_status(sX, sY, 40, DRAW_DIALOGBOX_CONSTRUCTOR6);
	put_aligned_string(sX, sX + 323, sY + 80, DRAW_DIALOGBOX_CONSTRUCTOR7, GameColors::UIBlack);
	put_aligned_string(sX, sX + 323, sY + 95, DRAW_DIALOGBOX_CONSTRUCTOR8, GameColors::UIBlack);
	put_aligned_string(sX, sX + 323, sY + 110, DRAW_DIALOGBOX_CONSTRUCTOR9, GameColors::UIBlack);
	put_aligned_string(sX, sX + 323, sY + 125, DRAW_DIALOGBOX_CONSTRUCTOR10, GameColors::UIBlack);
	put_aligned_string(sX, sX + 323, sY + 140, DRAW_DIALOGBOX_CONSTRUCTOR11, GameColors::UIBlack);
	put_aligned_string(sX, sX + 323, sY + 155, DRAW_DIALOGBOX_CONSTRUCTOR12, GameColors::UIBlack);

	draw_button(btn_building_1, sX + 20, sY + 220, 27, 33);
	draw_button(btn_building_2, sX + 70, sY + 220, 28, 34);
	draw_button(btn_building_3, sX + 120, sY + 220, 26, 32);
	draw_button(btn_building_4, sX + 170, sY + 220, 25, 31);
	draw_button(btn_back_build, sX + 194, sY + 322, 19, 20);
	draw_button(btn_help_build, sX + 244, sY + 322, 18, 4);

	if (mouse_in(btn_building_1))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR13);
	else if (mouse_in(btn_building_2))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR14);
	else if (mouse_in(btn_building_3))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR15);
	else if (mouse_in(btn_building_4))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR16);
	else if (mouse_in(btn_back_build))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR17);
	else if (mouse_in(btn_help_build))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR18);
}

void DialogBox_Constructor::draw_teleport(short sX, short sY)
{
	put_crusade_status(sX, sY, 40, DRAW_DIALOGBOX_CONSTRUCTOR19);
	draw_new_dialog_box(InterfaceNdCrusade, sX, sY, 21, false, config_manager::get().is_dialog_transparency_enabled());

	draw_button(btn_set_tp, sX + 70, sY + 340, 15, 1);
	draw_button(btn_back_tp, sX + 194, sY + 340, 19, 20);
	draw_button(btn_help_main, sX + 244, sY + 340, 18, 4);

	if (mouse_in(btn_set_tp))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR20);
	else if (mouse_in(btn_back_tp))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR21);
	else if (mouse_in(btn_help_main))
		draw_mouse_hint(DRAW_DIALOGBOX_CONSTRUCTOR22);
}

DialogBox_Constructor::map_view DialogBox_Constructor::status_map_view() const
{
	map_view view;
	view.size_x = 0;
	view.size_y = 0;
	view.map_x = 0;
	view.map_y = 0;
	if (m_game->m_status_map_name == "aresden")
	{
		view.size_x = 250;
		view.size_y = 250;
	}
	else if (m_game->m_status_map_name == "elvine")
	{
		view.size_x = 250;
		view.size_y = 250;
	}
	else if (m_game->m_status_map_name == "middleland")
	{
		view.size_x = 279;
		view.size_y = 280;
		view.map_x = 524;
		view.map_y = 524;
	}
	return view;
}

hb::client::kit_point DialogBox_Constructor::to_map(const map_view& view, int x, int y)
{
	double v1, v2, v3;
	int tX, tY;
	v1 = static_cast<double>(view.map_x);
	v2 = static_cast<double>(x);
	v3 = (v2 * static_cast<double>(view.size_x)) / v1;
	tX = static_cast<int>(v3);
	v1 = static_cast<double>(view.map_y);
	v2 = static_cast<double>(y);
	v3 = (v2 * static_cast<double>(view.size_y)) / v1;
	tY = static_cast<int>(v3);
	return {tX, tY};
}

void DialogBox_Constructor::draw_map(short sX, short sY)
{
	const map_view view = status_map_view();
	if (view.size_x != 0)
	{
		draw_map_markers(sX, sY, view);
	}
	if (view.size_x > 0 && view.size_y > 0 && mouse_in(area_map))
	{
		draw_map_readout(sX, sY, view);
	}
}

void DialogBox_Constructor::draw_map_markers(short sX, short sY, const map_view& view)
{
	clip_content(sX, sY, kit_layout::crusade_map);   // the markers
	for (int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++)
		if (m_game->on_game()->m_crusade_structure_info[i].type == 42)
		{
			draw_structure(sX, sY, view, i);
		}
	if (teleport_manager::get().get_loc_x() != -1)
	{
		const hb::client::kit_point at = to_map(view, teleport_manager::get().get_loc_x(), teleport_manager::get().get_loc_y());
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 42, false, true);
	}
	if ((m_mode != mode::teleport) && (player().m_construct_loc_x != -1))
	{
		const hb::client::kit_point at = to_map(view, player().m_construct_loc_x, player().m_construct_loc_y);
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 41, false, true);
	}
	if (m_game->m_map_name == "middleland")
	{
		const hb::client::kit_point at = to_map(view, player().m_player_x, player().m_player_y);
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 43);
	}
}

void DialogBox_Constructor::draw_structure(short sX, short sY, const map_view& view, int i)
{
	const hb::client::kit_point at = to_map(view, m_game->on_game()->m_crusade_structure_info[i].x, m_game->on_game()->m_crusade_structure_info[i].y);
	switch (m_game->on_game()->m_crusade_structure_info[i].type) {
	case 42:
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 40);
		break;
	}
}

void DialogBox_Constructor::draw_map_readout(short sX, short sY, const map_view& view)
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

void DialogBox_Constructor::draw_button(const ui_rect& area, int x, int y, int hover_frame, int frame)
{
	if (mouse_in(area))
		m_game->m_sprite[InterfaceNdCrusade]->draw(x, y, hover_frame);
	else m_game->m_sprite[InterfaceNdCrusade]->draw(x, y, frame);
}

bool DialogBox_Constructor::on_click()
{
	if (m_game->on_game()->m_is_crusade_mode == false) return false;

	switch (m_mode) {
	case mode::main: click_main(); break;
	case mode::select_building: click_select_building(); break;
	case mode::teleport: click_teleport(); break;
	}
	return false;
}

void DialogBox_Constructor::click_main()
{
	if (mouse_in(btn_construct))
	{
		if (player().m_construct_loc_x == -1)
		{
			hb::client::set_top_msg(m_game, m_game->m_game_msg_list[14].c_str(), 5);
		}
		else
		{
			m_mode = mode::select_building;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		}
	}
	else if (mouse_in(btn_set_tp))
	{
		if (teleport_manager::get().get_loc_x() == -1)
		{
			if (!m_game->m_game_msg_list[15].empty()) hb::client::set_top_msg(m_game, m_game->m_game_msg_list[15].c_str(), 5);
		}
		else if (m_game->m_map_name == teleport_manager::get().get_map_name())
		{
			if (!m_game->m_game_msg_list[16].empty()) hb::client::set_top_msg(m_game, m_game->m_game_msg_list[16].c_str(), 5);
		}
		else
		{
			m_mode = mode::teleport;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		}
	}
	else if (mouse_in(btn_help_main))
	{
		open_help(805);
	}
}

void DialogBox_Constructor::click_select_building()
{
	click_building(btn_building_1, 38);
	click_building(btn_building_2, 39);
	click_building(btn_building_3, 36);
	click_building(btn_building_4, 37);

	if (mouse_in(btn_back_build))
	{
		m_mode = mode::main;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_help_build))
	{
		open_help(806);
	}
}

void DialogBox_Constructor::click_teleport()
{
	if (mouse_in(btn_set_tp))
	{
		// Guild teleport waits for the guild rebuild (d-071)
		disable_dialog_box(DialogBoxId::CrusadeConstructor);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_back_tp))
	{
		m_mode = mode::main;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_help_main))
	{
		open_help(807);
	}
}

void DialogBox_Constructor::open_help(int text_id)
{
	disable_dialog_box(DialogBoxId::Text);
	enable_dialog_box(DialogBoxId::Text, text_id, 0, 0);
	audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
}

void DialogBox_Constructor::click_building(const ui_rect& area, int16_t unit_type)
{
	if (mouse_in(area))
	{
		{
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestSummonWarUnit>(CommonType::SummonWarUnit);
			pkt.unit_type = unit_type;
			pkt.guard_mode = static_cast<uint8_t>(m_game->get_dialog_box_manager().get_dialog_as<DialogBox_Commander>(DialogBoxId::CrusadeCommander)->m_selected_faction);
			send_game_packet(pkt);
		}
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		disable_dialog_box(DialogBoxId::CrusadeConstructor);
	}
}

namespace hb::client
{
	void cannot_construct(CGame* game, int code)
	{
		std::string G_cTxt;
		switch (code) {
		case 1: //
			hb::client::set_top_msg(game, game->m_game_msg_list[18].c_str(), 5);
			break;

		case 2: //
			G_cTxt = std::format("{} XY({}, {})", game->m_game_msg_list[19], game->m_player->m_construct_loc_x, game->m_player->m_construct_loc_y);
			hb::client::set_top_msg(game, G_cTxt.c_str(), 5);
			break;

		case 3: //
			hb::client::set_top_msg(game, game->m_game_msg_list[20].c_str(), 5);
			break;
		case 4: //
			hb::client::set_top_msg(game, game->m_game_msg_list[20].c_str(), 5);
			break;

		}
	}
}
