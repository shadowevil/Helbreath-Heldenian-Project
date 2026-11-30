#include "dialog_box_commander.h"
#include "game.h"
#include "network_message_manager.h"
#include "teleport_manager.h"
#include "lan_eng.h"
#include "global_def.h"
#include "sprite_id.h"
#include "config_manager.h"
#include "net_messages.h"
#include "packet_send_helpers.h"

#include "game_fonts.h"
#include "text_lib_ext.h"
#include <format>
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"

using namespace hb::shared::net;
using namespace hb::client::sprite_id;
DialogBox_Commander::DialogBox_Commander(CGame* game)
	: IDialogBox(DialogBoxId::CrusadeCommander, game)
{
	set_default_rect(20 , 20 , 310, 386);
	m_can_close_on_right_click = false;
}

void DialogBox_Commander::on_update()
{
	uint32_t time = GameClock::get_time_ms();
	if ((time - m_game->on_game()->m_commander_command_requested_time) > 1000 * 10)
	{
		NetworkMessageHandlers::request_map_status(m_game, "middleland", 3);
		NetworkMessageHandlers::request_map_status(m_game, "middleland", 1);
		m_game->on_game()->m_commander_command_requested_time = time;
	}
}

void DialogBox_Commander::on_draw()
{
	short sX = m_x;
	short sY = m_y;

	draw_crusade_frame(15, sX, sY, config_manager::get().is_dialog_transparency_enabled());   // "Commander Menu"

	switch (m_mode) {
	case mode::main: draw_main(sX, sY); break;
	case mode::set_tp: draw_set_tp(sX, sY); break;
	case mode::use_tp: draw_use_tp(sX, sY); break;
	case mode::summon: draw_summon(sX, sY); break;
	case mode::set_construct: draw_set_construct(sX, sY); break;
	}

	switch (m_mode) {
	case mode::main:
	case mode::set_tp:
	case mode::use_tp:
	case mode::set_construct:
		draw_map(sX, sY);
		break;
	}
}

void DialogBox_Commander::draw_main(short sX, short sY)
{
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20, sY + 340, 3);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 50, sY + 340, 1);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 100, sY + 340, 2);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 150, sY + 340, 30);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 150 + 74, sY + 340, 4);
	put_crusade_status(sX, sY, 37, DRAW_DIALOGBOX_COMMANDER1);

	if (mouse_in(btn_set_tp))
	{
		draw_button_hover(sX + 20, sY + 340, 17, DRAW_DIALOGBOX_COMMANDER2);
	}
	else if (mouse_in(btn_use_tp))
	{
		draw_button_hover(sX + 20 + 50, sY + 340, 15, DRAW_DIALOGBOX_COMMANDER3);
	}
	else if (mouse_in(btn_summon))
	{
		draw_button_hover(sX + 20 + 100, sY + 340, 16, DRAW_DIALOGBOX_COMMANDER4);
	}
	else if (mouse_in(btn_set_construct))
	{
		draw_button_hover(sX + 20 + 150, sY + 340, 24, DRAW_DIALOGBOX_COMMANDER5);
	}
	else if (mouse_in(btn_help))
	{
		draw_button_hover(sX + 20 + 150 + 74, sY + 340, 18, DRAW_DIALOGBOX_COMMANDER6);
	}
	draw_new_dialog_box(InterfaceNdCrusade, sX, sY, 21, false, config_manager::get().is_dialog_transparency_enabled());
}

void DialogBox_Commander::draw_set_tp(short sX, short sY)
{
	const short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	const short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 100 + 74, sY + 340, 20);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 150 + 74, sY + 340, 4);
	put_crusade_status(sX, sY, 40, DRAW_DIALOGBOX_COMMANDER7);

	if (mouse_in(btn_back))
	{
		draw_button_hover(sX + 20 + 100 + 74, sY + 340, 19, DRAW_DIALOGBOX_COMMANDER8);
	}
	else if (mouse_in(btn_help))
	{
		draw_button_hover(sX + 20 + 150 + 74, sY + 340, 18, DRAW_DIALOGBOX_COMMANDER9);
	}
	draw_new_dialog_box(InterfaceNdCrusade, sX, sY, 21, false, config_manager::get().is_dialog_transparency_enabled());

	if (mouse_in(area_map))
	{
		clip_content(sX, sY, kit_layout::crusade_map);
		draw_new_dialog_box(InterfaceNdCrusade, mouse_x, mouse_y, 42, false, true);
	}
}

void DialogBox_Commander::draw_use_tp(short sX, short sY)
{
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 50, sY + 340, 1);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 100 + 74, sY + 340, 20);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 150 + 74, sY + 340, 4);
	put_crusade_status(sX, sY, 40, DRAW_DIALOGBOX_COMMANDER10);

	if (mouse_in(btn_use_tp))
	{
		draw_button_hover(sX + 20 + 50, sY + 340, 15, DRAW_DIALOGBOX_COMMANDER11);
	}
	else if (mouse_in(btn_back))
	{
		draw_button_hover(sX + 20 + 100 + 74, sY + 340, 19, DRAW_DIALOGBOX_COMMANDER12);
	}
	else if (mouse_in(btn_help))
	{
		draw_button_hover(sX + 20 + 150 + 74, sY + 340, 18, DRAW_DIALOGBOX_COMMANDER13);
	}
	draw_new_dialog_box(InterfaceNdCrusade, sX, sY, 21, false, config_manager::get().is_dialog_transparency_enabled());
}

void DialogBox_Commander::draw_summon(short sX, short sY)
{
	draw_summon_icons(sX, sY);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 100 + 74, sY + 340, 20);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 150 + 74, sY + 340, 4);

	put_crusade_status(sX, sY, 40, DRAW_DIALOGBOX_COMMANDER14);

	auto pointsBuf = std::format("{} {}", DRAW_DIALOGBOX_COMMANDER15, player().m_construction_point);
	put_aligned_string(sX, sX + 323, sY + 190, pointsBuf.c_str(), GameColors::UIBlack);

	if ((player().m_citizen == true) && (player().m_aresden == true))
	{
		draw_summon_hover_aresden(sX, sY);
	}
	else if ((player().m_citizen == true) && (player().m_aresden == false))
	{
		draw_summon_hover_elvine(sX, sY);
	}
	draw_summon_text(sX, sY);
}

void DialogBox_Commander::draw_summon_icons(short sX, short sY)
{
	if ((player().m_citizen == true) && (player().m_aresden == true))
	{
		m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20, sY + 220, 6);
		m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 50, sY + 220, 5);
		m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 100, sY + 220, 7);
		m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 150, sY + 220, 35);
	}
	else if ((player().m_citizen == true) && (player().m_aresden == false))
	{
		m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20, sY + 220, 9);
		m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 50, sY + 220, 8);
		m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 100, sY + 220, 7);
		m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 150, sY + 220, 35);
	}
}

void DialogBox_Commander::draw_summon_hover_aresden(short sX, short sY)
{
	if (mouse_in(btn_unit_1))
	{
		draw_unit_hover(sX + 20, sY + 220, 11, 3000, DRAW_DIALOGBOX_COMMANDER16, DRAW_DIALOGBOX_COMMANDER17);
	}
	else if (mouse_in(btn_unit_2))
	{
		draw_unit_hover(sX + 20 + 50, sY + 220, 10, 2000, DRAW_DIALOGBOX_COMMANDER18, DRAW_DIALOGBOX_COMMANDER19);
	}
	else if (mouse_in(btn_unit_3))
	{
		draw_unit_hover(sX + 20 + 100, sY + 220, 12, 1000, DRAW_DIALOGBOX_COMMANDER20, DRAW_DIALOGBOX_COMMANDER21);
	}
	else if (mouse_in(btn_unit_4))
	{
		draw_unit_hover(sX + 20 + 150, sY + 220, 29, 5000, DRAW_DIALOGBOX_COMMANDER22, DRAW_DIALOGBOX_COMMANDER23);
	}
	else if (mouse_in(link_faction_1))
	{
		draw_mouse_hint(DRAW_DIALOGBOX_COMMANDER24);
	}
	else if (mouse_in(link_faction_2))
	{
		draw_mouse_hint(DRAW_DIALOGBOX_COMMANDER25);
	}
	else if (mouse_in(btn_back))
	{
		draw_button_hover(sX + 20 + 100 + 74, sY + 340, 19, DRAW_DIALOGBOX_COMMANDER26);
	}
	else if (mouse_in(btn_help))
	{
		draw_button_hover(sX + 20 + 150 + 74, sY + 340, 18, DRAW_DIALOGBOX_COMMANDER27);
	}
}

void DialogBox_Commander::draw_summon_hover_elvine(short sX, short sY)
{
	if (mouse_in(btn_unit_1))
	{
		draw_unit_hover(sX + 20, sY + 220, 14, 3000, DRAW_DIALOGBOX_COMMANDER28, DRAW_DIALOGBOX_COMMANDER29);
	}
	else if (mouse_in(btn_unit_2))
	{
		draw_unit_hover(sX + 20 + 50, sY + 220, 13, 2000, DRAW_DIALOGBOX_COMMANDER30, DRAW_DIALOGBOX_COMMANDER31);
	}
	else if (mouse_in(btn_unit_3))
	{
		draw_unit_hover(sX + 20 + 100, sY + 220, 12, 1000, DRAW_DIALOGBOX_COMMANDER32, DRAW_DIALOGBOX_COMMANDER33);
	}
	else if (mouse_in(btn_unit_4))
	{
		draw_unit_hover(sX + 20 + 150, sY + 220, 29, 5000, DRAW_DIALOGBOX_COMMANDER34, DRAW_DIALOGBOX_COMMANDER35);
	}
	else if (mouse_in(link_faction_1))
	{
		draw_mouse_hint(DRAW_DIALOGBOX_COMMANDER36);
	}
	else if (mouse_in(link_faction_2))
	{
		draw_mouse_hint(DRAW_DIALOGBOX_COMMANDER37);
	}
	else if (mouse_in(btn_back))
	{
		draw_button_hover(sX + 20 + 100 + 74, sY + 340, 19, DRAW_DIALOGBOX_COMMANDER38);
	}
	else if (mouse_in(btn_help))
	{
		draw_button_hover(sX + 20 + 150 + 74, sY + 340, 18, DRAW_DIALOGBOX_COMMANDER39);
	}
}

void DialogBox_Commander::draw_summon_text(short sX, short sY)
{
	put_aligned_string(sX, sX + 323, sY + 80, DRAW_DIALOGBOX_COMMANDER40, GameColors::UIBlack);
	put_aligned_string(sX, sX + 323, sY + 95, DRAW_DIALOGBOX_COMMANDER41, GameColors::UIBlack);
	put_aligned_string(sX, sX + 323, sY + 110, DRAW_DIALOGBOX_COMMANDER42, GameColors::UIBlack);

	switch (m_selected_faction) {
	case 0:
		put_aligned_string(sX, sX + 323, sY + 140, DRAW_DIALOGBOX_COMMANDER43, GameColors::UIWhite);
		put_aligned_string(sX, sX + 323, sY + 160, DRAW_DIALOGBOX_COMMANDER44, GameColors::UIMagicBlue);
		break;
	case 1:
		put_aligned_string(sX, sX + 323, sY + 140, DRAW_DIALOGBOX_COMMANDER43, GameColors::UIMagicBlue);
		put_aligned_string(sX, sX + 323, sY + 160, DRAW_DIALOGBOX_COMMANDER44, GameColors::UIWhite);
		break;
	}
}

void DialogBox_Commander::draw_set_construct(short sX, short sY)
{
	const short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	const short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 100 + 74, sY + 340, 20);
	m_game->m_sprite[InterfaceNdCrusade]->draw(sX + 20 + 150 + 74, sY + 340, 4);
	put_crusade_status(sX, sY, 40, DRAW_DIALOGBOX_COMMANDER47);

	if (mouse_in(btn_back))
	{
		draw_button_hover(sX + 20 + 100 + 74, sY + 340, 19, DRAW_DIALOGBOX_COMMANDER48);
	}
	else if (mouse_in(btn_help))
	{
		draw_button_hover(sX + 20 + 150 + 74, sY + 340, 18, DRAW_DIALOGBOX_COMMANDER49);
	}
	draw_new_dialog_box(InterfaceNdCrusade, sX, sY, 21);
	if (mouse_in(area_map))
	{
		clip_content(sX, sY, kit_layout::crusade_map);
		draw_new_dialog_box(InterfaceNdCrusade, mouse_x, mouse_y, 41, false, true);
	}
}

DialogBox_Commander::map_view DialogBox_Commander::status_map_view() const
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

hb::client::kit_point DialogBox_Commander::to_map(const map_view& view, int x, int y)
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

void DialogBox_Commander::draw_map(short sX, short sY)
{
	const map_view view = status_map_view();
	if (view.size_x != 0)
	{
		draw_map_markers(sX, sY, view);
	}
	if (m_mode != mode::summon && view.size_x > 0 && view.size_y > 0)
	{
		if (mouse_in(area_map))
		{
			draw_map_readout(sX, sY, view);
		}
	}
}

void DialogBox_Commander::draw_map_markers(short sX, short sY, const map_view& view)
{
	clip_content(sX, sY, kit_layout::crusade_map);   // the markers
	for (int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++)
		if (m_game->on_game()->m_crusade_structure_info[i].type != 0)
		{
			draw_structure(sX, sY, view, i);
		}
	if (teleport_manager::get().get_loc_x() != -1)
	{
		const hb::client::kit_point at = to_map(view, teleport_manager::get().get_loc_x(), teleport_manager::get().get_loc_y());
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 42, false, true);
	}
	if ((m_mode != mode::use_tp) && (player().m_construct_loc_x != -1))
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

void DialogBox_Commander::draw_structure(short sX, short sY, const map_view& view, int i)
{
	const hb::client::kit_point at = to_map(view, m_game->on_game()->m_crusade_structure_info[i].x, m_game->on_game()->m_crusade_structure_info[i].y);
	switch (m_game->on_game()->m_crusade_structure_info[i].type) {
	case 38:
		if (m_game->on_game()->m_crusade_structure_info[i].side == 1)
			draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 39, false, true);
		else draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 37, false, true);
		break;
	case 36:
	case 37:
	case 39:
		if (m_game->on_game()->m_crusade_structure_info[i].side == 1)
			draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 38, false, true);
		else draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 36, false, true);
		break;
	case 42:
		draw_new_dialog_box(InterfaceNdCrusade, sX + at.x + 15, sY + at.y + 60, 40);
		break;
	}
}

void DialogBox_Commander::draw_map_readout(short sX, short sY, const map_view& view)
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
	auto coordBuf = std::format("{},{}", tX, tY);
	const frame_layer layer(*this);   // the readout follows the mouse past the map's edge
	hb::shared::text::draw_text(GameFont::SprFont3_2, mouse_x + 10, mouse_y - 10, coordBuf.c_str(), hb::shared::text::TextStyle::with_two_point_shadow(GameColors::Yellow4x));
}

void DialogBox_Commander::draw_button_hover(int x, int y, int frame, std::string_view hint)
{
	m_game->m_sprite[InterfaceNdCrusade]->draw(x, y, frame);
	draw_mouse_hint(hint);
}

void DialogBox_Commander::draw_unit_hover(int x, int y, int frame, int cost, std::string_view name, std::string_view detail)
{
	if (player().m_construction_point >= cost)
	{
		m_game->m_sprite[InterfaceNdCrusade]->draw(x, y, frame);
	}
	draw_mouse_hint(name);
	draw_mouse_hint(detail, 50);
}

bool DialogBox_Commander::on_click()
{
	if (m_game->on_game()->m_is_crusade_mode == false) return false;

	switch (m_mode) {
	case mode::main: click_main(); break;
	case mode::set_tp: click_set_tp(); break;
	case mode::use_tp: click_use_tp(); break;
	case mode::summon: click_summon(); break;
	case mode::set_construct: click_set_construct(); break;
	}

	return false;
}

void DialogBox_Commander::click_main()
{
	if (mouse_in(btn_set_tp))
	{
		m_mode = mode::set_tp;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	else if (mouse_in(btn_use_tp))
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
			m_mode = mode::use_tp;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		}
	}
	else if (mouse_in(btn_summon))
	{
		m_mode = mode::summon;
		m_selected_faction = 0;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	else if (mouse_in(btn_set_construct))
	{
		m_mode = mode::set_construct;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	else if (mouse_in(btn_help))
	{
		open_help(808);
	}
}

void DialogBox_Commander::click_set_tp()
{
	const short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	const short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX, sY, tX, tY;
	double d1, d2, d3;
	sX = m_x;
	sY = m_y;

	if (mouse_in(area_map))
	{
		d1 = static_cast<double>(mouse_x - (sX + 15));
		d2 = static_cast<double>(524.0f);
		d3 = (d2 * d1) / 279.0f;
		tX = static_cast<int>(d3);
		d1 = static_cast<double>(mouse_y - (sY + 60));
		d2 = static_cast<double>(524.0f);
		d3 = (d2 * d1) / (280.0f);
		tY = static_cast<int>(d3);
		if (tX < 30) tX = 30;
		if (tY < 30) tY = 30;
		if (tX > 494) tX = 494;
		if (tY > 494) tY = 494;
		{
			// Guild teleport location waits for the guild rebuild (d-071)
		}
		m_mode = mode::main;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		NetworkMessageHandlers::request_map_status(m_game, "middleland", 1);
	}
	if (mouse_in(btn_back))
	{
		m_mode = mode::main;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_help))
	{
		open_help(809);
	}
}

void DialogBox_Commander::click_use_tp()
{
	if (mouse_in(btn_use_tp))
	{
		// Guild teleport waits for the guild rebuild (d-071)
		disable_dialog_box(DialogBoxId::CrusadeCommander);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_back))
	{
		m_mode = mode::main;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_help))
	{
		open_help(810);
	}
}

void DialogBox_Commander::click_summon()
{
	if (player().m_aresden == true)
	{
		click_unit(btn_unit_1, 3000, 47);
		click_unit(btn_unit_2, 2000, 46);
		click_unit(btn_unit_3, 1000, 43);
		click_unit(btn_unit_4, 1500, 51);
	}
	else if (player().m_aresden == false)
	{
		click_unit(btn_unit_1, 3000, 45);
		click_unit(btn_unit_2, 2000, 44);
		click_unit(btn_unit_3, 1000, 43);
		click_unit(btn_unit_4, 1500, 51);
	}
	if (mouse_in(link_faction_1))
	{
		m_selected_faction = 0;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(link_faction_2))
	{
		m_selected_faction = 1;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_back))
	{
		m_mode = mode::main;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_help))
	{
		open_help(811);
	}
}

void DialogBox_Commander::click_set_construct()
{
	const short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	const short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX, sY, tX, tY;
	double d1, d2, d3;
	sX = m_x;
	sY = m_y;

	if (mouse_in(area_map))
	{
		d1 = static_cast<double>(mouse_x - (sX + 15));
		d2 = static_cast<double>(524.0);
		d3 = (d2 * d1) / 279.0f;
		tX = static_cast<int>(d3);
		d1 = static_cast<double>(mouse_y - (sY + 60));
		d2 = static_cast<double>(524.0);
		d3 = (d2 * d1) / (280.0);
		tY = static_cast<int>(d3);
		if (tX < 30) tX = 30;
		if (tY < 30) tY = 30;
		if (tX > 494) tX = 494;
		if (tY > 494) tY = 494;
		{
			// Guild construct location waits for the guild rebuild (d-071)
		}
		m_mode = mode::main;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		NetworkMessageHandlers::request_map_status(m_game, "middleland", 1);
	}
	if (mouse_in(btn_back))
	{
		m_mode = mode::main;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
	if (mouse_in(btn_help))
	{
		open_help(812);
	}
}

void DialogBox_Commander::open_help(int text_id)
{
	disable_dialog_box(DialogBoxId::Text);
	enable_dialog_box(DialogBoxId::Text, text_id, 0, 0);
	audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
}

void DialogBox_Commander::click_unit(const ui_rect& area, int cost, int16_t unit_type)
{
	if (mouse_in(area))
	{
		if (player().m_construction_point >= cost)
		{
			{
				auto pkt = hb::net::make_common_request<hb::net::PacketRequestSummonWarUnit>(CommonType::SummonWarUnit);
				pkt.unit_type = unit_type;
				pkt.guard_mode = static_cast<uint8_t>(m_selected_faction);
				send_game_packet(pkt);
			}
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			disable_dialog_box(DialogBoxId::CrusadeCommander);
		}
	}
}
