#include "dialog_box_fishing.h"
#include "bitmap1_text_styles.h"
#include "game.h"
#include "client_items.h"
#include "event_list_manager.h"
#include "packet_send_helpers.h"

#include "item_name_formatter.h"
#include "item_sprite_metadata.h"
#include "game_fonts.h"
#include "global_def.h"
#include "text_lib_ext.h"
#include "lan_eng.h"
#include <string_view>
#include <format>
#include <string>
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"

using namespace hb::shared::net;
DialogBox_Fishing::DialogBox_Fishing(CGame* game)
	: IDialogBox(DialogBoxId::Fishing, game)
{
	set_default_rect(193 , 241 , 263, 100);
}

void DialogBox_Fishing::on_draw()
{
	short sX = m_x;
	short sY = m_y;
	uint32_t time = m_game->m_cur_time;
	std::string txt;

	draw_kit_background(kit_frame::gold_box, sX, sY, 270, 104);   // the Game1 frame 2 box's size

	auto itemInfo = item_name_formatter::get().format(hb::client::find_item_id_by_name(m_game, m_fish_name));

	switch (m_mode)
	{
	case 0:
		{
			int fish_cfg_id = hb::client::find_item_id_by_name(m_game, m_fish_name);
			CItem* fish_cfg = hb::client::get_item_config(m_game, fish_cfg_id);
			auto fish_draw = hb::client::get_item_draw(m_game, fish_cfg ? fish_cfg->m_display_id : 0, item_atlas::pack, fish_cfg ? fish_cfg->sprite_is_female() : false);
			fish_draw.sprite->draw(sX + 18 + 35, sY + 18 + 17, fish_draw.frame);
		}

		txt = itemInfo.name.c_str();
		put_string(sX + 98, sY + 14, txt.c_str(), hb::client::dialog_text::role::value);

		txt = std::format(DRAW_DIALOGBOX_FISHING1, m_fish_count);
		put_string(sX + 98, sY + 28, txt.c_str(), hb::client::dialog_text::role::value);

		put_string(sX + 97, sY + 43, DRAW_DIALOGBOX_FISHING2, hb::client::dialog_text::role::value);

		txt = std::format("{} %", m_catch_chance);
		hb::shared::text::draw_text(GameFont::Bitmap1, sX + 157, sY + 40, txt.c_str(), hb::client::bitmap1_text::style(hb::client::bitmap1_text::fishing_chance));

		if (mouse_in(btn_try_now))
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 160, sY + 70, "Try Now!", hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
		else
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 160, sY + 70, "Try Now!", hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
		break;
	}
}

bool DialogBox_Fishing::on_click()
{
	switch (m_mode)
	{
	case 0:
		if (mouse_in(btn_try_now))
		{
			m_game->send_game_packet(hb::net::make_common_request<hb::net::PacketRequestHeaderOnly>(CommonType::ReqGetFishThisTime));
			event_list_manager::get().add_event(DLGBOX_CLICK_FISH1, 10);
			disable_dialog_box(DialogBoxId::Fishing);
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		break;
	}

	return false;
}

bool DialogBox_Fishing::on_enable(int type, int64_t v1, int v2, const char* string)
{
	if (is_enabled()) return true;
	m_mode = type;
	m_catch_chance = static_cast<int>(v1);
	m_fish_count = v2;
	if (string) m_fish_name = std::string_view(string).substr(0, 31);
	m_game->on_game()->m_skill_using_status = true;
	return true;
}

bool DialogBox_Fishing::on_disable()
{
	m_game->on_game()->m_skill_using_status = false;
	return true;
}
