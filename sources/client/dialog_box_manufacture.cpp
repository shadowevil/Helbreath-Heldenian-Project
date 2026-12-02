#include "dialog_box_manufacture.h"
#include "bitmap1_text_styles.h"
#include "cursor_target.h"
#include "dialog_box_npc_action_query.h"
#include "game.h"
#include "client_items.h"
#include "event_list_manager.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "inventory_manager.h"
#include "build_item_manager.h"
#include "item_name_formatter.h"
#include "item/magic_gem.h"
#include "item_sprite_metadata.h"
#include "game_fonts.h"
#include "global_def.h"
#include "sprite_id.h"
#include "text_lib_ext.h"
#include "localization.h"
#include "net_messages.h"
#include "input.h"
#include "packet/shared_packets.h"
#include <string_view>
#include <algorithm>
#include <format>
#include <string>
#include <vector>
#include <cstdlib>
#include "screen_on_game.h"
#include "audio_manager.h"
#include "packet_send_helpers.h"

using namespace hb::shared::net;
using namespace hb::shared::item;
using namespace hb::client::sprite_id;

DialogBox_Manufacture::DialogBox_Manufacture(CGame* game)
	: IDialogBox(DialogBoxId::Manufacture, game)
{
	set_default_rect(100 , 60 , 258, 339);
}

void DialogBox_Manufacture::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short z = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
	char lb = hb::shared::input::is_mouse_button_down(hb::shared::input::MouseButton::Left) ? 1 : 0;
	if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
	int adj_x = 5;
	int adj_y = 8;
	short sX, sY;

	leave_recipe_mode_if_slot_empty();

	switch (m_mode) {
	case mode::alchemy_waiting: // Alchemy waiting for ingredients
		if (m_progress != 0)
		{
			sX = m_x + adj_x + (m_progress - (rand() % (m_progress * 2)));
			sY = m_y + adj_y + (m_progress - (rand() % (m_progress * 2)));
		}
		else
		{
			sX = m_x;
			sY = m_y;
		}
		draw_alchemy_waiting(sX, sY);
		break;

	case mode::alchemy_creating: // Alchemy creating potion
		if (m_progress != 0)
		{
			sX = m_x + adj_x + (m_progress - (rand() % (m_progress * 2)));
			sY = m_y + adj_y + (m_progress - (rand() % (m_progress * 2)));
		}
		else
		{
			sX = m_x;
			sY = m_y;
		}
		draw_alchemy_creating(sX, sY);
		break;

	case mode::manufacture_list: // Manufacture: item list
		sX = m_x;
		sY = m_y;
		draw_manufacture_list(sX, sY);
		break;

	case mode::manufacture_waiting: // Manufacture: waiting for ingredients
		sX = m_x;
		sY = m_y;
		draw_manufacture_waiting(sX, sY);
		break;

	case mode::manufacture_in_progress: // Manufacture: in progress
		sX = m_x;
		sY = m_y;
		draw_manufacture_in_progress(sX, sY);
		break;

	case mode::manufacture_done: // Manufacture: done
		sX = m_x;
		sY = m_y;
		draw_manufacture_done(sX, sY);
		break;

	case mode::crafting_waiting: // Crafting: waiting for ingredients
		if (m_progress != 0)
		{
			sX = m_x + adj_x + (m_progress - (rand() % (m_progress * 2)));
			sY = m_y + adj_y + (m_progress - (rand() % (m_progress * 2)));
		}
		else
		{
			sX = m_x;
			sY = m_y;
		}
		draw_crafting_waiting(sX, sY);
		break;

	case mode::crafting_in_progress: // Crafting: in progress
		if (m_progress != 0)
		{
			sX = m_x + 5 + (m_progress - (rand() % (m_progress * 2)));
			sY = m_y + 8 + (m_progress - (rand() % (m_progress * 2)));
		}
		else
		{
			sX = m_x;
			sY = m_y;
		}
		draw_crafting_in_progress(sX, sY);
		break;
	}
}

/// <summary>Draws the manufacture frame: a plain kit frame with the "Tinkering" title and the sunken panel at the original sprite's places.</summary>
/// <tags>frame, panel kit</tags>
/// <remarks>The original's hammer is dropped (user ruling); HH-0066.</remarks>
void DialogBox_Manufacture::draw_frame(short sX, short sY)
{
	constexpr hb::client::kit_rect content_panel{17, 31, 236, 332};
	const hb::client::kit_dialog kit(m_game->get_panel_kit(), hb::client::kit_point{270, 381}, hb::client::kit_point{sX, sY});
	kit.title(hb::client::tr("ui.manufacture.title"), 19, kit_layout::title_fill, "divider_wave", 14);
	kit.inset(content_panel);
	clip_content(sX, sY, content_panel);
}

void DialogBox_Manufacture::draw_bowl_frame(short sX, short sY)
{
	constexpr hb::client::kit_rect art{0, 0, 197, 213};   // the frame's size
	m_game->m_sprite[InterfaceNdInventory]->draw(sX, sY, 10);
	clip_content(sX, sY, art);
}

void DialogBox_Manufacture::draw_alchemy_waiting(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int adj_x = 5;
	int adj_y = 8;
	uint32_t time = m_game->m_cur_time;

	draw_bowl_frame(sX, sY);

	if (m_slot_1 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_1]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_2 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_2]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 * 1 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_3 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_3]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 * 2 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_4 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_4]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_5 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_5]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 * 1 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_6 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_6]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 * 2 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if ((mouse_x >= sX + adj_x + 60) && (mouse_x <= sX + adj_x + 153) && (mouse_y >= sY + adj_y + 175) && (mouse_y <= sY + adj_y + 195))
		hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 60, sY + adj_y + 175, hb::client::tr("ui.fishing.try_now"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::try_now_hover));
	else hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 60, sY + adj_y + 175, hb::client::tr("ui.fishing.try_now"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
}

void DialogBox_Manufacture::draw_alchemy_creating(short sX, short sY)
{
	int adj_x = 5;
	int adj_y = 8;
	uint32_t time = m_game->m_cur_time;

	draw_bowl_frame(sX, sY);

	if (m_slot_1 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_1]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_2 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_2]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 * 1 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_3 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_3]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 * 2 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_4 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_4]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_5 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_5]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 * 1 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	if (m_slot_6 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_6]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 * 2 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f)); }
	}

	hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 60, sY + adj_y + 175, hb::client::tr("ui.manufacture.creating"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::creating));

	if ((time - m_anim_timer) > 1000)
	{
		m_anim_timer = time;
		m_progress++;
	}

	if (m_progress >= 5)
	{
		{
			auto req = hb::net::make_common_request<hb::net::PacketRequestItemSlots>(CommonType::ReqCreatePortion);
			req.item_ids[0] = static_cast<uint8_t>(m_slot_1);
			req.item_ids[1] = static_cast<uint8_t>(m_slot_2);
			req.item_ids[2] = static_cast<uint8_t>(m_slot_3);
			req.item_ids[3] = static_cast<uint8_t>(m_slot_4);
			req.item_ids[4] = static_cast<uint8_t>(m_slot_5);
			req.item_ids[5] = static_cast<uint8_t>(m_slot_6);
			m_game->send_game_packet(req, false);
		}
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Manufacture);
		audio_manager::get().play_game_sound(sound_type::effect, 42, 0);
	}
}

void DialogBox_Manufacture::draw_manufacture_list(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short z = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
	char lb = hb::shared::input::is_mouse_button_down(hb::shared::input::MouseButton::Left) ? 1 : 0;
	int adj_x = 5;
	int adj_y = 8;
	uint32_t time = m_game->m_cur_time;
	short size_x = m_size_x;
	std::string temp, temp2;
	int loc;

	draw_frame(sX, sY);
	put_string(sX + adj_x + 44, sY + adj_y + 38, hb::client::tr("ui.manufacture.recipe_name"), hb::client::dialog_text::role::value);
	put_string(sX + adj_x + 171, sY + adj_y + 38, hb::client::tr("ui.manufacture.maximum_skill"), hb::client::dialog_text::role::value);

	loc = 0;
	for (int i = 0; i < 13; i++)
		if (build_item_manager::get().get_display_list()[i + m_scroll_view] != 0) {

			auto itemInfo = item_name_formatter::get().format(build_item_manager::get().get_display_list()[i + m_scroll_view]->m_item_id, build_item_manager::get().get_display_list()[i + m_scroll_view]->m_made_plus);
			temp = itemInfo.name.c_str();
			temp2 = hb::client::tr("ui.manufacture.skill_percent", {{"percent", std::format("{}", build_item_manager::get().get_display_list()[i + m_scroll_view]->m_max_skill)}});

			if ((mouse_x >= sX + 30) && (mouse_x <= sX + 180) && (mouse_y >= sY + adj_y + 55 + loc * 15) && (mouse_y <= sY + adj_y + 69 + loc * 15))
			{
				put_string(sX + 30, sY + adj_y + 55 + loc * 15, temp.c_str(), hb::client::dialog_text::role::value);
				put_string(sX + 190, sY + adj_y + 55 + loc * 15, temp2.c_str(), hb::client::dialog_text::role::value);
			}
			else
			{
				if (build_item_manager::get().get_display_list()[i + m_scroll_view]->m_build_enabled == true)
				{
					put_string(sX + 30, sY + adj_y + 55 + loc * 15, temp.c_str(), hb::client::dialog_text::role::body);
					put_string(sX + 190, sY + adj_y + 55 + loc * 15, temp2.c_str(), hb::client::dialog_text::role::body);
				}
				else
				{
					put_string(sX + 30, sY + adj_y + 55 + loc * 15, temp.c_str(), hb::client::dialog_text::role::label);
					put_string(sX + 190, sY + adj_y + 55 + loc * 15, temp2.c_str(), hb::client::dialog_text::role::label);
				}
			}
			loc++;
		}

	// The kit's round up / down at the old frames' places (their placement offset is -6, -5), the dark pieces when disabled
	{
		const hb::client::panel_kit& scroll_kit = m_game->get_panel_kit();
		const bool can_up = (m_scroll_view >= 1) && (build_item_manager::get().get_display_list()[m_scroll_view - 1] != 0);
		const bool can_down = build_item_manager::get().get_display_list()[m_scroll_view + 13] != 0;
		scroll_kit.piece(can_up ? "btn_round_up" : "btn_round_up_dark", sX + adj_x + 225 - 6, sY + adj_y + 210 - 5);
		scroll_kit.piece(can_down ? "btn_round_down" : "btn_round_down_dark", sX + adj_x + 225 - 6, sY + adj_y + 230 - 5);
	}

	if ((lb != 0) && (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::Manufacture)) {
		if ((mouse_x >= sX + adj_x + 225) && (mouse_x <= sX + adj_x + 245) && (mouse_y >= sY + adj_y + 210) && (mouse_y <= sY + adj_y + 230)) {
			m_scroll_view--;
		}

		if ((mouse_x >= sX + adj_x + 225) && (mouse_x <= sX + adj_x + 245) && (mouse_y >= sY + adj_y + 230) && (mouse_y <= sY + adj_y + 250)) {
			if (build_item_manager::get().get_display_list()[m_scroll_view + 13] != 0)
				m_scroll_view++;
		}
	}
	if ((z != 0) && (m_game->get_dialog_box_manager().get_top_id() == DialogBoxId::Manufacture)) {
		m_scroll_view = m_scroll_view - z / 60;

	}
	if (build_item_manager::get().get_display_list()[m_scroll_view + 12] == 0)
	{
		while (1)
		{
			m_scroll_view--;
			if (m_scroll_view < 1) break;
			if (build_item_manager::get().get_display_list()[m_scroll_view + 12] != 0) break;
		}
	}
	if (m_scroll_view < 0) m_scroll_view = 0;

	put_aligned_string(sX, sX + m_size_x, sY + 265, hb::client::tr("ui.manufacture.available_recipes.line_1"), hb::client::dialog_text::role::label);
	put_aligned_string(sX, sX + m_size_x, sY + 280, hb::client::tr("ui.manufacture.available_recipes.line_2"), hb::client::dialog_text::role::label);
	put_aligned_string(sX, sX + m_size_x, sY + 295, hb::client::tr("ui.manufacture.available_recipes.line_3"), hb::client::dialog_text::role::label);
	put_aligned_string(sX, sX + m_size_x, sY + 310, hb::client::tr("ui.manufacture.available_recipes.line_4"), hb::client::dialog_text::role::label);
	put_aligned_string(sX, sX + m_size_x, sY + 340, hb::client::tr("ui.manufacture.select_recipe"), hb::client::dialog_text::role::label);
}

void DialogBox_Manufacture::draw_manufacture_waiting(short sX, short sY)
{
	int adj_x = -1;
	int adj_y = -7;
	uint32_t time = m_game->m_cur_time;
	short size_x = m_size_x;
	std::string temp;
	int loc;

	draw_frame(sX, sY);
	{
		CItem* recipe_cfg = hb::client::get_item_config(m_game, build_item_manager::get().get_display_list()[m_progress]->m_item_id);
		auto recipe_draw = hb::client::get_item_draw(m_game, recipe_cfg, item_atlas::pack);
		recipe_draw.sprite->draw(sX + adj_x + 62 + 5, sY + adj_y + 84 + 17, recipe_draw.frame);
	};

	auto itemInfo2 = item_name_formatter::get().format(build_item_manager::get().get_display_list()[m_progress]->m_item_id, build_item_manager::get().get_display_list()[m_progress]->m_made_plus);
	temp = itemInfo2.name.c_str();
	put_left_wrapped_string(sX + adj_x + 44 + 10 + 60, sY + adj_y + 55, temp, hb::client::dialog_text::role::value);

	temp = hb::client::tr("ui.manufacture.skill_level",
		{{"minimum_skill", std::format("{}", build_item_manager::get().get_display_list()[m_progress]->m_skill_limit)},
		 {"maximum_skill", std::format("{}", build_item_manager::get().get_display_list()[m_progress]->m_max_skill)}});
	put_string(sX + adj_x + 44 + 10 + 60, sY + adj_y + 55 + 2 * 15, temp.c_str(), hb::client::dialog_text::role::label);
	put_string(sX + adj_x + 44 + 10 + 60, sY + adj_y + 55 + 3 * 15 + 5, hb::client::tr("ui.manufacture.ingredients_needed"), hb::client::dialog_text::role::label);

	loc = 4;
	for (int elem = 1; elem <= 6; elem++)
	{
		if (build_item_manager::get().get_display_list()[m_progress]->m_element_count[elem] != 0)
		{
			const bool elemFlag = build_item_manager::get().get_display_list()[m_progress]->m_element_flag[elem];
			auto itemInfo3 = item_name_formatter::get().format(build_item_manager::get().get_display_list()[m_progress]->m_element_id[elem]);
			temp = itemInfo3.name.c_str();
			if (elemFlag)
				put_string(sX + adj_x + 44 + 20 + 60, sY + adj_y + 55 + loc * 15 + 5, temp.c_str(), hb::client::dialog_text::role::label);
			else
				put_string(sX + adj_x + 44 + 20 + 60, sY + adj_y + 55 + loc * 15 + 5, temp.c_str(), hb::client::dialog_text::role::disabled);
			loc++;
		}
	}

	if (build_item_manager::get().get_display_list()[m_progress]->m_build_enabled == true)
	{
		for (int slot = 0; slot < 6; slot++)
		{
			int slotX = (slot % 3) * 45;
			int slotY = (slot / 3) * 45;
			m_game->get_panel_kit().piece("ring_bevel_26", sX + adj_x + 55 + 30 + slotX + 13, sY + adj_y + 55 + slotY + 180);
		}

		if (m_slot_1 != -1) {
			CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_1]->m_id_num);
			if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 55 + 30 + 13, sY + adj_y + 55 + 180, d.frame); }
		}
		if (m_slot_2 != -1) {
			CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_2]->m_id_num);
			if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 55 + 45 + 30 + 13, sY + adj_y + 55 + 180, d.frame); }
		}
		if (m_slot_3 != -1) {
			CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_3]->m_id_num);
			if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 55 + 90 + 30 + 13, sY + adj_y + 55 + 180, d.frame); }
		}
		if (m_slot_4 != -1) {
			CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_4]->m_id_num);
			if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 55 + 30 + 13, sY + adj_y + 100 + 180, d.frame); }
		}
		if (m_slot_5 != -1) {
			CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_5]->m_id_num);
			if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 55 + 45 + 30 + 13, sY + adj_y + 100 + 180, d.frame); }
		}
		if (m_slot_6 != -1) {
			CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_6]->m_id_num);
			if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 55 + 90 + 30 + 13, sY + adj_y + 100 + 180, d.frame); }
		}

		put_aligned_string(sX, sX + size_x, sY + adj_y + 230 + 75, hb::client::tr("ui.manufacture.drag_ingredients.line_1"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + adj_y + 245 + 75, hb::client::tr("ui.manufacture.drag_ingredients.line_2"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + adj_y + 260 + 75, hb::client::tr("ui.manufacture.drag_ingredients.line_3"), hb::client::dialog_text::role::label);

		if (mouse_in(btn_back_mfg))
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 25, sY + adj_y + 330 + 18, hb::client::tr("ui.button.back"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
		else hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 25, sY + adj_y + 330 + 18, hb::client::tr("ui.button.back"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));

		if (mouse_in(btn_manufacture)) {
			if (m_recipe_valid == 1)
				hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 153, sY + adj_y + 330 + 18, hb::client::tr("ui.button.manufacture"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
			else hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 153, sY + adj_y + 330 + 18, hb::client::tr("ui.button.manufacture"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::manufacture_off));
		}
		else {
			if (m_recipe_valid == 1)
				hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 153, sY + adj_y + 330 + 18, hb::client::tr("ui.button.manufacture"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
			else hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 153, sY + adj_y + 330 + 18, hb::client::tr("ui.button.manufacture"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::manufacture_off));
		}
	}
	else {
		put_aligned_string(sX, sX + size_x, sY + adj_y + 200 + 75, hb::client::tr("ui.manufacture.missing_ingredients.line_1"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + adj_y + 215 + 75, hb::client::tr("ui.manufacture.missing_ingredients.line_2"), hb::client::dialog_text::role::label);
		put_aligned_string(sX, sX + size_x, sY + adj_y + 230 + 75, hb::client::tr("ui.manufacture.missing_ingredients.line_3"), hb::client::dialog_text::role::label);
		if (mouse_in(btn_back_mfg))
			hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 25, sY + adj_y + 330 + 18, hb::client::tr("ui.button.back"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
		else hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 25, sY + adj_y + 330 + 18, hb::client::tr("ui.button.back"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
	}
}

void DialogBox_Manufacture::draw_manufacture_in_progress(short sX, short sY)
{
	int adj_x = -1;
	int adj_y = -7;
	uint32_t time = m_game->m_cur_time;
	short size_x = m_size_x;
	std::string temp;
	int loc;

	draw_frame(sX, sY);
	{
		CItem* recipe_cfg = hb::client::get_item_config(m_game, build_item_manager::get().get_display_list()[m_progress]->m_item_id);
		auto recipe_draw = hb::client::get_item_draw(m_game, recipe_cfg, item_atlas::pack);
		recipe_draw.sprite->draw(sX + adj_x + 62 + 5, sY + adj_y + 84 + 17, recipe_draw.frame);
	};

	auto itemInfo4 = item_name_formatter::get().format(build_item_manager::get().get_display_list()[m_progress]->m_item_id, build_item_manager::get().get_display_list()[m_progress]->m_made_plus);
	temp = itemInfo4.name.c_str();
	put_left_wrapped_string(sX + adj_x + 44 + 10 + 60, sY + adj_y + 55, temp, hb::client::dialog_text::role::value);

	temp = hb::client::tr("ui.manufacture.skill_level",
		{{"minimum_skill", std::format("{}", build_item_manager::get().get_display_list()[m_progress]->m_skill_limit)},
		 {"maximum_skill", std::format("{}", build_item_manager::get().get_display_list()[m_progress]->m_max_skill)}});
	put_string(sX + adj_x + 44 + 10 + 60, sY + adj_y + 55 + 2 * 15, temp.c_str(), hb::client::dialog_text::role::label);
	put_string(sX + adj_x + 44 + 10 + 60, sY + adj_y + 55 + 3 * 15 + 5, hb::client::tr("ui.manufacture.ingredients_needed"), hb::client::dialog_text::role::label);

	loc = 4;
	for (int elem = 1; elem <= 6; elem++)
	{
		if (build_item_manager::get().get_display_list()[m_progress]->m_element_count[elem] != 0)
		{
			const bool elemFlag = build_item_manager::get().get_display_list()[m_progress]->m_element_flag[elem];
			auto itemInfo5 = item_name_formatter::get().format(build_item_manager::get().get_display_list()[m_progress]->m_element_id[elem]);
			temp = itemInfo5.name.c_str();
			if (elemFlag)
				put_string(sX + adj_x + 44 + 20 + 60, sY + adj_y + 55 + loc * 15 + 5, temp.c_str(), hb::client::dialog_text::role::label);
			else
				put_string(sX + adj_x + 44 + 20 + 60, sY + adj_y + 55 + loc * 15 + 5, temp.c_str(), hb::client::dialog_text::role::disabled);
			loc++;
		}
	}

	for (int slot = 0; slot < 6; slot++)
	{
		int slotX = (slot % 3) * 45;
		int slotY = (slot / 3) * 45;
		m_game->get_panel_kit().piece("ring_bevel_26", sX + adj_x + 55 + 30 + slotX + 13, sY + adj_y + 55 + slotY + 180);
	}

	if (m_slot_1 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_1]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 30 + 13, sY + adj_y + 55 + 180, d.frame); }
	}
	if (m_slot_2 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_2]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 + 30 + 13, sY + adj_y + 55 + 180, d.frame); }
	}
	if (m_slot_3 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_3]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 90 + 30 + 13, sY + adj_y + 55 + 180, d.frame); }
	}
	if (m_slot_4 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_4]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 30 + 13, sY + adj_y + 100 + 180, d.frame); }
	}
	if (m_slot_5 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_5]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 45 + 30 + 13, sY + adj_y + 100 + 180, d.frame); }
	}
	if (m_slot_6 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_6]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + 90 + 30 + 13, sY + adj_y + 100 + 180, d.frame); }
	}

	put_string(sX + adj_x + 33, sY + adj_y + 230 + 75, hb::client::tr("ui.manufacture.crafting.line_1"), hb::client::dialog_text::role::label);
	put_string(sX + adj_x + 33, sY + adj_y + 245 + 75, hb::client::tr("ui.manufacture.crafting.line_2"), hb::client::dialog_text::role::label);

	if ((time - m_anim_timer) > 1000)
	{
		m_anim_timer = time;
		m_anim_frame++;
		if (m_anim_frame >= 7) m_anim_frame = 7;
	}

	if (m_anim_frame == 4)
	{
		{
			auto req = hb::net::make_common_request<hb::net::PacketRequestBuildItem>(CommonType::BuildItem);
			// The field has no terminator of its own: a name as long as the field fills it
			const std::string_view name = std::string_view(build_item_manager::get().get_display_list()[m_progress]->m_name).substr(0, sizeof(req.name));
			std::ranges::copy(name, req.name);
			req.item_ids[0] = static_cast<uint8_t>(m_slot_1);
			req.item_ids[1] = static_cast<uint8_t>(m_slot_2);
			req.item_ids[2] = static_cast<uint8_t>(m_slot_3);
			req.item_ids[3] = static_cast<uint8_t>(m_slot_4);
			req.item_ids[4] = static_cast<uint8_t>(m_slot_5);
			req.item_ids[5] = static_cast<uint8_t>(m_slot_6);
			m_game->send_game_packet(req, false);
		}
		m_anim_frame++;
	}
}

void DialogBox_Manufacture::draw_manufacture_done(short sX, short sY)
{
	int adj_x = -1;
	int adj_y = -7;
	uint32_t time = m_game->m_cur_time;
	std::string temp;

	draw_frame(sX, sY);
	{
		CItem* recipe_cfg = hb::client::get_item_config(m_game, build_item_manager::get().get_display_list()[m_progress]->m_item_id);
		auto recipe_draw = hb::client::get_item_draw(m_game, recipe_cfg, item_atlas::pack);
		recipe_draw.sprite->draw(sX + adj_x + 62 + 5, sY + adj_y + 84 + 17, recipe_draw.frame);
	};

	auto itemInfo6 = item_name_formatter::get().format(build_item_manager::get().get_display_list()[m_progress]->m_item_id, build_item_manager::get().get_display_list()[m_progress]->m_made_plus);

	temp = itemInfo6.name.c_str();
	put_left_wrapped_string(sX + adj_x + 44 + 10 + 60, sY + adj_y + 55, temp, hb::client::dialog_text::role::value);

	if (m_result_flag == 1) {
		put_string(sX + adj_x + 33 + 11, sY + adj_y + 200 - 45, hb::client::tr("ui.manufacture.success"), hb::client::dialog_text::role::label);

		std::string resultBuf;
		if (m_done_item_type == hb::shared::item::item_type::material) {
			resultBuf = hb::client::tr("ui.manufacture.result.purity", {{"percent", std::format("{}", m_result_value)}});
			put_string(sX + adj_x + 33 + 11, sY + adj_y + 215 - 45, resultBuf.c_str(), hb::client::dialog_text::role::label);
		}
		else {
			resultBuf = hb::client::tr("ui.manufacture.result.completion", {{"percent", std::format("{}", m_result_value + 100)}});
			put_string(sX + adj_x + 33, sY + adj_y + 215 - 45, resultBuf.c_str(), hb::client::dialog_text::role::label);
		}
	}
	else {
		put_string(sX + adj_x + 33 + 11, sY + adj_y + 200, hb::client::tr("ui.manufacture.failed"), hb::client::dialog_text::role::label);
	}

	if (mouse_in(btn_back_mfg))
		hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 35, sY + adj_y + 330 + 18, hb::client::tr("ui.button.back"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
	else hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 35, sY + adj_y + 330 + 18, hb::client::tr("ui.button.back"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button));
}

/// <summary>States what the items in the vessel make, when that is a magic gem: its completion and what it will do.</summary>
/// <tags>crafting, magic gem, hint</tags>
void DialogBox_Manufacture::add_crafting_result_hint()
{
	std::vector<short> ids;
	int total_purity = 0;
	for (const int slot : { m_slot_1, m_slot_2, m_slot_3, m_slot_4, m_slot_5, m_slot_6 })
	{
		if (slot == -1 || player().m_item_list[slot] == nullptr) continue;
		const CItem& item = *player().m_item_list[slot];
		ids.push_back(item.m_id_num);
		// a Stone of Merien counts as 100% pure, as on the server
		total_purity += (item.m_id_num == ItemId::StoneOfMerien) ? 100 : item.m_instance.special_effect_value2;
	}
	const magic_gem::recipe* recipe = magic_gem::find_recipe(ids);
	if (recipe == nullptr) return;

	const magic_gem::completion_range completion = magic_gem::crafted_completion(total_purity, static_cast<int>(ids.size()));
	add_hint_line(hb::client::tr("ui.manufacture.gem_completion", {
		{"item", item_name_formatter::get().format(recipe->gem_id).name},
		{"minimum", std::format("{}", completion.lowest)},
		{"maximum", std::format("{}", completion.highest)},
	}));
	const tooltip_effect effect = hb::client::magic_gem_effect(recipe->effect, completion.lowest, completion.highest);
	add_hint_line(effect.label + effect.value);
}

void DialogBox_Manufacture::draw_crafting_waiting(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int adj_x = 5;
	int adj_y = 8;
	uint32_t time = m_game->m_cur_time;

	add_crafting_result_hint();
	draw_bowl_frame(sX, sY);

	if (m_slot_1 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_1]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 55 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame); }
	}
	if (m_slot_2 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_2]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 65 + 45 + (1 - (rand() % 3)), sY + adj_y + 40 + (1 - (rand() % 3)), d.frame); }
	}
	if (m_slot_3 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_3]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 65 + 90 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame); }
	}
	if (m_slot_4 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_4]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 65 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame); }
	}
	if (m_slot_5 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_5]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 65 + 45 + (1 - (rand() % 3)), sY + adj_y + 115 + (1 - (rand() % 3)), d.frame); }
	}
	if (m_slot_6 != -1) {
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_6]->m_id_num);
		if (cfg) { auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
		d.sprite->draw(sX + adj_x + 75 + 90 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame); }
	}

	if ((mouse_x >= sX + adj_x + 60) && (mouse_x <= sX + adj_x + 153) && (mouse_y >= sY + adj_y + 175) && (mouse_y <= sY + adj_y + 195))
		hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 60, sY + adj_y + 175, hb::client::tr("ui.fishing.try_now"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::try_now_hover));
	else hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 60, sY + adj_y + 175, hb::client::tr("ui.fishing.try_now"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::button_hover));
}

void DialogBox_Manufacture::draw_crafting_in_progress(short sX, short sY)
{
	int adj_x = 5;
	int adj_y = 8;
	uint32_t time = m_game->m_cur_time;

	add_crafting_result_hint();
	draw_bowl_frame(sX, sY);

	if (m_slot_1 != -1)
	{
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_1]->m_id_num);
		if (cfg) {
			auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 55 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame);
			if ((cfg->get_item_type() == hb::shared::item::item_type::equipment) && (cfg->get_equip_pos() == EquipPos::Neck))
				m_game->m_contribution_price = 10;
		}
	}
	if (m_slot_2 != -1)
	{
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_2]->m_id_num);
		if (cfg) {
			auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 65 + 45 + (1 - (rand() % 3)), sY + adj_y + 40 + (1 - (rand() % 3)), d.frame);
			if ((cfg->get_item_type() == hb::shared::item::item_type::equipment) && (cfg->get_equip_pos() == EquipPos::Neck))
				m_game->m_contribution_price = 10;
		}
	}
	if (m_slot_3 != -1)
	{
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_3]->m_id_num);
		if (cfg) {
			auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 65 + 90 + (1 - (rand() % 3)), sY + adj_y + 55 + (1 - (rand() % 3)), d.frame);
			if ((cfg->get_item_type() == hb::shared::item::item_type::equipment) && (cfg->get_equip_pos() == EquipPos::Neck))
				m_game->m_contribution_price = 10;
		}
	}
	if (m_slot_4 != -1)
	{
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_4]->m_id_num);
		if (cfg) {
			auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 65 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame);
			if ((cfg->get_item_type() == hb::shared::item::item_type::equipment) && (cfg->get_equip_pos() == EquipPos::Neck))
				m_game->m_contribution_price = 10;
		}
	}
	if (m_slot_5 != -1)
	{
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_5]->m_id_num);
		if (cfg) {
			auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 65 + 45 + (1 - (rand() % 3)), sY + adj_y + 115 + (1 - (rand() % 3)), d.frame);
			if ((cfg->get_item_type() == hb::shared::item::item_type::equipment) && (cfg->get_equip_pos() == EquipPos::Neck))
				m_game->m_contribution_price = 10;
		}
	}
	if (m_slot_6 != -1)
	{
		CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[m_slot_6]->m_id_num);
		if (cfg) {
			auto d = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
			d.sprite->draw(sX + adj_x + 75 + 90 + (1 - (rand() % 3)), sY + adj_y + 100 + (1 - (rand() % 3)), d.frame);
			if ((cfg->get_item_type() == hb::shared::item::item_type::equipment) && (cfg->get_equip_pos() == EquipPos::Neck))
				m_game->m_contribution_price = 10;
		}
	}

	hb::shared::text::draw_text(GameFont::Bitmap1, sX + adj_x + 60, sY + adj_y + 175, hb::client::tr("ui.manufacture.creating"), hb::client::bitmap1_text::style(hb::client::bitmap1_text::creating));

	if ((time - m_anim_timer) > 1000)
	{
		m_anim_timer = time;
		m_anim_frame++;
	}
	if (m_anim_frame >= 5)
	{
		{
			auto req = hb::net::make_common_request<hb::net::PacketRequestItemSlots>(CommonType::CraftItem);
			req.item_ids[0] = static_cast<uint8_t>(m_slot_1);
			req.item_ids[1] = static_cast<uint8_t>(m_slot_2);
			req.item_ids[2] = static_cast<uint8_t>(m_slot_3);
			req.item_ids[3] = static_cast<uint8_t>(m_slot_4);
			req.item_ids[4] = static_cast<uint8_t>(m_slot_5);
			req.item_ids[5] = static_cast<uint8_t>(m_slot_6);
			m_game->send_game_packet(req, false);
		}
		m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::Manufacture);
		audio_manager::get().play_game_sound(sound_type::effect, 42, 0);
	}
}

bool DialogBox_Manufacture::on_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;
	int adj_x = 5;
	int adj_y = 8;

	leave_recipe_mode_if_slot_empty();

	switch (m_mode) {
	case mode::alchemy_waiting:
		if (mouse_in(btn_try_now))
		{
			m_mode = mode::alchemy_creating;
			m_progress = 1;
			m_anim_timer = m_game->m_cur_time;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			event_list_manager::get().add_event(hb::client::tr("ui.manufacture.potion_mixing"), 10);
			audio_manager::get().play_game_sound(sound_type::effect, 41, 0);
			return true;
		}
		break;

	case mode::crafting_waiting:
		if (mouse_in(btn_try_now))
		{
			if (m_slot_1 == -1)
			{
				event_list_manager::get().add_event(hb::client::tr("ui.manufacture.insufficient_materials"), 10);
				audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			}
			else
			{
				m_mode = mode::crafting_in_progress;
				m_anim_timer = m_game->m_cur_time;
				m_anim_frame = 1;
				audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
				event_list_manager::get().add_event(hb::client::tr("ui.manufacture.crafting_in_progress"), 10);
				audio_manager::get().play_game_sound(sound_type::effect, 51, 0);
			}
			return true;
		}
		break;

	case mode::manufacture_list:
		adj_x = 5;
		adj_y = 8;
		for (int i = 0; i < 13; i++)
			if (build_item_manager::get().get_display_list()[i + m_scroll_view] != 0)
			{
				if ((mouse_x >= sX + adj_x + 44) && (mouse_x <= sX + adj_x + 135 + 44) && (mouse_y >= sY + adj_y + 55 + i * 15) && (mouse_y <= sY + adj_y + 55 + 14 + i * 15)) {
					m_mode = mode::manufacture_waiting;
					m_progress = i + m_scroll_view;
					audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
					return true;
				}
			}
		break;

	case mode::manufacture_waiting:
		if (build_item_manager::get().get_display_list()[m_progress]->m_build_enabled == true)
		{
			if (mouse_in(btn_back_mfg)) {
				reset_item_slots();
				m_mode = mode::manufacture_list;
				audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
				return true;
			}

			if (mouse_in(btn_manufacture))
			{
				if (m_recipe_valid == 1)
				{
					m_mode = mode::manufacture_in_progress;
					m_anim_frame = 0;
					m_anim_timer = m_game->m_cur_time;
					audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
					audio_manager::get().play_game_sound(sound_type::effect, 44, 0);
				}
				return true;
			}
		}
		else
		{
			if (mouse_in(btn_back_mfg))
			{
				reset_item_slots();
				m_mode = mode::manufacture_list;
				audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
				return true;
			}
		}
		break;

	case mode::manufacture_done:
		if (mouse_in(btn_back_mfg)) {
			reset_item_slots();
			m_mode = mode::manufacture_list;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		break;
	}

	return false;
}

/// <summary>Handles a click on an item in a manufacture slot and its selection.</summary>
/// <tags>slot, click</tags>
bool DialogBox_Manufacture::check_slot_item_click(int slotIndex, int itemIdx, int drawX, int drawY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	if (itemIdx == -1 || player().m_item_list[itemIdx] == nullptr)
		return false;

	CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[itemIdx]->m_id_num);
	if (!cfg) return false;

	auto mfg_draw = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
	mfg_draw.sprite->CalculateBounds(drawX, drawY, mfg_draw.frame);
	auto bounds = mfg_draw.sprite->GetBoundRect();

	if (mouse_x > bounds.left && mouse_x < bounds.right && mouse_y > bounds.top && mouse_y < bounds.bottom)
	{
		switch (slotIndex)
		{
		case 1: m_slot_1 = -1; break;
		case 2: m_slot_2 = -1; break;
		case 3: m_slot_3 = -1; break;
		case 4: m_slot_4 = -1; break;
		case 5: m_slot_5 = -1; break;
		case 6: m_slot_6 = -1; break;
		}
		inventory_manager::get().unlock_item(itemIdx);
		CursorTarget::set_selection(SelectedObjectType::Item, itemIdx, mouse_x - drawX, mouse_y - drawY);
		return true;
	}
	return false;
}

PressResult DialogBox_Manufacture::on_press()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;
	const int adj_x = 5;
	const int adj_y = 10;

	short array[7] = { 0 };
	array[1] = m_slot_1;
	array[2] = m_slot_2;
	array[3] = m_slot_3;
	array[4] = m_slot_4;
	array[5] = m_slot_5;
	array[6] = m_slot_6;

	switch (m_mode)
	{
	case mode::alchemy_waiting:
		for (int i = 1; i <= 6; i++)
		{
			int itemDrawX, itemDrawY;
			switch (i)
			{
			case 1: itemDrawX = sX + adj_x + 55;          itemDrawY = sY + adj_y + 55; break;
			case 2: itemDrawX = sX + adj_x + 55 + 45 * 1; itemDrawY = sY + adj_y + 55; break;
			case 3: itemDrawX = sX + adj_x + 55 + 45 * 2; itemDrawY = sY + adj_y + 55; break;
			case 4: itemDrawX = sX + adj_x + 55;          itemDrawY = sY + adj_y + 100; break;
			case 5: itemDrawX = sX + adj_x + 55 + 45 * 1; itemDrawY = sY + adj_y + 100; break;
			case 6: itemDrawX = sX + adj_x + 55 + 45 * 2; itemDrawY = sY + adj_y + 100; break;
			default: continue;
			}
			if (check_slot_item_click(i, array[i], itemDrawX, itemDrawY))
				return PressResult::ItemSelected;
		}
		break;

	case mode::manufacture_waiting:
		for (int i = 1; i <= 6; i++)
		{
			int itemDrawX, itemDrawY;
			switch (i)
			{
			case 1: itemDrawX = sX + adj_x + 55 + 30 + 13;          itemDrawY = sY + adj_y + 55 + 180; break;
			case 2: itemDrawX = sX + adj_x + 55 + 45 * 1 + 30 + 13; itemDrawY = sY + adj_y + 55 + 180; break;
			case 3: itemDrawX = sX + adj_x + 55 + 45 * 2 + 30 + 13; itemDrawY = sY + adj_y + 55 + 180; break;
			case 4: itemDrawX = sX + adj_x + 55 + 30 + 13;          itemDrawY = sY + adj_y + 100 + 180; break;
			case 5: itemDrawX = sX + adj_x + 55 + 45 * 1 + 30 + 13; itemDrawY = sY + adj_y + 100 + 180; break;
			case 6: itemDrawX = sX + adj_x + 55 + 45 * 2 + 30 + 13; itemDrawY = sY + adj_y + 100 + 180; break;
			default: continue;
			}
			if (check_slot_item_click(i, array[i], itemDrawX, itemDrawY))
			{
				m_recipe_valid = static_cast<char>(build_item_manager::get().validate_current_recipe());
				return PressResult::ItemSelected;
			}
		}
		break;

	case mode::crafting_waiting:
		for (int i = 1; i <= 6; i++)
		{
			int itemDrawX, itemDrawY;
			switch (i)
			{
			case 1: itemDrawX = sX + adj_x + 55;          itemDrawY = sY + adj_y + 55; break;
			case 2: itemDrawX = sX + adj_x + 65 + 45 * 1; itemDrawY = sY + adj_y + 40; break;
			case 3: itemDrawX = sX + adj_x + 65 + 45 * 2; itemDrawY = sY + adj_y + 55; break;
			case 4: itemDrawX = sX + adj_x + 65;          itemDrawY = sY + adj_y + 100; break;
			case 5: itemDrawX = sX + adj_x + 65 + 45 * 1; itemDrawY = sY + adj_y + 115; break;
			case 6: itemDrawX = sX + adj_x + 75 + 45 * 2; itemDrawY = sY + adj_y + 100; break;
			default: continue;
			}
			if (check_slot_item_click(i, array[i], itemDrawX, itemDrawY))
				return PressResult::ItemSelected;
		}
		break;
	}

	return PressResult::Normal;
}

bool DialogBox_Manufacture::try_add_item_to_slot(int item_id, bool updateBuildStatus)
{
	int* slots[] = { &m_slot_1, &m_slot_2, &m_slot_3, &m_slot_4, &m_slot_5, &m_slot_6 };

	for (int i = 0; i < 6; i++)
	{
		if (*slots[i] == -1)
		{
			*slots[i] = item_id;
			if (updateBuildStatus)
				m_recipe_valid = static_cast<char>(build_item_manager::get().validate_current_recipe());

			// Only disable non-stackable items (stackable consumables can be added multiple times)
			CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[item_id]->m_id_num);
			if (!cfg || !cfg->is_stackable() ||
				player().m_item_list[item_id]->m_instance.count <= 1)
			{
				inventory_manager::get().lock_item(item_id);
			}
			return true;
		}
	}
	return false;
}

bool DialogBox_Manufacture::on_item_drop()
{
	if (player().m_Controller.get_command() < 0) return false;

	int item_id = CursorTarget::get_selected_id();
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return false;
	if (player().m_item_list[item_id] == nullptr) return false;
	if (inventory_manager::get().warn_if_locked(item_id)) return false;
	CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[item_id]->m_id_num);
	if (!cfg) return false;

	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::ItemDropExternal))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::NpcActionQuery) &&
		(m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery)->m_mode == DialogBox_NpcActionQuery::mode::give_to_player ||
		 m_game->get_dialog_box_manager().get_dialog_as<DialogBox_NpcActionQuery>(DialogBoxId::NpcActionQuery)->m_mode == DialogBox_NpcActionQuery::mode::sell_to_shop))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::SellOrRepair))
	{
		add_event_list(hb::client::tr("ui.item.transaction_pending"), 10);
		return false;
	}

	switch (m_mode) {
	case mode::alchemy_waiting:
	{
		// Check consumable item count - can't add if all instances are already used
		if (cfg->is_stackable())
		{
			int consume_num = 0;
			if (m_slot_1 == item_id) consume_num++;
			if (m_slot_2 == item_id) consume_num++;
			if (m_slot_3 == item_id) consume_num++;
			if (m_slot_4 == item_id) consume_num++;
			if (m_slot_5 == item_id) consume_num++;
			if (m_slot_6 == item_id) consume_num++;
			if (consume_num >= static_cast<int>(player().m_item_list[item_id]->m_instance.count)) return false;
		}

		// Only allow consumable, material, or untyped items for alchemy
		// (type none includes legacy items like Stone of Merien used in alchemy recipes)
		if (cfg->get_item_type() != hb::shared::item::item_type::consumable &&
			cfg->get_item_type() != hb::shared::item::item_type::material &&
			cfg->get_item_type() != hb::shared::item::item_type::none)
		{
			return false;
		}

		if (!try_add_item_to_slot(item_id, false))
			add_event_list(hb::client::tr("ui.manufacture.ingredient_slots_full"), 10);
		break;
	}

	case mode::manufacture_waiting:
	{
		if (cfg->is_stackable())
		{
			int consume_num = 0;
			if (m_slot_1 == item_id) consume_num++;
			if (m_slot_2 == item_id) consume_num++;
			if (m_slot_3 == item_id) consume_num++;
			if (m_slot_4 == item_id) consume_num++;
			if (m_slot_5 == item_id) consume_num++;
			if (m_slot_6 == item_id) consume_num++;
			if (consume_num >= static_cast<int>(player().m_item_list[item_id]->m_instance.count)) return false;
		}

		if (!try_add_item_to_slot(item_id, true))
			add_event_list(hb::client::tr("ui.manufacture.ingredient_slots_full"), 10);
		break;
	}

	case mode::crafting_waiting:
	{
		if (cfg->get_item_type() != hb::shared::item::item_type::material &&     // Craftwares, bars
			cfg->get_item_type() != hb::shared::item::item_type::equipment &&     // Necklaces, Rings
			cfg->get_item_type() != hb::shared::item::item_type::consumable &&    // Consumable stones
			cfg->get_item_type() != hb::shared::item::item_type::none)            // Legacy untyped (Merien Stone, Xelima Stone)
		{
			return false;
		}

		if (!try_add_item_to_slot(item_id, false))
			add_event_list(hb::client::tr("ui.manufacture.ingredient_slots_full"), 10);
		break;
	}
	}

	return true;
}

void DialogBox_Manufacture::leave_recipe_mode_if_slot_empty()
{
	if (m_mode != mode::manufacture_waiting && m_mode != mode::manufacture_in_progress && m_mode != mode::manufacture_done)
		return;

	const auto& list = build_item_manager::get().get_display_list();
	if (m_progress >= 0 && static_cast<std::size_t>(m_progress) < list.size() && list[m_progress])
		return;

	reset_item_slots();
	m_mode = mode::manufacture_list;
}

void DialogBox_Manufacture::reset_item_slots()
{
	if ((m_slot_1 != -1) && (player().m_item_list[m_slot_1] != 0))
		inventory_manager::get().unlock_item(m_slot_1);
	if ((m_slot_2 != -1) && (player().m_item_list[m_slot_2] != 0))
		inventory_manager::get().unlock_item(m_slot_2);
	if ((m_slot_3 != -1) && (player().m_item_list[m_slot_3] != 0))
		inventory_manager::get().unlock_item(m_slot_3);
	if ((m_slot_4 != -1) && (player().m_item_list[m_slot_4] != 0))
		inventory_manager::get().unlock_item(m_slot_4);
	if ((m_slot_5 != -1) && (player().m_item_list[m_slot_5] != 0))
		inventory_manager::get().unlock_item(m_slot_5);
	if ((m_slot_6 != -1) && (player().m_item_list[m_slot_6] != 0))
		inventory_manager::get().unlock_item(m_slot_6);

	m_slot_1 = -1;
	m_slot_2 = -1;
	m_slot_3 = -1;
	m_slot_4 = -1;
	m_slot_5 = -1;
	m_slot_6 = -1;
	m_progress = 0;
	m_anim_frame = 0;
	m_recipe_valid = 0;
}

bool DialogBox_Manufacture::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	switch (type) {
	case DialogBoxId::CharacterInfo:
	case DialogBoxId::Inventory:
		if (!is_enabled())
		{
			m_mode = static_cast<mode>(type);
			m_slot_1 = -1;
			m_slot_2 = -1;
			m_slot_3 = -1;
			m_slot_4 = -1;
			m_slot_5 = -1;
			m_slot_6 = -1;
			m_progress = 0;
			m_game->on_game()->m_skill_using_status = true;
			m_size_x = 195;
			m_size_y = 215;
			disable_dialog_box(DialogBoxId::ItemDropExternal);
			disable_dialog_box(DialogBoxId::NpcActionQuery);
			disable_dialog_box(DialogBoxId::SellOrRepair);
		}
		break;

	case DialogBoxId::Magic:
		if (!is_enabled())
		{
			m_scroll_view = 0;
			m_mode = static_cast<mode>(type);
			m_slot_1 = -1;
			m_slot_2 = -1;
			m_slot_3 = -1;
			m_slot_4 = -1;
			m_slot_5 = -1;
			m_slot_6 = -1;
			m_progress = 0;
			m_anim_frame = 0;
			m_recipe_valid = 0;
			m_game->on_game()->m_skill_using_status = true;
			build_item_manager::get().update_available_recipes();
			m_size_x = 270;
			m_size_y = 381;
			disable_dialog_box(DialogBoxId::ItemDropExternal);
			disable_dialog_box(DialogBoxId::NpcActionQuery);
			disable_dialog_box(DialogBoxId::SellOrRepair);
		}
		break;

	case DialogBoxId::WarningBattleArea:
		if (!is_enabled())
		{
			m_mode = static_cast<mode>(type);
			m_result_flag = static_cast<char>(v1);
			m_result_value = v2;
			m_size_x = 270;
			m_size_y = 381;
			m_game->on_game()->m_skill_using_status = true;
			build_item_manager::get().update_available_recipes();
			disable_dialog_box(DialogBoxId::ItemDropExternal);
			disable_dialog_box(DialogBoxId::NpcActionQuery);
			disable_dialog_box(DialogBoxId::SellOrRepair);
		}
		break;

	case DialogBoxId::GuildMenu:
	case DialogBoxId::GuildOperation:
		if (!is_enabled())
		{
			m_mode = static_cast<mode>(type);
			m_slot_1 = -1;
			m_slot_2 = -1;
			m_slot_3 = -1;
			m_slot_4 = -1;
			m_slot_5 = -1;
			m_slot_6 = -1;
			m_progress = 0;
			m_anim_frame = 0;
			m_game->on_game()->m_skill_using_status = true;
			m_size_x = 195;
			m_size_y = 215;
			disable_dialog_box(DialogBoxId::ItemDropExternal);
			disable_dialog_box(DialogBoxId::NpcActionQuery);
			disable_dialog_box(DialogBoxId::SellOrRepair);
		}
		break;
	}
	return true;
}

bool DialogBox_Manufacture::on_disable()
{
	auto clearItem = [](int idx) { inventory_manager::get().unlock_item(idx); };
	clearItem(m_slot_1); clearItem(m_slot_2); clearItem(m_slot_3);
	clearItem(m_slot_4); clearItem(m_slot_5); clearItem(m_slot_6);
	m_game->on_game()->m_skill_using_status = false;
	return true;
}
