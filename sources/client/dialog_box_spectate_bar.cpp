#include "dialog_box_spectate_bar.h"
#include "game.h"
#include "spectate_view.h"
#include "dialog_box_manager.h"
#include "global_def.h"
#include "audio_manager.h"
#include "input.h"
#include "localization.h"
#include "menu_tab_kit.h"
#include "panel_kit.h"
#include "ccontrols.h"
#include "common_types.h"
#include <array>
#include <cmath>
#include <string>

/// <summary>The spectate bar's layout, in dialog-relative pixels, and its helpers.</summary>
namespace hb::client::spectate_bar
{
	constexpr int bar_w = 360;
	constexpr int top_h = 48;           // the name, side and buttons row
	constexpr int frame_margin = 13;    // the buttons' margin to the frame edge, kept all round
	constexpr int check_size = 13;
	constexpr int check_y = top_h - 6;  // under the buttons' bottom margin, so the row hugs the name lines above
	constexpr int bar_h = check_y + check_size + frame_margin;
	constexpr int bar_margin = 4;   // above the chat input line
	constexpr int arrow_w = 32;
	constexpr int button_h = hb::client::regular_button.y;
	constexpr int button_y = (top_h - button_h) / 2;
	constexpr int edge = 14;
	constexpr int gap = 6;
	constexpr int prev_x = edge;
	constexpr int leave_x = bar_w - edge - hb::client::regular_button.x;
	constexpr int next_x = leave_x - gap - arrow_w;
	constexpr int text_x1 = prev_x + arrow_w + gap;
	constexpr int text_x2 = next_x - gap;
	constexpr int name_y = 10;
	constexpr int side_y = 25;
	constexpr int check_x = edge;
	constexpr int check_text_x = check_x + check_size + gap;
	constexpr int check_text_y = check_y - 2;   // the text's top, which centres the line on the box (measured live)

	/// <summary>How long the auto-cycle waits before it moves to the next player (HH-0719). Not a client setting: the
	/// client's settings have no gameplay section.</summary>
	constexpr std::uint32_t auto_cycle_interval_ms = 120000;

	/// <summary>The kit buttons' click sound.</summary>
	static void play_click()
	{
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}

	/// <summary>The watched player's side and place in the cycle, e.g. "Aresden - 2 of 5".</summary>
	/// <tags>spectate, text</tags>
	static std::string side_line(const hb::client::spectate::watched_player& player)
	{
		static constexpr std::array<std::string_view, 3> side_keys = {
			"ui.spectate.side.traveller", "ui.spectate.side.aresden", "ui.spectate.side.elvine"};
		std::string line = hb::client::tr(side_keys[player.side < side_keys.size() ? player.side : 0]);
		if ((player.position > 0) && (player.count > 0))
			line += hb::client::tr("ui.spectate.place",
				{{"position", std::to_string(player.position)}, {"count", std::to_string(player.count)}});
		return line;
	}

	/// <summary>The dialog's height plus the gap below it: it sits above the chat input line, which sits on the HUD panel
	/// (y 479 in the 800x600 UI rect).</summary>
	static int height_above_bottom()
	{
		return (LOGICAL_HEIGHT() - CHAT_INPUT_Y()) + bar_margin + bar_h;
	}
}

namespace bar = hb::client::spectate_bar;

DialogBox_SpectateBar::DialogBox_SpectateBar(CGame* game)
	: IDialogBox(DialogBoxId::SpectateBar, game)
{
	set_default_rect((LOGICAL_WIDTH() - bar::bar_w) / 2, LOGICAL_HEIGHT() - bar::height_above_bottom(), bar::bar_w, bar::bar_h);
	m_can_close_on_right_click = false;

	m_controls.set_click_sound(bar::play_click);
	m_frame = m_controls.add<cc::panel>(1, cc::rect{0, 0, bar::bar_w, bar::bar_h});
	const hb::client::panel_kit& kit = game->get_panel_kit();
	const auto add_button = [&](int id, int x, int w, std::string_view key, std::string_view sub)
	{
		auto* button = m_frame->add<cc::button>(id, cc::rect{x, bar::button_y, w, bar::button_h});
		button->set_render_handler(hb::client::kit_button_handler(kit, [key] { return hb::client::tr(key); }, nullptr, &m_alpha));
		button->set_on_click([this, game, sub](int)
		{
			hb::client::spectate::send_command(game, sub);
			restart_auto_cycle();
		});
	};
	add_button(2, bar::prev_x, bar::arrow_w, "ui.spectate.prev", "prev");
	add_button(3, bar::next_x, bar::arrow_w, "ui.spectate.next", "next");
	add_button(4, bar::leave_x, hb::client::regular_button.x, "ui.spectate.leave", "leave");

	m_auto_cycle = m_frame->add<cc::check_box>(5, cc::rect{bar::check_x, bar::check_y, bar::check_size, bar::check_size});
	m_auto_cycle->set_on_change([this](int, bool checked)
	{
		if (checked) restart_auto_cycle();
	});
	hb::client::skin_check_box(*m_auto_cycle, kit);
}

void DialogBox_SpectateBar::restart_auto_cycle()
{
	m_auto_cycle_start_ms = GameClock::get_time_ms();
}

cc::input_state DialogBox_SpectateBar::controls_input()
{
	namespace input = hb::shared::input;
	cc::input_state state;
	const bool left = input::is_mouse_button_down(input::MouseButton::Left);
	const bool ours = !input::is_suppressed() && (manager().dialog_at_mouse() == DialogBoxId::SpectateBar);
	if (left && !m_prev_left)
		m_press_ours = ours;
	m_prev_left = left;
	if (left ? m_press_ours : ours)
	{
		state.mouse_x = input::get_mouse_x();
		state.mouse_y = input::get_mouse_y();
		state.mouse_left_down = left;
	}
	else
	{
		state.mouse_x = -10000;
		state.mouse_y = -10000;
	}
	return state;
}

void DialogBox_SpectateBar::on_update()
{
	// Centred above the HUD panel, which keeps to the window's bottom edge (a widescreen window is wider than the UI rect)
	if (m_game->m_Renderer)
	{
		const hb::shared::render::screen_extent extent = m_game->m_Renderer->get_screen_extent();
		m_x = static_cast<short>((LOGICAL_WIDTH() - bar::bar_w) / 2);
		m_y = static_cast<short>(std::lround(extent.y + extent.height) - bar::height_above_bottom());
	}
	m_frame->set_local_bounds({m_x, m_y, bar::bar_w, bar::bar_h});
	m_alpha = hb::client::dialog_alpha();
	m_frame->walk([this](cc::control& c) { c.set_opacity(m_alpha); });
	const std::uint32_t now = GameClock::get_time_ms();
	m_controls.update(controls_input(), now);
	if (m_auto_cycle->is_checked() && ((now - m_auto_cycle_start_ms) >= bar::auto_cycle_interval_ms))
	{
		hb::client::spectate::send_command(m_game, "next");
		restart_auto_cycle();
	}
}

void DialogBox_SpectateBar::on_draw()
{
	const hb::client::kit_dialog frame(m_game->get_panel_kit(), hb::client::kit_point{bar::bar_w, bar::bar_h},
		hb::client::kit_point{m_x, m_y}, m_alpha);
	const hb::client::spectate::watched_player& player = hb::client::spectate::watched();
	put_aligned_string(m_x + bar::text_x1, m_x + bar::text_x2, m_y + bar::name_y, player.name, hb::client::dialog_text::role::heading);
	put_aligned_string(m_x + bar::text_x1, m_x + bar::text_x2, m_y + bar::side_y, bar::side_line(player), hb::client::dialog_text::role::label);
	clip_content(m_x, m_y, {0, 0, bar::bar_w, bar::bar_h});
	put_string(m_x + bar::check_text_x, m_y + bar::check_text_y, hb::client::tr("ui.spectate.auto_cycle"), hb::client::dialog_text::role::label);
	m_controls.render();
}

bool DialogBox_SpectateBar::on_click()
{
	// The controls act on the release themselves (on_update); the click stays with the bar
	return true;
}

PressResult DialogBox_SpectateBar::on_press()
{
	// Nothing on the bar starts a drag or reaches the world
	return PressResult::ScrollClaimed;
}

bool DialogBox_SpectateBar::on_enable(int, int64_t, int, std::string_view)
{
	// Auto-cycle starts off with every spectate
	m_auto_cycle->set_checked(false);
	// The click that was down when the bar came up is not a click on its buttons
	m_controls.discard_pending_input(controls_input());
	return true;
}
