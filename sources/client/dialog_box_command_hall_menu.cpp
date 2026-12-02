#include "dialog_box_command_hall_menu.h"
#include "game.h"
#include "teleport_manager.h"
#include "map_names.h"
#include "lan_eng.h"
#include "localization.h"
#include "global_def.h"
#include "sprite_id.h"
#include "net_messages.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include <format>
#include <string>
#include "input.h"
#include "packet/shared_packets.h"
#include "packet_send_helpers.h"
#include "screen_on_game.h"
#include "audio_manager.h"


using namespace hb::shared::net;
using namespace hb::client::sprite_id;
DialogBox_CommandHallMenu::DialogBox_CommandHallMenu(CGame* game)
	: IDialogBox(DialogBoxId::CommandHallMenu, game)
{
	set_default_rect(497 , 57 , 258, 339);
}

void DialogBox_CommandHallMenu::on_draw()
{
	short sX = m_x;
	short sY = m_y;
	short size_x = m_size_x;
	draw_tall_frame(tall_frame::rivet, sX, sY);

	switch (m_mode) {
	case mode::main_menu: draw_main_menu(sX, sY, size_x); break;
	case mode::teleport: draw_teleport(sX, sY, size_x); break;
	case mode::hire_soldier: draw_hire_soldier(sX, sY, size_x); break;
	case mode::take_flag: draw_take_flag(sX, sY, size_x); break;
	case mode::tutelary_angel: draw_tutelary_angel(sX, sY, size_x); break;
	}
}

void DialogBox_CommandHallMenu::draw_main_menu(short sX, short sY, short size_x)
{
	draw_link(link_1, sX, sY + 70, size_x, "Teleport to Battle Field");
	draw_link(link_2, sX, sY + 95, size_x, "Hire a soldier");
	draw_link(link_3, sX, sY + 120, size_x, "Taking Flags");
	draw_link(link_4, sX, sY + 145, size_x, "Receive a Tutelary Angel");
}

void DialogBox_CommandHallMenu::draw_teleport(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (teleport_manager::get().get_map_count() > 0)
	{
		std::string teleportBuf;
		hb::shared::text::draw_text(GameFont::Default, sX + 35, sY + 250, hb::client::tr("ui.cityhall.civilian.restricted_areas"), hb::client::dialog_text::style(hb::client::dialog_text::role::label));
		for (int i = 0; i < teleport_manager::get().get_map_count(); i++)
		{
			teleportBuf = hb::client::tr("ui.cityhall.teleport.destination_quote",
				{{"map_name", std::format("{}", hb::client::map_names::get_official_map(m_game, teleport_manager::get().get_list()[i].mapname).name)},
				 {"gold_cost", std::format("{}", teleport_manager::get().get_list()[i].cost)}});
			if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + 130 + i * 15) && (mouse_y <= sY + 144 + i * 15))
				put_aligned_string(sX, sX + size_x, sY + 130 + i * 15, teleportBuf.c_str(), hb::client::dialog_text::role::button_hover);
			else put_aligned_string(sX, sX + size_x, sY + 130 + i * 15, teleportBuf.c_str(), hb::client::dialog_text::role::button);
		}
	}
	else if (teleport_manager::get().get_map_count() == -1)
	{
		put_aligned_string(sX, sX + size_x, sY + 125, hb::client::tr("ui.cityhall.teleport.searching.line_1"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + 150, hb::client::tr("ui.cityhall.teleport.searching.line_2"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + 175, hb::client::tr("ui.cityhall.teleport.searching.line_3"), hb::client::dialog_text::role::label);
	}
	else
	{
		put_aligned_string(sX, sX + size_x, sY + 175, hb::client::tr("ui.cityhall.teleport.no_destination"), hb::client::dialog_text::role::label);
	}
}

void DialogBox_CommandHallMenu::draw_hire_soldier(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 45, "You will hire a soldier by summon points", hb::client::dialog_text::role::value);
	draw_hire(link_1, sX, sY + 70, size_x, 2000, "Sorceress             2000 Point");
	draw_hire(link_2, sX, sY + 95, size_x, 3000, "Ancient Temple Knight 3000 Point");
	draw_hire(link_3, sX, sY + 120, size_x, 1500, "Elf Master            1500 Point");
	draw_hire(link_4, sX, sY + 145, size_x, 3000, "Dark Shadow Knight    3000 Point");
	draw_hire(link_5, sX, sY + 170, size_x, 4000, "Heavy Battle Tank     4000 Point");
	draw_hire(link_6, sX, sY + 195, size_x, 3000, "Barbarian             3000 Point");

	put_aligned_string(sX, sX + size_x, sY + 220, "You should join a guild to hire soldiers.", hb::client::dialog_text::role::button);
	put_aligned_string(sX, sX + size_x, sY + 250, std::format("Summon points : {}", player().m_construction_point), hb::client::dialog_text::role::value);
	put_aligned_string(sX, sX + size_x, sY + 280, "Maximum summon points : 12000.", hb::client::dialog_text::role::label);
	put_aligned_string(sX, sX + size_x, sY + 300, "Maximum hiring number : 5 ", hb::client::dialog_text::role::label);
}

void DialogBox_CommandHallMenu::draw_take_flag(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 45, "You may acquire Flags with EK points.", hb::client::dialog_text::role::button);
	put_aligned_string(sX, sX + size_x, sY + 70, "Price is 10 EK per Flag.", hb::client::dialog_text::role::button);
	draw_link(link_take_flag, sX, sY + 140, size_x, "Take a Flag");
}

void DialogBox_CommandHallMenu::draw_tutelary_angel(short sX, short sY, short size_x)
{
	put_aligned_string(sX, sX + size_x, sY + 45, "5 majestic points will be deducted", hb::client::dialog_text::role::button);
	put_wrapped_string(sX, sX + size_x, sY + 80, "upon receiving the Pendant of Tutelary Angel.", hb::client::dialog_text::role::button);
	put_wrapped_string(sX, sX + size_x, sY + 105, "Would you like to receive the Tutelary Angel?", hb::client::dialog_text::role::button);
	auto angelBuf = hb::client::tr("ui.item_upgrade.points_available", {{"points", std::format("{}", m_game->on_game()->m_gizon_item_upgrade_left)}});
	put_aligned_string(sX, sX + size_x, sY + 140, angelBuf.c_str(), hb::client::dialog_text::role::value);

	draw_angel(link_angel_str, sX, sY + 175, size_x, "Tutelary Angel (STR) will be given out.");
	draw_angel(link_angel_dex, sX, sY + 200, size_x, "Tutelary Angel (DEX) will be given out.");
	draw_angel(link_angel_int, sX, sY + 225, size_x, "Tutelary Angel (INT) will be given out.");
	draw_angel(link_angel_mag, sX, sY + 250, size_x, "Tutelary Angel (MAG) will be given out.");
}

void DialogBox_CommandHallMenu::draw_link(const ui_rect& area, short sX, int y, short size_x, std::string_view text)
{
	if (mouse_in(area))
		put_aligned_string(sX, sX + size_x, y, text, hb::client::dialog_text::role::button_hover);
	else put_aligned_string(sX, sX + size_x, y, text, hb::client::dialog_text::role::button);
}

void DialogBox_CommandHallMenu::draw_hire(const ui_rect& area, short sX, int y, short size_x, int cost, std::string_view text)
{
	if ((player().m_construction_point >= cost) && (m_game->on_game()->m_is_crusade_mode == false))
	{
		draw_link(area, sX, y, size_x, text);
	}
	else put_aligned_string(sX, sX + size_x, y, text, hb::client::dialog_text::role::disabled);
}

void DialogBox_CommandHallMenu::draw_angel(const ui_rect& area, short sX, int y, short size_x, std::string_view text)
{
	if (mouse_in(area) && (m_game->on_game()->m_gizon_item_upgrade_left > 4))
		put_aligned_string(sX, sX + size_x, y, text, hb::client::dialog_text::role::button_hover);
	else put_aligned_string(sX, sX + size_x, y, text, hb::client::dialog_text::role::button);
}

bool DialogBox_CommandHallMenu::on_click()
{
	switch (m_mode) {
	case mode::main_menu: return click_main_menu();
	case mode::teleport: return click_teleport();
	case mode::hire_soldier: click_hire_soldier(); break;
	case mode::take_flag: click_take_flag(); break;
	case mode::tutelary_angel: click_tutelary_angel(); break;
	}
	return false;
}

bool DialogBox_CommandHallMenu::click_main_menu()
{
	if (mouse_in(link_1))
	{
		m_mode = mode::teleport;
		teleport_manager::get().set_map_count(-1);
		{
		hb::net::PacketRequestHeaderOnly req{};
		req.header.msg_id = MsgId::RequestHeldenianTpList;
		req.header.msg_type = 0;
		send_game_packet(req);
	}
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}
	if (mouse_in(link_2))
	{
		m_mode = mode::hire_soldier;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}
	if (mouse_in(link_3))
	{
		m_mode = mode::take_flag;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}
	if (mouse_in(link_4))
	{
		m_mode = mode::tutelary_angel;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}
	return false;
}

bool DialogBox_CommandHallMenu::click_teleport()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX, sY;
	sX = m_x;
	sY = m_y;

	if (teleport_manager::get().get_map_count() > 0)
	{
		for (int i = 0; i < teleport_manager::get().get_map_count(); i++)
		{
			if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + 130 + i * 15) && (mouse_y <= sY + 144 + i * 15))
			{
				disable_dialog_box(DialogBoxId::CommandHallMenu);
				return false;
			}
		}
	}
	return false;
}

void DialogBox_CommandHallMenu::click_hire_soldier()
{
	click_hire(link_1, 2000);
	click_hire(link_2, 3000);
	click_hire(link_3, 1500);
	click_hire(link_4, 3000);
	click_hire(link_5, 4000);
	click_hire(link_6, 3000);
}

void DialogBox_CommandHallMenu::click_take_flag()
{
	if (mouse_in(link_take_flag)
		&& (player().m_enemy_kill_count >= 3))
	{
		send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::ReqGetOccupyFlag));
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
}

void DialogBox_CommandHallMenu::click_tutelary_angel()
{
	click_angel(link_angel_str, 1);
	click_angel(link_angel_dex, 2);
	click_angel(link_angel_int, 3);
	click_angel(link_angel_mag, 4);
}

void DialogBox_CommandHallMenu::click_hire(const ui_rect& area, int cost)
{
	if (mouse_in(area)
		&& (player().m_construction_point >= cost) && (m_game->on_game()->m_is_crusade_mode == false))
	{
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
}

void DialogBox_CommandHallMenu::click_angel(const ui_rect& area, uint8_t angel_id)
{
	if (mouse_in(area)
		&& (m_game->on_game()->m_gizon_item_upgrade_left >= 5))
	{
		{
			hb::net::PacketRequestAngelPendant req{};
			req.header.msg_id = MsgId::RequestAngel;
			req.header.msg_type = 0;
			req.angel_id = angel_id;
			send_game_packet(req);
		}
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}
}
