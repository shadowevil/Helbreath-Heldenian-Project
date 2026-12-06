#include "dialog_box_magic_shop.h"
#include "bitmap1_text_styles.h"
#include "game.h"
#include "packet_send_helpers.h"

#include "input.h"
#include "misc.h"
#include "localization.h"
#include "server_text.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "audio_manager.h"
#include <algorithm>
#include <format>
#include <string>

using namespace hb::shared::net;
using namespace hb::client::sprite_id;
DialogBox_MagicShop::DialogBox_MagicShop(CGame* game)
	: IDialogBox(DialogBoxId::MagicShop, game)
{
	set_default_rect(30 , 30 , 304, 328);
}

void DialogBox_MagicShop::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;

	// A plain kit frame (the original's baked hexagram is replaced by the kit piece) with the title and the sunken panel at
	// the original sprite's places (HH-0066)
	{
		constexpr hb::client::kit_rect content_panel{16, 36, 272, 271};
		const hb::client::kit_dialog kit(m_game->get_panel_kit(), hb::client::kit_point{304, 328}, hb::client::kit_point{sX, sY},
			hb::client::dialog_alpha(), kit_frame_style(kit_frame::rivet_box));
		kit.title(hb::client::tr("ui.magic_shop.title"), 24, kit_layout::title_fill, "divider_wave", 14);
		kit.inset(content_panel);
		// The engraved hexagram ring (HH-0075, the magic dialog's HH-0071 piece), its centre on the original
		// hexagram's (measured at 154.5, 161); skipped when the kit lacks it
		kit.piece("magic_circle", hb::client::kit_point{55, 61});
		clip_content(sX, sY, content_panel);
	}

	if (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::MagicShop)
	{
		short wheel_delta = hb::shared::input::get_mouse_wheel_delta();
		if (wheel_delta != 0)
		{
			if (wheel_delta > 0)
				m_page--;
			if (wheel_delta < 0)
				m_page++;
			// Consume the input
		}
	}

	// clamp view (pages 0-9)
	if (m_page < 0)
		m_page = 9;
	if (m_page > 9)
		m_page = 0;

	hb::shared::text::draw_text(GameFont::Default, sX - 20 + 60 - 17, sY - 35 + 90, hb::client::tr("ui.magic_shop.spell_name"),
		hb::client::dialog_text::style(hb::client::dialog_text::role::label).with_weight(hb::shared::text::font_weight::bold)); // "Spell Name"
	hb::shared::text::draw_text(GameFont::Default, sX - 20 + 232 - 20, sY - 35 + 90, hb::client::tr("ui.magic_shop.intelligence"),
		hb::client::dialog_text::style(hb::client::dialog_text::role::label).with_weight(hb::shared::text::font_weight::bold)); // "Req.Int"
	hb::shared::text::draw_text(GameFont::Default, sX - 20 + 270, sY - 35 + 90, hb::client::tr("ui.magic_shop.cost"),
		hb::client::dialog_text::style(hb::client::dialog_text::role::label).with_weight(hb::shared::text::font_weight::bold)); // "Cost"

	draw_spell_list(sX, sY);
	draw_page_indicator(sX, sY);

	hb::shared::text::draw_text_aligned(GameFont::Default, sX, sY + 275, sX + m_size_x - sX, 15, hb::client::tr("ui.magic_shop.select_spell"), hb::client::dialog_text::style(hb::client::dialog_text::role::label), hb::shared::text::Align::TopCenter);
}

void DialogBox_MagicShop::draw_spell_list(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int c_pivot = m_page * 10;
	int yloc = 0;
	std::string mana;

	for (int i = 0; i < 9; i++)
	{
		if ((m_game->m_magic_cfg_list[c_pivot + i] != nullptr) &&
			(m_game->m_magic_cfg_list[c_pivot + i]->m_is_visible))
		{
			std::string txt = hb::client::server_text::text(m_game->m_magic_cfg_list[c_pivot + i]->m_name_key);
			std::ranges::replace(txt, '-', ' ');

			// The 3.82 colouring (d-048): learned dim, hovered white, the rest navy
			hb::shared::render::Color color = hb::client::bitmap1_text::spell_name;
			if (player().m_magic_mastery[c_pivot + i] != 0)
				color = hb::client::bitmap1_text::spell_name_dim;
			else if ((mouse_x >= sX + 24) && (mouse_x <= sX + 24 + 135) &&
				(mouse_y >= sY + 70 + yloc) && (mouse_y <= sY + 70 + 14 + yloc))
				color = hb::client::bitmap1_text::spell_name_hover;
			const auto style = hb::client::bitmap1_text::style(color);
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 24, sY + 70 + yloc, txt, style);
			mana = std::format("{:3}", m_game->m_magic_cfg_list[c_pivot + i]->m_value_2);
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 200, sY + 70 + yloc, mana.c_str(), style);
			mana = std::format("{:3}", m_game->m_magic_cfg_list[c_pivot + i]->m_value_3);
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 241, sY + 70 + yloc, mana.c_str(), style);
			yloc += 18;
		}
	}
}

void DialogBox_MagicShop::draw_page_indicator(short sX, short sY)
{
	uint32_t time = m_game->m_cur_time;

	m_game->m_sprite[InterfaceMagicNumerals]->draw(sX + 55, sY + 250, 19);

	short view = m_page;
	switch (view)
	{
	case 0: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 44 + 31, sY + 250, 20); break;
	case 1: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 57 + 31, sY + 250, 21); break;
	case 2: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 75 + 31, sY + 250, 22); break;
	case 3: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 100 + 31, sY + 250, 23); break;
	case 4: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 120 + 31, sY + 250, 24); break;
	case 5: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 135 + 31, sY + 250, 25); break;
	case 6: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 156 + 31, sY + 250, 26); break;
	case 7: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 183 + 31, sY + 250, 27); break;
	case 8: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 216 + 31, sY + 250, 28); break;
	case 9: m_game->m_sprite[InterfaceMagicNumerals]->draw(sX - 20 + 236 + 31, sY + 250, 29); break;
	}
}

bool DialogBox_MagicShop::on_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;

	if (handle_spell_click(sX, sY))
		return true;

	handle_page_click(sX, sY);
	return false;
}

bool DialogBox_MagicShop::handle_spell_click(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int adj_x = -20;
	int adj_y = -35;
	int c_pivot = m_page * 10;
	int yloc = 0;

	for (int i = 0; i < 9; i++)
	{
		if ((m_game->m_magic_cfg_list[c_pivot + i] != nullptr) &&
			(m_game->m_magic_cfg_list[c_pivot + i]->m_is_visible))
		{
			if ((mouse_x >= sX + adj_x + 44) && (mouse_x <= sX + adj_x + 135 + 44) &&
				(mouse_y >= sY + adj_y + 70 + yloc + 35) && (mouse_y <= sY + adj_y + 70 + 14 + yloc + 35))
			{
				if (player().m_magic_mastery[c_pivot + i] == 0)
				{
					{
						auto pkt = hb::net::make_common_request<hb::net::PacketRequestStudyMagic>(CommonType::ReqStudyMagic);
						pkt.magic_id = static_cast<uint8_t>(c_pivot + i);
						m_game->send_game_packet(pkt);
					}
					audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
				}
				return true;
			}
			yloc += 18;
		}
	}
	return false;
}

void DialogBox_MagicShop::handle_page_click(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int adj_x = -20;
	int adj_y = -35;

	if ((mouse_x >= sX + adj_x + 42 + 31) && (mouse_x <= sX + adj_x + 50 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 0;

	if ((mouse_x >= sX + adj_x + 55 + 31) && (mouse_x <= sX + adj_x + 68 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 1;

	if ((mouse_x >= sX + adj_x + 73 + 31) && (mouse_x <= sX + adj_x + 93 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 2;

	if ((mouse_x >= sX + adj_x + 98 + 31) && (mouse_x <= sX + adj_x + 113 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 3;

	if ((mouse_x >= sX + adj_x + 118 + 31) && (mouse_x <= sX + adj_x + 129 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 4;

	if ((mouse_x >= sX + adj_x + 133 + 31) && (mouse_x <= sX + adj_x + 150 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 5;

	if ((mouse_x >= sX + adj_x + 154 + 31) && (mouse_x <= sX + adj_x + 177 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 6;

	if ((mouse_x >= sX + adj_x + 181 + 31) && (mouse_x <= sX + adj_x + 210 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 7;

	if ((mouse_x >= sX + adj_x + 214 + 31) && (mouse_x <= sX + adj_x + 230 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 8;

	if ((mouse_x >= sX + adj_x + 234 + 31) && (mouse_x <= sX + adj_x + 245 + 31) &&
		(mouse_y >= sY + adj_y + 248 + 35) && (mouse_y <= sY + adj_y + 260 + 35))
		m_page = 9;
}

bool DialogBox_MagicShop::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	if (player().m_skill_mastery[4] == 0) {
		enable_dialog_box(DialogBoxId::NpcTalk, 0, 480, 0, "npc.magic_tower.talk");
		return false;
	}
	m_mode = 0;
	m_page = 0;
	return true;
}
