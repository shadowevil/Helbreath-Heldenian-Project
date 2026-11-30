#include "dialog_box_city_hall_menu.h"
#include "fixed_text.h"
#include "game.h"
#include "panel_kit.h"
#include "teleport_manager.h"
#include "map_names.h"
#include "lan_eng.h"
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
DialogBox_CityHallMenu::DialogBox_CityHallMenu(CGame* game)
	: IDialogBox(DialogBoxId::CityHallMenu, game)
{
	set_default_rect(497 , 57 , 258, 339);
}

void DialogBox_CityHallMenu::on_draw()
{
	short sX = m_x;
	short sY = m_y;
	short size_x = m_size_x;

	draw_tall_frame(tall_frame::rivet, sX, sY, 18);   // "Cityhall Menu"

	switch (m_mode)
	{
	case mode::main_menu:              DrawMode0_MainMenu(sX, sY, size_x); break;
	case mode::citizenship_warning:    DrawMode1_CitizenshipWarning(sX, sY, size_x); break;
	case mode::offering_citizenship:   DrawMode2_OfferingCitizenship(sX, sY, size_x); break;
	case mode::citizenship_success:    DrawMode3_CitizenshipSuccess(sX, sY, size_x); break;
	case mode::citizenship_failed:     DrawMode4_CitizenshipFailed(sX, sY, size_x); break;
	case mode::reward_gold:            DrawMode5_RewardGold(sX, sY, size_x); break;
	case mode::hero_items:             DrawMode7_HeroItems(sX, sY, size_x); break;
	case mode::cancel_quest:           DrawMode8_CancelQuest(sX, sY, size_x); break;
	case mode::change_play_mode:       DrawMode9_ChangePlayMode(sX, sY, size_x); break;
	case mode::teleport_menu:          DrawMode10_TeleportMenu(sX, sY, size_x); break;
	case mode::hero_item_confirm:      DrawMode11_HeroItemConfirm(sX, sY, size_x); break;
	}
}

void DialogBox_CityHallMenu::DrawMode0_MainMenu(short sX, short sY, short size_x)
{
	draw_menu_link(player().m_citizen == false, link_citizenship, sX, sY + 70, size_x, DRAW_DIALOGBOX_CITYHALL_MENU1);
	draw_menu_link(player().m_reward_gold > 0, link_reward_gold, sX, sY + 95, size_x, DRAW_DIALOGBOX_CITYHALL_MENU4);
	draw_menu_link((player().m_enemy_kill_count >= 100) && (player().m_contribution >= 10), link_hero_items, sX, sY + 120, size_x, DRAW_DIALOGBOX_CITYHALL_MENU8);
	draw_menu_link(m_game->on_game()->m_quest.quest_type != 0, link_cancel_quest, sX, sY + 145, size_x, DRAW_DIALOGBOX_CITYHALL_MENU11);

	if ((m_game->on_game()->m_is_crusade_mode == false) && player().m_citizen && (player().m_pk_count == 0))
	{
		if (player().m_hunter == true)
		{
			draw_link(link_change_playmode, sX, sY + 170, size_x, DRAW_DIALOGBOX_CITYHALL_MENU56);
		}
		else if (player().m_level < 100)
		{
			draw_link(link_change_playmode, sX, sY + 170, size_x, DRAW_DIALOGBOX_CITYHALL_MENU56);
		}
		else
			draw_line(sX, sY + 170, size_x, DRAW_DIALOGBOX_CITYHALL_MENU56, hb::client::dialog_text::role::disabled);
	}
	else
		draw_line(sX, sY + 170, size_x, DRAW_DIALOGBOX_CITYHALL_MENU56, hb::client::dialog_text::role::disabled);

	draw_menu_link((m_game->on_game()->m_is_crusade_mode == false) && player().m_citizen && (player().m_pk_count == 0), link_teleport, sX, sY + 195, size_x, DRAW_DIALOGBOX_CITYHALL_MENU69);
	draw_menu_link(m_game->on_game()->m_is_crusade_mode && player().m_citizen, link_crusade_role, sX, sY + 220, size_x, DRAW_DIALOGBOX_CITYHALL_MENU14);

	draw_line(sX, sY + 270, size_x, DRAW_DIALOGBOX_CITYHALL_MENU17, hb::client::dialog_text::role::value);
}

void DialogBox_CityHallMenu::draw_line(short sX, int y, short size_x, std::string_view text, hb::client::dialog_text::role::type role)
{
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, y, (sX + size_x) - (sX), 15, text, hb::client::dialog_text::style(role), hb::shared::text::Align::TopCenter);
}

void DialogBox_CityHallMenu::draw_link(const ui_rect& area, short sX, int y, short size_x, std::string_view text)
{
	if (mouse_in(area))
		draw_line(sX, y, size_x, text, hb::client::dialog_text::role::button_hover);
	else
		draw_line(sX, y, size_x, text, hb::client::dialog_text::role::button);
}

void DialogBox_CityHallMenu::draw_menu_link(bool enabled, const ui_rect& area, short sX, int y, short size_x, std::string_view text)
{
	if (enabled)
	{
		draw_link(area, sX, y, size_x, text);
	}
	else
		draw_line(sX, y, size_x, text, hb::client::dialog_text::role::disabled);
}

void DialogBox_CityHallMenu::DrawMode1_CitizenshipWarning(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 80, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU18, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 95, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU19, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 110, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU20, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 125, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU21, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 140, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU22, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 155, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU23, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 170, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU24, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 200, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU25, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 215, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU26, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 230, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU27, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);

	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 19);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 18);

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 3);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 2);
}

void DialogBox_CityHallMenu::DrawMode2_OfferingCitizenship(short sX, short sY, short size_x)
{
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 140, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU28, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
}

void DialogBox_CityHallMenu::DrawMode3_CitizenshipSuccess(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	put_wrapped_string(sX, sX + size_x, sY + 140, DRAW_DIALOGBOX_CITYHALL_MENU29, hb::client::dialog_text::role::label);

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_CityHallMenu::DrawMode4_CitizenshipFailed(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 80, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU30, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 100, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU31, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 115, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU32, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_CityHallMenu::DrawMode5_RewardGold(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	std::string txt;

	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 125, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU33, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	txt = std::format(DRAW_DIALOGBOX_CITYHALL_MENU34, player().m_reward_gold);
	put_aligned_string(sX, sX + size_x, sY + 140, txt, hb::client::dialog_text::role::label);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 155, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU35, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);

	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 19);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 18);

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 3);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 2);
}

void DialogBox_CityHallMenu::DrawMode7_HeroItems(short sX, short sY, short size_x)
{
	draw_line(sX, sY + 60, size_x, DRAW_DIALOGBOX_CITYHALL_MENU46, hb::client::dialog_text::role::value);

	// Hero's Cape (EK 300)
	draw_hero_item(player().m_enemy_kill_count >= 300, sX, sY, size_x, 95, 110, DRAW_DIALOGBOX_CITYHALL_MENU47);
	// Hero's Helm (EK 150 - Contrib 20)
	draw_hero_item((player().m_enemy_kill_count >= 150) && (player().m_contribution >= 20), sX, sY, size_x, 125, 140, DRAW_DIALOGBOX_CITYHALL_MENU48);
	// Hero's Cap (EK 100 - Contrib 20)
	draw_hero_item((player().m_enemy_kill_count >= 100) && (player().m_contribution >= 20), sX, sY, size_x, 155, 170, DRAW_DIALOGBOX_CITYHALL_MENU49);
	// Hero's Armor (EK 300 - Contrib 30)
	draw_hero_item((player().m_enemy_kill_count >= 300) && (player().m_contribution >= 30), sX, sY, size_x, 185, 200, DRAW_DIALOGBOX_CITYHALL_MENU50);
	// Hero's Robe (EK 200 - Contrib 20)
	draw_hero_item((player().m_enemy_kill_count >= 200) && (player().m_contribution >= 20), sX, sY, size_x, 215, 230, DRAW_DIALOGBOX_CITYHALL_MENU51);
	// Hero's Hauberk (EK 100 - Contrib 10)
	draw_hero_item((player().m_enemy_kill_count >= 100) && (player().m_contribution >= 10), sX, sY, size_x, 245, 260, DRAW_DIALOGBOX_CITYHALL_MENU52);
	// Hero's Leggings (EK 150 - Contrib 15)
	draw_hero_item((player().m_enemy_kill_count >= 150) && (player().m_contribution >= 15), sX, sY, size_x, 275, 290, DRAW_DIALOGBOX_CITYHALL_MENU53);
}

void DialogBox_CityHallMenu::draw_hero_item(bool enabled, short sX, short sY, short size_x, int top, int bottom, std::string_view text)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (enabled)
	{
		if ((mouse_x > sX + 35) && (mouse_x < sX + 220) && (mouse_y > sY + top) && (mouse_y < sY + bottom))
			draw_line(sX, sY + top, size_x, text, hb::client::dialog_text::role::button_hover);
		else
			draw_line(sX, sY + top, size_x, text, hb::client::dialog_text::role::button);
	}
	else
		draw_line(sX, sY + top, size_x, text, hb::client::dialog_text::role::disabled);
}

void DialogBox_CityHallMenu::DrawMode8_CancelQuest(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 125, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU54, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 140, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU55, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);

	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 19);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 18);

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 3);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 2);
}

void DialogBox_CityHallMenu::DrawMode9_ChangePlayMode(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (player().m_hunter)
		hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 53, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU57, hb::client::dialog_text::style(hb::client::dialog_text::role::selected), hb::shared::text::Align::TopCenter);
	else
		hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 53, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU58, hb::client::dialog_text::style(hb::client::dialog_text::role::selected), hb::shared::text::Align::TopCenter);

	put_wrapped_string(sX, sX + size_x, sY + 78, DRAW_DIALOGBOX_CITYHALL_MENU59, hb::client::dialog_text::role::label);
	hb::shared::text::draw_text(GameFont::Default, sX + 35, sY + 108, DRAW_DIALOGBOX_CITYHALL_MENU60, hb::client::dialog_text::style(hb::client::dialog_text::role::warning));
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 125, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU61, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 140, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU62, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 155, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU63, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text(GameFont::Default, sX + 35, sY + 177, DRAW_DIALOGBOX_CITYHALL_MENU64, hb::client::dialog_text::style(hb::client::dialog_text::role::warning));
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 194, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU65, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 209, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU66, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 224, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU67, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 252, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU68, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);

	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 19);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 18);

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 3);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 2);
}

void DialogBox_CityHallMenu::DrawMode10_TeleportMenu(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	std::string teleportBuf;

	if (teleport_manager::get().get_map_count() > 0)
	{
		hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 50, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU69, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
		hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 110, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU72, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
		hb::shared::text::draw_text(GameFont::Default, sX + 35, sY + 250, DRAW_DIALOGBOX_CITYHALL_MENU72_1, hb::client::dialog_text::style(hb::client::dialog_text::role::label));

		for (int i = 0; i < teleport_manager::get().get_map_count(); i++)
		{
			teleportBuf = std::format(DRAW_DIALOGBOX_CITYHALL_MENU77, hb::client::map_names::get_official_map(m_game, teleport_manager::get().get_list()[i].mapname).name, teleport_manager::get().get_list()[i].cost);

			if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + 130 + i * 15) && (mouse_y <= sY + 144 + i * 15))
				put_aligned_string(sX, sX + size_x, sY + 130 + i * 15, teleportBuf, hb::client::dialog_text::role::button_hover);
			else
				put_aligned_string(sX, sX + size_x, sY + 130 + i * 15, teleportBuf, hb::client::dialog_text::role::button);
		}
	}
	else if (teleport_manager::get().get_map_count() == -1)
	{
		hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 125, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU73, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
		hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 150, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU74, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
		hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 175, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU75, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	}
	else
	{
		hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 175, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU76, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
	}
}

void DialogBox_CityHallMenu::DrawMode11_HeroItemConfirm(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	put_aligned_string(sX, sX + size_x - 1, sY + 125, m_cTakeHeroItemName, hb::client::dialog_text::role::label);
	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 260, (sX + size_x) - (sX), 15, DRAW_DIALOGBOX_CITYHALL_MENU46A, hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);

	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 19);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 18);

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 3);
	else
		hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 2);
}

bool DialogBox_CityHallMenu::on_click()
{
	short sX = m_x;
	short sY = m_y;

	switch (m_mode)
	{
	case mode::main_menu:            return on_click_mode0(sX, sY);
	case mode::citizenship_warning:  return on_click_mode1(sX, sY);
	case mode::citizenship_success:
	case mode::citizenship_failed:   return OnClickMode3_4(sX, sY);
	case mode::reward_gold:          return on_click_mode5(sX, sY);
	case mode::hero_items:           return on_click_mode7(sX, sY);
	case mode::cancel_quest:         return on_click_mode8(sX, sY);
	case mode::change_play_mode:     return on_click_mode9(sX, sY);
	case mode::teleport_menu:        return on_click_mode10(sX, sY);
	case mode::hero_item_confirm:    return on_click_mode11(sX, sY);
	}
	return false;
}

bool DialogBox_CityHallMenu::on_click_mode0(short sX, short sY)
{
	if (mouse_in(link_citizenship))
	{
		if (player().m_citizen == true) return false;
		m_mode = mode::citizenship_warning;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if (mouse_in(link_reward_gold))
	{
		if (player().m_reward_gold <= 0) return false;
		m_mode = mode::reward_gold;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if (mouse_in(link_hero_items))
	{
		if (player().m_enemy_kill_count < 100) return false;
		m_mode = mode::hero_items;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if (mouse_in(link_cancel_quest))
	{
		if (m_game->on_game()->m_quest.quest_type == 0) return false;
		m_mode = mode::cancel_quest;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if (mouse_in(link_change_playmode))
	{
		if (m_game->on_game()->m_is_crusade_mode) return false;
		if (player().m_pk_count != 0) return false;
		if (player().m_citizen == false) return false;
		if ((player().m_level > 100) && (player().m_hunter == false)) return false;
		m_mode = mode::change_play_mode;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if (mouse_in(link_teleport))
	{
		m_mode = mode::teleport_menu;
		teleport_manager::get().set_map_count(-1);
		{
			hb::net::PacketRequestName20 req{};
			req.header.msg_id = MsgId::RequestTeleportList;
			req.header.msg_type = 0;
			hb::client::write_fixed_text(req.name, "William");
			m_game->send_game_packet(req);
		}
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if (mouse_in(link_crusade_role))
	{
		if (m_game->on_game()->m_is_crusade_mode == false) return false;
		m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::CrusadeJob, 1, 0, 0);
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_CityHallMenu::on_click_mode1(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		{
			hb::net::PacketRequestHeaderOnly req{};
			req.header.msg_id = MsgId::RequestCivilRight;
			req.header.msg_type = MsgType::Confirm;
			m_game->send_game_packet(req);
		}
		m_mode = mode::offering_citizenship;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_CityHallMenu::OnClickMode3_4(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}
	return false;
}

bool DialogBox_CityHallMenu::on_click_mode5(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::ReqGetRewardMoney));
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_CityHallMenu::on_click_mode7(short sX, short sY)
{
	if (m_game->m_cur_focus < 1 || m_game->m_char_list[m_game->m_cur_focus - 1] == nullptr)
		return false;

	if (click_hero_cape(sX, sY)) return true;
	if (click_hero_item(sX, sY, 125, 140, 403, DRAW_DIALOGBOX_CITYHALL_MENU48)) return true;
	if (click_hero_item(sX, sY, 155, 170, 407, DRAW_DIALOGBOX_CITYHALL_MENU49)) return true;
	if (click_hero_item(sX, sY, 185, 200, 411, DRAW_DIALOGBOX_CITYHALL_MENU50)) return true;
	if (click_hero_item(sX, sY, 215, 230, 415, DRAW_DIALOGBOX_CITYHALL_MENU51)) return true;
	if (click_hero_item(sX, sY, 245, 260, 419, DRAW_DIALOGBOX_CITYHALL_MENU52)) return true;
	if (click_hero_item(sX, sY, 275, 290, 423, DRAW_DIALOGBOX_CITYHALL_MENU53)) return true;

	return false;
}

bool DialogBox_CityHallMenu::click_hero_cape(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int req_hero_item_id = 0;

	if ((mouse_x >= sX + 35) && (mouse_x <= sX + 220) && (mouse_y >= sY + 95) && (mouse_y <= sY + 110))
	{
		if (player().m_aresden == true) req_hero_item_id = 400;
		else req_hero_item_id = 401;
		m_cTakeHeroItemName = DRAW_DIALOGBOX_CITYHALL_MENU47;
		m_mode = mode::hero_item_confirm;
		m_hero_item_id = req_hero_item_id;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_CityHallMenu::click_hero_item(short sX, short sY, int top, int bottom, int first_id, std::string_view name)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int req_hero_item_id = 0;

	if ((mouse_x >= sX + 35) && (mouse_x <= sX + 220) && (mouse_y >= sY + top) && (mouse_y <= sY + bottom))
	{
		if ((player().m_aresden == true) && (m_game->m_char_list[m_game->m_cur_focus - 1]->m_sex == 1)) req_hero_item_id = first_id;
		if ((player().m_aresden == true) && (m_game->m_char_list[m_game->m_cur_focus - 1]->m_sex == 2)) req_hero_item_id = first_id + 1;
		if ((player().m_aresden == false) && (m_game->m_char_list[m_game->m_cur_focus - 1]->m_sex == 1)) req_hero_item_id = first_id + 2;
		if ((player().m_aresden == false) && (m_game->m_char_list[m_game->m_cur_focus - 1]->m_sex == 2)) req_hero_item_id = first_id + 3;
		m_cTakeHeroItemName = name;
		m_mode = mode::hero_item_confirm;
		m_hero_item_id = req_hero_item_id;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_CityHallMenu::on_click_mode8(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::RequestCancelQuest));
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_CityHallMenu::on_click_mode9(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::RequestHuntMode));
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_CityHallMenu::on_click_mode10(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (teleport_manager::get().get_map_count() > 0)
	{
		for (int i = 0; i < teleport_manager::get().get_map_count(); i++)
		{
			if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + 130 + i * 15) && (mouse_y <= sY + 144 + i * 15))
			{
				{
				hb::net::PacketRequestTeleportId req{};
				req.header.msg_id = MsgId::RequestChargedTeleport;
				req.header.msg_type = 0;
				req.teleport_id = teleport_manager::get().get_list()[i].index;
				m_game->send_game_packet(req);
			}
				m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::CityHallMenu);
				return true;
			}
		}
	}
	return false;
}

bool DialogBox_CityHallMenu::on_click_mode11(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		{
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestHeroMantle>(CommonType::ReqGetHeroMantle);
			pkt.item_id = static_cast<int16_t>(m_hero_item_id);
			m_game->send_game_packet(pkt);
		}
		m_mode = mode::main_menu;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		m_mode = mode::hero_items;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}
