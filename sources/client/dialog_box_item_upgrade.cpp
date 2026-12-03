#include "dialog_box_item_upgrade.h"
#include "cursor_target.h"
#include "game.h"
#include "client_items.h"
#include "panel_kit.h"
#include "event_list_manager.h"
#include "local_cache_manager.h"
#include "config_sync.h"
#include "packet_send_helpers.h"

#include "inventory_manager.h"
#include "item_name_formatter.h"
#include "item_sprite_metadata.h"
#include "localization.h"
#include "server_text.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include <format>
#include <string>
#include <cstdlib>
#include "input.h"
#include "screen_on_game.h"
#include "audio_manager.h"

using namespace hb::shared::net;
using namespace hb::shared::item;

// The sunken leather box the item sits in: the old Game3 sprite frame 3's place and size (81x115 at its
// pivot 94,132), built from the panel kit (HH-0093)
static void draw_item_slot(const hb::client::panel_kit& kit, int sX, int sY)
{
	kit.inset({sX + 94, sY + 132, 81, 115}, "leather");
}

DialogBox_ItemUpgrade::DialogBox_ItemUpgrade(CGame* game)
	: IDialogBox(DialogBoxId::ItemUpgrade, game)
{
	set_default_rect(60 , 50 , 258, 339);
	m_can_close_on_right_click = false;
}

void DialogBox_ItemUpgrade::on_draw()
{
    if (!hb::client::ensure_config_loaded(m_game, ConfigCacheType::Items)) return;
    int sX = m_x;
    int sY = m_y;

    draw_tall_frame(tall_frame::stone, sX, sY, 5);   // "Item Upgrade"

    switch (m_mode) {
    case mode::gizon_upgrade:        DrawMode1_GizonUpgrade(sX, sY); break;
    case mode::in_progress:          DrawMode2_InProgress(sX, sY); break;
    case mode::success:              DrawMode3_Success(sX, sY); break;
    case mode::failed:               DrawMode4_Failed(sX, sY); break;
    case mode::select_upgrade_type:  DrawMode5_SelectUpgradeType(sX, sY); break;
    case mode::stone_upgrade:        DrawMode6_StoneUpgrade(sX, sY); break;
    case mode::item_lost:            DrawMode7_ItemLost(sX, sY); break;
    case mode::max_upgrade:          DrawMode8_MaxUpgrade(sX, sY); break;
    case mode::cannot_upgrade:       DrawMode9_CannotUpgrade(sX, sY); break;
    case mode::no_points:            DrawMode10_NoPoints(sX, sY); break;
    }
}

int DialogBox_ItemUpgrade::calculate_upgrade_cost(int item_index)
{
    if (player().m_item_list[item_index] == nullptr) return 0;

    const int level = player().m_item_list[item_index]->m_instance.stone_level();
    if (hb::shared::item::is_angelic_pendant(player().m_item_list[item_index]->m_id_num))
        return hb::shared::item::angelic_pendant_upgrade_cost(level);
    return level * (level + 6) / 8 + 2;
}

void DialogBox_ItemUpgrade::draw_item_preview(int sX, int sY, int item_index)
{
    if (player().m_item_list[item_index] == nullptr) return;

    const uint8_t item_color = player().m_item_list[item_index]->m_instance.item_color;
    CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[item_index]->m_id_num);
    auto upg_draw = hb::client::get_item_draw(m_game, cfg, item_atlas::pack);
    upg_draw.sprite->draw(sX + 134, sY + 182, upg_draw.frame, m_game->m_color_palette.tint(item_color));

    auto itemInfo = item_name_formatter::get().format(player().m_item_list[item_index].get());
    put_aligned_string_up(sX + 24, sX + 248, sY + 230 + 20, itemInfo.name, hb::client::dialog_text::style(hb::client::dialog_text::role::value));
    auto effect = itemInfo.effect_text();
    auto extra = itemInfo.extra_text();
    put_aligned_string(sX + 24, sX + 248, sY + 245 + 20, effect, hb::client::dialog_text::role::value);
    put_aligned_string(sX + 24, sX + 248, sY + 260 + 20, extra, hb::client::dialog_text::role::value);
}

void DialogBox_ItemUpgrade::DrawMode1_GizonUpgrade(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    uint32_t time = m_game->m_cur_time;
    int item_index = m_selected_item_index;
    std::string txt;

    draw_item_slot(m_game->get_panel_kit(), sX, sY);
    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 20 + 30, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.instructions.line_1"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 20 + 45, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.instructions.line_2"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 20 + 60, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.instructions.line_3"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
    hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 46);

    txt = hb::client::tr("ui.item_upgrade.points_available", {{"points", std::format("{}", m_game->on_game()->m_gizon_item_upgrade_left)}});
    put_aligned_string(sX + 24, sX + 248, sY + 100, txt, hb::client::dialog_text::role::value);

    if ((item_index != -1) && (player().m_item_list[item_index] != nullptr))
    {
        int value = calculate_upgrade_cost(item_index);

        txt = hb::client::tr("ui.item_upgrade.points_needed", {{"points", std::format("{}", value)}});
        if (m_game->on_game()->m_gizon_item_upgrade_left < value)
            put_aligned_string(sX + 24, sX + 248, sY + 115, txt, hb::client::dialog_text::role::warning);
        else
            put_aligned_string(sX + 24, sX + 248, sY + 115, txt, hb::client::dialog_text::role::value);

        draw_item_preview(sX, sY, item_index);

        if (m_game->on_game()->m_gizon_item_upgrade_left < value)
            hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 46);
        else
        {
            if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
                hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 47);
            else
                hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 46);
        }
    }
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 46);

    if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 17);
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 16);
}

void DialogBox_ItemUpgrade::DrawMode2_InProgress(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    uint32_t time = m_game->m_cur_time;
    int item_index = m_selected_item_index;

    if ((item_index != -1) && (player().m_item_list[item_index] == nullptr))
    {
        audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
        m_mode = mode::item_lost;
        return;
    }

    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 55 + 30 + 282 - 117 - 170, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.in_progress.summary"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 55 + 45 + 282 - 117 - 170, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.in_progress.wait_hint"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);

    if (item_index != -1)
    {
        draw_item_slot(m_game->get_panel_kit(), sX, sY);
        const uint8_t item_color = player().m_item_list[item_index]->m_instance.item_color;
        CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[item_index]->m_id_num);

        if (cfg)
        {
            auto upg2_draw = hb::client::get_item_draw(m_game, cfg->m_display_id, item_atlas::pack, cfg->sprite_is_female());
            upg2_draw.sprite->draw(sX + 134, sY + 182, upg2_draw.frame, m_game->m_color_palette.tint(item_color));

            if ((rand() % 5) == 0)
                upg2_draw.sprite->draw(sX + 134, sY + 182, upg2_draw.frame, hb::shared::sprite::DrawParams::alpha_blend(0.25f));
        }

        auto itemInfo2 = item_name_formatter::get().format(player().m_item_list[item_index].get());
        auto effect2 = itemInfo2.effect_text();
        auto extra2 = itemInfo2.extra_text();
        put_aligned_string_up(sX + 24, sX + 248, sY + 230 + 20, itemInfo2.name, hb::client::dialog_text::style(hb::client::dialog_text::role::value));
        put_aligned_string(sX + 24, sX + 248, sY + 245 + 20, effect2, hb::client::dialog_text::role::value);
        put_aligned_string(sX + 24, sX + 248, sY + 260 + 20, extra2, hb::client::dialog_text::role::value);
    }

    // Send upgrade command after 4 seconds
    if (((time - m_upgrade_start_time) / 1000 > 4)
        && (m_upgrade_start_time != 0))
    {
        m_upgrade_start_time = 0;
        {
        	auto pkt = hb::net::make_common_request<hb::net::PacketRequestItemIndex>(CommonType::UpgradeItem);
        	pkt.item_index = static_cast<uint8_t>(item_index);
        	m_game->send_game_packet(pkt);
        }
    }
}

void DialogBox_ItemUpgrade::set_outcome_caption(mode caption_mode, std::string_view key)
{
	m_caption_mode = caption_mode;
	m_caption_key = key;
}

std::string DialogBox_ItemUpgrade::outcome_caption() const
{
	if (m_caption_mode != m_mode || m_caption_key.empty()
		|| !hb::client::server_text::has_published_catalog()) return {};
	return hb::client::server_text::text(m_caption_key);
}

void DialogBox_ItemUpgrade::draw_outcome_caption(int s_x, int text_y)
{
	const auto localized = outcome_caption();
	if (localized.empty() && m_mode == mode::item_lost && m_caption_mode != mode::item_lost)
	{
		const auto style = hb::client::dialog_text::style(hb::client::dialog_text::role::value);
		hb::shared::text::draw_text_aligned(GameFont::Default, s_x + 24, text_y, 224, 15,
			hb::client::tr("ui.item_upgrade.item_lost.line_1"), style, hb::shared::text::Align::TopCenter);
		hb::shared::text::draw_text_aligned(GameFont::Default, s_x + 24, text_y + 15, 224, 15,
			hb::client::tr("ui.item_upgrade.item_lost.line_2"), style, hb::shared::text::Align::TopCenter);
		return;
	}
	const std::string_view caption = localized;
	if (caption.empty()) return;
	const auto line_break = caption.find('\n');
	const auto style = hb::client::dialog_text::style(hb::client::dialog_text::role::value);
	hb::shared::text::draw_text_aligned(GameFont::Default, s_x + 24, text_y, 224, 15,
		caption.substr(0, line_break), style, hb::shared::text::Align::TopCenter);
	if (line_break != std::string_view::npos)
		hb::shared::text::draw_text_aligned(GameFont::Default, s_x + 24, text_y + 15, 224, 15,
			caption.substr(line_break + 1), style, hb::shared::text::Align::TopCenter);
}

void DialogBox_ItemUpgrade::DrawMode3_Success(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    int item_index = m_selected_item_index;

    draw_outcome_caption(sX, sY + 80);

    if (item_index != -1)
    {
        draw_item_slot(m_game->get_panel_kit(), sX, sY);
        draw_item_preview(sX, sY, item_index);
    }

    if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_ItemUpgrade::DrawMode4_Failed(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    int item_index = m_selected_item_index;

    draw_outcome_caption(sX, sY + 80);

    if ((item_index != -1) && (player().m_item_list[item_index] == 0))
    {
        audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
        m_mode = mode::item_lost;
        return;
    }

    if (item_index != -1)
    {
        draw_item_slot(m_game->get_panel_kit(), sX, sY);
        draw_item_preview(sX, sY, item_index);
    }

    if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_ItemUpgrade::DrawMode5_SelectUpgradeType(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    put_wrapped_string(sX + 24, sX + 248, sY + 20 + 45, hb::client::tr("ui.item_upgrade.select_type"), hb::client::dialog_text::role::value);

    if (mouse_in(link_normal_upgrade))
    {
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 100, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.option"), hb::client::dialog_text::style(hb::client::dialog_text::role::button_hover), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 150, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.about.line_1"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 165, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.about.line_2"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 180, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.about.line_3"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 195, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.about.line_4"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 210, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.about.line_5"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 225, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.about.line_6"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 255, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.restriction.line_1"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 270, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.restriction.line_2"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
    }
    else
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 100, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.normal.option"), hb::client::dialog_text::style(hb::client::dialog_text::role::button), hb::shared::text::Align::TopCenter);

    if (mouse_in(link_majestic_upgrade))
    {
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 120, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.option"), hb::client::dialog_text::style(hb::client::dialog_text::role::button_hover), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 150, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.about.line_1"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 165, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.about.line_2"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 180, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.about.line_3"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 195, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.about.line_4"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 225, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.restriction.line_1"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 240, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.restriction.line_2"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
    }
    else
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 120, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.majestic.option"), hb::client::dialog_text::style(hb::client::dialog_text::role::button), hb::shared::text::Align::TopCenter);

    if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 17);
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 16);
}

void DialogBox_ItemUpgrade::DrawMode6_StoneUpgrade(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    int item_index = m_selected_item_index;
    int so_x = m_stone_xelima_count;
    int so_m = m_stone_merien_count;
    std::string txt;

    draw_item_slot(m_game->get_panel_kit(), sX, sY);
    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 20 + 30, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.stone.instructions.line_1"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 20 + 45, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.stone.instructions.line_2"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);
    hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 20 + 60, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.stone.instructions.line_3"), hb::client::dialog_text::style(hb::client::dialog_text::role::value), hb::shared::text::Align::TopCenter);

    if (so_x == 0)
    {
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 20 + 80, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.stone.armor_only"), hb::client::dialog_text::style(hb::client::dialog_text::role::warning), hb::shared::text::Align::TopCenter);
    }
    else
    {
        txt = hb::client::tr("ui.item_upgrade.weapon_upgrade_count", {{"count", std::format("{}", so_x)}});
        put_aligned_string(sX + 24, sX + 248, sY + 20 + 80, txt, hb::client::dialog_text::role::value);
    }

    if (so_m == 0)
    {
        hb::shared::text::draw_text_aligned(GameFont::Default, sX + 24, sY + 20 + 95, (sX + 248) - (sX + 24), 15, hb::client::tr("ui.item_upgrade.stone.weapon_only"), hb::client::dialog_text::style(hb::client::dialog_text::role::warning), hb::shared::text::Align::TopCenter);
    }
    else
    {
        txt = hb::client::tr("ui.item_upgrade.armor_upgrade_count", {{"count", std::format("{}", so_m)}});
        put_aligned_string(sX + 24, sX + 248, sY + 20 + 95, txt, hb::client::dialog_text::role::value);
    }

    hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 46);

    if (item_index != -1)
    {
        draw_item_preview(sX, sY, item_index);

        if ((mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
            hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 47);
        else
            hb::client::draw_text_button(m_game, sX + ui_layout::left_btn_x, sY + ui_layout::btn_y, 46);
    }

    if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 17);
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 16);
}

void DialogBox_ItemUpgrade::DrawMode7_ItemLost(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    draw_outcome_caption(sX, sY + 150);

    if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_ItemUpgrade::DrawMode8_MaxUpgrade(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    put_wrapped_string(sX + 24, sX + 248, sY + 20 + 130, outcome_caption(), hb::client::dialog_text::role::value);

    if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_ItemUpgrade::DrawMode9_CannotUpgrade(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    draw_outcome_caption(sX, sY + 150);

    if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_ItemUpgrade::DrawMode10_NoPoints(int sX, int sY)
{
    short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
    short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    put_wrapped_string(sX + 24, sX + 248, sY + 20 + 130, outcome_caption(), hb::client::dialog_text::role::value);

    if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
    else
        hb::client::draw_text_button(m_game, sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

bool DialogBox_ItemUpgrade::on_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
    short sX = m_x;
    short sY = m_y;
    int item_index = m_selected_item_index;

    switch (m_mode) {
    case mode::gizon_upgrade:
        if ((item_index != -1) && (player().m_item_list[item_index] != nullptr) && (mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x)
            && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
        {
            int value = calculate_upgrade_cost(item_index);
            if (m_game->on_game()->m_gizon_item_upgrade_left < value) break;

            audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
            audio_manager::get().play_game_sound(sound_type::effect, 44, 0);
            m_caption_key.clear();
            m_caption_mode = mode::in_progress;
            m_mode = mode::in_progress;
            m_upgrade_start_time = m_game->m_cur_time;
            return true;
        }
        if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x)
            && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
        {
            audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
            m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ItemUpgrade);
            return true;
        }
        break;

    case mode::success:
    case mode::failed:
    case mode::item_lost:
    case mode::max_upgrade:
    case mode::cannot_upgrade:
    case mode::no_points:
    case mode::need_stone:
        if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x)
            && (mouse_y > sY + ui_layout::btn_y) && (mouse_y < sY + ui_layout::btn_y + ui_layout::btn_size_y))
        {
            audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
            m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ItemUpgrade);
            return true;
        }
        break;

    case mode::select_upgrade_type:
        if (mouse_in(link_normal_upgrade))
        {
            audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
            int so_x = 0, so_m = 0;
            for (int i = 0; i < hb::shared::limits::MaxItems; i++)
                if (player().m_item_list[i] != 0)
                {
                    CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[i]->m_id_num);
                    if (!cfg) continue;
                    if (player().m_item_list[i]->m_id_num == 656) so_x++; // Stone of Xelima
                    if (player().m_item_list[i]->m_id_num == 657) so_m++; // Stone of Merien
                }

            if ((so_x > 0) || (so_m > 0))
            {
                m_mode = mode::stone_upgrade;
                m_stone_xelima_count = so_x;
                m_stone_merien_count = so_m;
            }
            else
            {
                event_list_manager::get().add_event(hb::client::tr("ui.item_upgrade.missing_xelima_or_merien"), 10);
                m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ItemUpgrade);
            }
            return true;
        }
        if (mouse_in(link_majestic_upgrade))
        {
            audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
            if (m_game->on_game()->m_gizon_item_upgrade_left > 0)
            {
                m_mode = mode::gizon_upgrade;
            }
            else
            {
                event_list_manager::get().add_event(hb::client::tr("ui.item_upgrade.no_points"), 10);
                m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ItemUpgrade);
            }
            return true;
        }
        if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x)
            && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
        {
            audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
            m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ItemUpgrade);
            return true;
        }
        break;

    case mode::stone_upgrade:
        if ((item_index != -1) && (mouse_x >= sX + ui_layout::left_btn_x) && (mouse_x <= sX + ui_layout::left_btn_x + ui_layout::btn_size_x)
            && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
        {
            audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
            audio_manager::get().play_game_sound(sound_type::effect, 44, 0);
            m_caption_key.clear();
            m_caption_mode = mode::in_progress;
            m_mode = mode::in_progress;
            m_upgrade_start_time = m_game->m_cur_time;
            return true;
        }
        if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x)
            && (mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
        {
            audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
            m_game->get_dialog_box_manager().disable_dialog_box(DialogBoxId::ItemUpgrade);
            return true;
        }
        break;
    }

    return false;
}

bool DialogBox_ItemUpgrade::on_item_drop()
{
	int item_id = CursorTarget::get_selected_id();
	if (item_id < 0 || item_id >= hb::shared::limits::MaxItems) return false;
	if (inventory_manager::get().warn_if_locked(item_id)) return false;
	if (player().m_Controller.get_command() < 0) return false;
	CItem* cfg = hb::client::get_item_config(m_game, player().m_item_list[item_id]->m_id_num);
	if (!cfg) return false;
	const bool purity_material = (m_mode == mode::stone_upgrade) && hb::shared::item::is_purity_material(cfg->m_id_num);
	if (cfg->get_equip_pos() == EquipPos::None && !purity_material) return false;

	switch (m_mode) {
	case mode::gizon_upgrade:
		inventory_manager::get().unlock_item(m_selected_item_index);
		m_selected_item_index = item_id;
		inventory_manager::get().lock_item(item_id);
		audio_manager::get().play_game_sound(sound_type::effect, 29, 0);
		break;

	case mode::stone_upgrade:
		inventory_manager::get().unlock_item(m_selected_item_index);
		m_selected_item_index = item_id;
		inventory_manager::get().lock_item(item_id);
		audio_manager::get().play_game_sound(sound_type::effect, 29, 0);
		break;
	}

	return true;
}

bool DialogBox_ItemUpgrade::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	m_mode = static_cast<mode>(type);
	m_selected_item_index = -1;
	m_upgrade_start_time = 0;
	m_caption_key.clear();
	m_caption_mode = mode::gizon_upgrade;
	return true;
}

bool DialogBox_ItemUpgrade::on_disable()
{
	{ int idx = m_selected_item_index;
	inventory_manager::get().unlock_item(idx); }
	return true;
}
