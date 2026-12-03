// TESTER MENU — entire file is tester-only
#include "build_flags.h"
#include "fixed_text.h"
#ifdef TESTER_ONLY
#include "dialog_box_tester_menu.h"
#include "game.h"
#include "global_def.h"
#include "map_names.h"
#include "localization.h"
#include "sprite_id.h"
#include "net_messages.h"
#include "packet_send_helpers.h"

#include "game_fonts.h"
#include "text_lib_ext.h"
#include <string_view>
#include <algorithm>
#include <iterator>
#include <string>
#include "input.h"
#include "audio_manager.h"
#include "ui_edges.h"

using namespace hb::shared::net;
using namespace hb::client::sprite_id;

DialogBox_TesterMenu::DialogBox_TesterMenu(CGame* game)
	: IDialogBox(DialogBoxId::TesterMenu, game)
{
	set_default_rect(0, 0, 258, 339);
	m_can_close_on_right_click = true;
}

int DialogBox_TesterMenu::get_hovered_row(short sX, short sY, short mouse_x, short mouse_y, int count, int scroll, int row_h) const
{
	if (mouse_x < sX + row_x1 || mouse_x > sX + row_x2) return -1;

	for (int i = 0; i < count; i++)
	{
		int y_top = sY + first_row_y + i * row_h;
		int y_bot = y_top + row_h - 1;
		if (mouse_y >= y_top && mouse_y <= y_bot)
			return i + scroll;
	}
	return -1;
}

void DialogBox_TesterMenu::draw_main_menu(short sX, short sY, short /*size_x*/)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	const std::string_view action_labels[] = {
		hb::client::tr("ui.tester_menu.action.reset_stats"),
		hb::client::tr("ui.tester_menu.action.add_contribution"),
		hb::client::tr("ui.tester_menu.action.add_majestics"),
		hb::client::tr("ui.tester_menu.action.add_eks"),
		hb::client::tr("ui.tester_menu.action.add_gold"),
		hb::client::tr("ui.tester_menu.action.add_crits"),
		hb::client::tr("ui.tester_menu.action.max_skills"),
		hb::client::tr("ui.tester_menu.action.set_level"),
		hb::client::tr("ui.tester_menu.action.create_item"),
		hb::client::tr("ui.tester_menu.action.teleport"),
	};
	static_assert(std::size(action_labels) == action_count);
	int hovered = get_hovered_row(sX, sY, mouse_x, mouse_y, action_count);
	for (int i = 0; i < action_count; i++)
	{
		int y = sY + first_row_y + i * row_height;
		auto color = (i == hovered) ? hb::client::dialog_text::role::selected : hb::client::dialog_text::role::body;
		hb::shared::text::draw_text_aligned(GameFont::Default,
			sX + row_x1, y, (sX + row_x2) - (sX + row_x1), 15,
			action_labels[i],
			hb::client::dialog_text::style(color),
			hb::shared::text::Align::TopCenter);
	}

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) &&
		(mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
		draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 1);
	else
		draw_text_button(sX + ui_layout::right_btn_x, sY + ui_layout::btn_y, 0);
}

void DialogBox_TesterMenu::draw_level_picker(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	// Level display: the standard font over the kit frame (as the page's other text)
	auto level_str = hb::client::tr("ui.tester_menu.level.selected", {{"level", std::to_string(m_selected_level)}});
	put_aligned_string(sX, sX + size_x, sY + 100, level_str, hb::client::dialog_text::role::value);

	constexpr int btn_w = 40;
	constexpr int btn_gap = 8;
	constexpr int total_w = btn_w * 4 + btn_gap * 3;
	int btn_start_x = sX + (size_x - total_w) / 2;
	int btn_y = sY + 160;

	constexpr std::string_view labels[] = { "-10", "-1", "+1", "+10" };
	for (int i = 0; i < 4; i++)
	{
		int bx = btn_start_x + i * (btn_w + btn_gap);
		bool hover = (mouse_x >= bx && mouse_x <= bx + btn_w && mouse_y >= btn_y && mouse_y <= btn_y + 18);
		auto color = hover ? hb::client::dialog_text::role::button_hover : hb::client::dialog_text::role::button;
		hb::shared::text::draw_text_aligned(GameFont::Default,
			bx, btn_y, btn_w, 15,
			labels[i],
			hb::client::dialog_text::style(color),
			hb::shared::text::Align::TopCenter);
	}

	int apply_x = sX + (size_x - 50) / 2;
	int apply_y = sY + 220;
	bool apply_hover = (mouse_x >= apply_x && mouse_x <= apply_x + 50 && mouse_y >= apply_y && mouse_y <= apply_y + 18);
	hb::shared::text::draw_text_aligned(GameFont::Default,
		apply_x, apply_y, 50, 15,
		hb::client::tr("ui.button.apply"),
		hb::client::dialog_text::style(apply_hover ? hb::client::dialog_text::role::button_hover : hb::client::dialog_text::role::button),
		hb::shared::text::Align::TopCenter);

	int back_x = sX + (size_x - 50) / 2;
	int back_y = sY + 260;
	bool back_hover = (mouse_x >= back_x && mouse_x <= back_x + 50 && mouse_y >= back_y && mouse_y <= back_y + 18);
	hb::shared::text::draw_text_aligned(GameFont::Default,
		back_x, back_y, 50, 15,
		hb::client::tr("ui.button.back"),
		hb::client::dialog_text::style(back_hover ? hb::client::dialog_text::role::button_hover : hb::client::dialog_text::role::button),
		hb::shared::text::Align::TopCenter);
}

void DialogBox_TesterMenu::draw_teleport_page(short sX, short sY, short size_x)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int list_x = sX + row_x1;
	int list_w = row_x2 - row_x1;

	if (m_map_count == 0)
	{
		put_aligned_string(sX, sX + size_x, sY + 40, hb::client::tr("ui.tester_menu.teleport.loading_maps"), hb::client::dialog_text::role::value);
	}
	else
	{
		auto status = hb::client::localization::get().count("ui.tester_menu.teleport.map_count", m_map_count);
		put_aligned_string(sX, sX + size_x, sY + 35, status.c_str(), hb::client::dialog_text::role::value);

		if (m_map_count > visible_map_rows)
		{
			auto scroll_info = hb::client::tr("ui.tester_menu.teleport.map_range", {
				{"first", std::to_string(m_map_scroll + 1)},
				{"last", std::to_string(std::min(m_map_scroll + visible_map_rows, m_map_count))},
				{"total", std::to_string(m_map_count)},
			});
			put_aligned_string(sX, sX + size_x, sY + 48, scroll_info.c_str(), hb::client::dialog_text::role::value);
		}

		int rows_to_show = std::min(visible_map_rows, m_map_count - m_map_scroll);
		int hovered = get_hovered_row(sX, sY, mouse_x, mouse_y, rows_to_show, m_map_scroll, map_row_height);

		for (int i = 0; i < rows_to_show; i++)
		{
			int idx = m_map_scroll + i;
			int row_y = sY + first_row_y + i * map_row_height;
			if (idx == hovered)
				m_game->m_Renderer->draw_rect_filled(list_x, row_y, list_w, map_row_height - 1, hb::shared::render::Color(90, 75, 45, 180));
			int y = row_y + (map_row_height - 15) / 2;
			auto color = (idx == hovered) ? hb::client::dialog_text::role::selected : hb::client::dialog_text::role::body;
			const std::string label = hb::client::map_names::get_full_display_title(hb::client::read_fixed_text(m_maps[idx].name));
			put_aligned_string(list_x, list_x + list_w, y, label, color);
		}
	}

	int back_x = sX + (size_x - 50) / 2;
	int back_y = sY + 300;
	bool back_hover = (mouse_x >= back_x && mouse_x <= back_x + 50 && mouse_y >= back_y && mouse_y <= back_y + 18);
	hb::shared::text::draw_text_aligned(GameFont::Default,
		back_x, back_y, 50, 15,
		hb::client::tr("ui.button.back"),
		hb::client::dialog_text::style(back_hover ? hb::client::dialog_text::role::button_hover : hb::client::dialog_text::role::button),
		hb::shared::text::Align::TopCenter);
}

void DialogBox_TesterMenu::on_draw()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short z = static_cast<short>(hb::shared::input::get_mouse_wheel_delta());
	short sX = m_x;
	short sY = m_y;
	short size_x = m_size_x;

	// The panel kit frame (as the skill dialog's, the same Game2 frame 0) with the standard red title
	const std::string_view title = m_page == 0
		? hb::client::tr("ui.tester_menu.title")
		: m_page == 1 ? hb::client::tr("ui.tester_menu.level.title") : hb::client::tr("ui.tester_menu.action.teleport");
	const hb::client::kit_dialog kit(m_game->get_panel_kit(), kit_layout::tall_size, hb::client::kit_point{sX, sY});
	kit.title(title, 20, kit_layout::title_fill, "divider_wave", 14);
	kit.inset(kit_layout::tall_panel);
	clip_content(sX, sY, kit_layout::tall_panel);

	if (m_page == 0)
		draw_main_menu(sX, sY, size_x);
	else if (m_page == 1)
		draw_level_picker(sX, sY, size_x);
	else
		draw_teleport_page(sX, sY, size_x);

	if (m_page == 2 && z != 0 && m_map_count > visible_map_rows)
	{
		if (z > 0)
			m_map_scroll = std::max(0, m_map_scroll - 1);
		else
			m_map_scroll = std::min(m_map_count - visible_map_rows, m_map_scroll + 1);
	}
}

bool DialogBox_TesterMenu::on_click_main_menu(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	int row = get_hovered_row(sX, sY, mouse_x, mouse_y, action_count);
	if (row >= 0)
	{
		if (row == 7) // Set level
		{
			m_selected_level = player().m_level;
			m_page = 1;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		if (row == 8) // Create item
		{
			m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::ItemCreator, 0, 0, 0);
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
		if (row == 9) // Teleport
		{
			m_page = 2;
			m_map_scroll = 0;
			m_map_count = 0;
			send_game_packet(hb::net::make_common_request<hb::net::PacketRequestTesterCommand>(CommonType::TesterMapList));
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}

		{
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestTesterCommand>(CommonType::TesterAction);
			pkt.v1 = row;
			send_game_packet(pkt);
		}
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	if ((mouse_x >= sX + ui_layout::right_btn_x) && (mouse_x <= sX + ui_layout::right_btn_x + ui_layout::btn_size_x) &&
		(mouse_y >= sY + ui_layout::btn_y) && (mouse_y <= sY + ui_layout::btn_y + ui_layout::btn_size_y))
	{
		disable_this_dialog();
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_TesterMenu::on_click_level_picker(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short size_x = m_size_x;

	constexpr int btn_w = 40;
	constexpr int btn_gap = 8;
	constexpr int total_w = btn_w * 4 + btn_gap * 3;
	int btn_start_x = sX + (size_x - total_w) / 2;
	int btn_y = sY + 160;

	int deltas[] = { -10, -1, 1, 10 };
	for (int i = 0; i < 4; i++)
	{
		int bx = btn_start_x + i * (btn_w + btn_gap);
		if (mouse_x >= bx && mouse_x <= bx + btn_w && mouse_y >= btn_y && mouse_y <= btn_y + 18)
		{
			m_selected_level = std::clamp(m_selected_level + deltas[i], 1, m_game->m_max_level);
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
	}

	int apply_x = sX + (size_x - 50) / 2;
	int apply_y = sY + 220;
	if (mouse_x >= apply_x && mouse_x <= apply_x + 50 && mouse_y >= apply_y && mouse_y <= apply_y + 18)
	{
		{
			auto pkt = hb::net::make_common_request<hb::net::PacketRequestTesterCommand>(CommonType::TesterAction);
			pkt.v1 = 7;
			pkt.v2 = m_selected_level;
			send_game_packet(pkt);
		}
		m_page = 0;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	int back_x = sX + (size_x - 50) / 2;
	int back_y = sY + 260;
	if (mouse_x >= back_x && mouse_x <= back_x + 50 && mouse_y >= back_y && mouse_y <= back_y + 18)
	{
		m_page = 0;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_TesterMenu::on_click_teleport(short sX, short sY)
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short size_x = m_size_x;

	if (m_map_count > 0)
	{
		int rows_to_show = std::min(visible_map_rows, m_map_count - m_map_scroll);
		int clicked = get_hovered_row(sX, sY, mouse_x, mouse_y, rows_to_show, m_map_scroll, map_row_height);
		if (clicked >= 0 && clicked < m_map_count)
		{
			{
				auto pkt = hb::net::make_common_request<hb::net::PacketRequestTesterCommand>(CommonType::TesterAction);
				pkt.v1 = 9;
				hb::client::write_fixed_text(pkt.text, hb::client::read_fixed_text(m_maps[clicked].name));
				send_game_packet(pkt);
			}
			m_page = 0;
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
			return true;
		}
	}

	int back_x = sX + (size_x - 50) / 2;
	int back_y = sY + 300;
	if (mouse_x >= back_x && mouse_x <= back_x + 50 && mouse_y >= back_y && mouse_y <= back_y + 18)
	{
		m_page = 0;
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		return true;
	}

	return false;
}

bool DialogBox_TesterMenu::on_click()
{
	short mouse_x = static_cast<short>(hb::shared::input::get_mouse_x());
	short mouse_y = static_cast<short>(hb::shared::input::get_mouse_y());
	short sX = m_x;
	short sY = m_y;

	if (m_page == 0)
		return on_click_main_menu(sX, sY);
	else if (m_page == 1)
		return on_click_level_picker(sX, sY);
	else
		return on_click_teleport(sX, sY);
}

void DialogBox_TesterMenu::receive_map_list(const hb::net::PacketNotifyTesterMapListResult* pkt)
{
	m_map_count = std::clamp(static_cast<int>(pkt->count), 0, 100);
	std::ranges::copy(pkt->entries, m_maps);
	m_map_scroll = 0;
}

bool DialogBox_TesterMenu::on_enable(int type, int64_t v1, int v2, std::string_view string)
{
	if (is_enabled()) return true;
	int tester_x = hb::client::ui_edges().right - 258 - 10;
	int tester_y = LOGICAL_HEIGHT() - 339 - ICON_PANEL_HEIGHT() - 10;
	if (m_game->get_dialog_box_manager().is_enabled(DialogBoxId::LevelUpSetting))
		tester_y -= 30;
	m_x = tester_x;
	m_y = tester_y;
	return true;
}
#endif // TESTER_ONLY
