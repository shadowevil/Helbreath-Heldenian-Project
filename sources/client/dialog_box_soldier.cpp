#include "dialog_box_soldier.h"
#include "game.h"
#include "network_message_manager.h"
#include "teleport_manager.h"
#include "map_names.h"
#include "lan_eng.h"
#include "localization.h"
#include "global_def.h"
#include "sprite_id.h"
#include "config_manager.h"
#include "net_messages.h"
#include "packet_send_helpers.h"

#include "game_fonts.h"
#include "text_lib_ext.h"
#include <initializer_list>
#include <string>
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"

using namespace hb::shared::net;
using namespace hb::client::sprite_id;
DialogBox_Soldier::DialogBox_Soldier(CGame* game)
	: crusade_dialog(DialogBoxId::CrusadeSoldier, game)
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
		const auto map_name = hb::client::map_names::get_display_title(teleport_manager::get().get_map_name());
		const std::string location_x = std::to_string(teleport_manager::get().get_loc_x());
		const std::string location_y = std::to_string(teleport_manager::get().get_loc_y());
		const std::initializer_list<hb::client::localization::value_pair> values{
			{"map_name", map_name}, {"x", location_x}, {"y", location_y}};
		put_crusade_status(sX, sY, 40, hb::client::tr("ui.crusade.soldier.teleport_location", values),
			hb::client::tr("ui.crusade.soldier.teleport_location.compact", values));
	}
	else put_crusade_status(sX, sY, 40, hb::client::tr("ui.crusade.soldier.teleport.position_unset"));

	draw_button(btn_left, sX + 20, sY + 340, 15, 1);
	draw_button(btn_right, sX + 244, sY + 340, 18, 4);

	if (mouse_in(btn_left))
		draw_mouse_hint(hb::client::tr("ui.crusade.soldier.teleport.choose_commander_location"));
	else if (mouse_in(btn_right))
		draw_mouse_hint(hb::client::tr("ui.crusade.soldier.duty_help"));
}

void DialogBox_Soldier::draw_teleport(short sX, short sY)
{
	put_crusade_status(sX, sY, 40, hb::client::tr("ui.crusade.soldier.teleport.selected_commander_location"));

	draw_button(btn_left, sX + 20, sY + 340, 15, 1);
	draw_button(btn_middle, sX + 194, sY + 340, 19, 20);
	draw_button(btn_right, sX + 244, sY + 340, 18, 4);

	if (mouse_in(btn_left))
		draw_mouse_hint(hb::client::tr("ui.crusade.soldier.teleport.confirm"));
	else if (mouse_in(btn_middle))
		draw_mouse_hint(hb::client::tr("ui.crusade.soldier.teleport.back_to_duty"));
	else if (mouse_in(btn_right))
		draw_mouse_hint(hb::client::tr("ui.crusade.soldier.teleport.help"));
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
			draw_mana_stone(sX, sY, view, i);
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
