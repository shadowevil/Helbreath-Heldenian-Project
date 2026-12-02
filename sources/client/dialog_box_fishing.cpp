#include "dialog_box_fishing.h"
#include "bitmap1_text_styles.h"
#include "game.h"
#include "client_items.h"
#include "item_name_formatter.h"
#include "event_list_manager.h"
#include "packet_send_helpers.h"

#include "item_sprite_metadata.h"
#include "game_fonts.h"
#include "global_def.h"
#include "text_lib_ext.h"
#include "localization.h"
#include <cstddef>
#include <cstdint>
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

	switch (m_mode)
	{
	case 0:
		{
			const CItem* fish_cfg = hb::client::get_item_config(m_game, m_fish_item_id);
			auto fish_draw = hb::client::get_item_draw(m_game, fish_cfg, item_atlas::pack);
			fish_draw.sprite->draw(sX + 18 + 35, sY + 18 + 17, fish_draw.frame);
		}

		txt = m_fish_name;
		put_string(sX + 98, sY + 14, txt.c_str(), hb::client::dialog_text::role::value);

		txt = hb::client::tr("ui.fishing.value", {{"gold", std::format("{}", m_fish_count)}});
		put_string(sX + 98, sY + 28, txt.c_str(), hb::client::dialog_text::role::value);

		put_string(sX + 97, sY + 43, hb::client::tr("ui.fishing.probability"), hb::client::dialog_text::role::value);

		txt = hb::client::tr("ui.fishing.catch_chance", {{"percent", std::to_string(m_catch_chance)}});
		hb::shared::text::draw_text(GameFont::Bitmap1, sX + 157, sY + 40, txt.c_str(), hb::client::bitmap1_text::style(hb::client::bitmap1_text::fishing_chance));

		if (mouse_in(btn_try_now))
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 160, sY + 70, hb::client::tr("ui.fishing.try_now"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
		else
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + 160, sY + 70, hb::client::tr("ui.fishing.try_now"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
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
			event_list_manager::get().add_event(hb::client::tr("ui.fishing.attempt_started"), 10);
			disable_dialog_box(DialogBoxId::Fishing);
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		break;
	}

	return false;
}

void DialogBox_Fishing::set_preview(std::int16_t item_id, std::uint8_t made_plus)
{
	if (is_enabled()) return;

	m_fish_item_id = item_id;
	const CItem* config = hb::client::get_item_config(m_game, item_id);
	if (config == nullptr)
	{
		m_fish_name = item_name_formatter::get().format(item_id).name;
		return;
	}

	m_fish_name = hb::client::get_item_base_name(*config);
	if (m_fish_name == config->m_name_key) return;

	if (made_plus > 0)
		m_fish_name = hb::client::tr("ui.fishing.made_name", {{"item", m_fish_name}, {"level", std::to_string(made_plus)}});

	// The old preview packet carried a NUL-terminated 21-byte caption.
	constexpr std::size_t caption_limit = 20;
	if (m_fish_name.size() > caption_limit)
	{
		std::size_t end = caption_limit;
		while (end > 0 && (static_cast<unsigned char>(m_fish_name[end]) & 0xc0) == 0x80) --end;
		m_fish_name.resize(end);
	}
}

bool DialogBox_Fishing::on_enable(int type, int64_t v1, int v2, std::string_view)
{
	if (is_enabled()) return true;
	m_mode = type;
	m_catch_chance = static_cast<int>(v1);
	m_fish_count = v2;
	m_game->on_game()->m_skill_using_status = true;
	return true;
}

bool DialogBox_Fishing::on_disable()
{
	m_game->on_game()->m_skill_using_status = false;
	return true;
}
