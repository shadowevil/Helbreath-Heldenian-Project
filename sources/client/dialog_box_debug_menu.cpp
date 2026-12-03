#include "dialog_box_debug_menu.h"

#ifdef DEF_CLAUDE_TESTING
#include "game.h"
#include "client_npc_config.h"
#include "asset_library.h"
#include "log.h"
#include "localization.h"
#include "dialog_box_manager.h"
#include "global_def.h"
#include "audio_manager.h"
#include "config_manager.h"
#include "input.h"
#include "panel_kit.h"
#include "ccontrols.h"
#include "animation/animation_data.h"
#include "animation/tuning.h"
#include "map_data.h"
#include "player.h"
#include "game/action/action_def.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>

namespace tune = hb::client::animation;

// The System Menu's tab column and pane, sharing its kit (menu_tab_kit.h)
constexpr int dlg_w = 420;
constexpr int dlg_h = 292;
constexpr hb::client::kit_rect tab_column{14, 42, 96, 234};
constexpr hb::client::kit_rect pane{116, 42, 290, 234};
constexpr int tab_w = hb::client::regular_button.x;
constexpr int tab_h = hb::client::regular_button.y;
constexpr int tab_x = tab_column.x + (tab_column.w - tab_w) / 2;
constexpr int tab_y = 51;
constexpr int tab_step = 26;
constexpr int ctl_x = 248;
constexpr int ctl_w = 140;
constexpr int title_y = 22;
constexpr int test_tab_count = 0;   // placeholder tabs after Animation, for checking the column's overflow (0 = none)

/// <summary>Where the pages' rows sit (a row's y is its text's cap middle; controls sit 8 px above it).</summary>
/// <tags>debug menu, layout</tags>
static hb::client::menu_layout page_layout()
{
	hb::client::menu_layout layout;
	layout.head_x = pane.x + 10;
	layout.head_w = pane.w - 30;   // clear of the scrollbar
	layout.label_x = pane.x + 14;
	layout.ctl_x = ctl_x;
	layout.ctl_w = ctl_w;
	layout.first_row_y = pane.y + 12;
	return layout;
}

constexpr int tune_speeds[] = {100, 50, 25, 10, 5};   // percent of the clip's speed
namespace hb::client::debug_menu_controls
{
	namespace control_id
	{
		enum type
		{
			frame = 1,
		};
	}
}

static void play_click()
{
	audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
}

/// <summary>Returns the display label for a numeric animation action slot.</summary>
static std::string tune_action_name(int action)
{
	switch (action)
	{
	case hb::shared::action::Type::stop: return hb::client::tr("ui.debug_menu.animation.action_name.stop");
	case hb::shared::action::Type::Move: return hb::client::tr("ui.debug_menu.animation.action_name.move");
	case hb::shared::action::Type::Run: return hb::client::tr("ui.debug_menu.animation.action_name.run");
	case hb::shared::action::Type::Attack: return hb::client::tr("ui.debug_menu.animation.action_name.attack");
	case hb::shared::action::Type::Magic: return hb::client::tr("ui.debug_menu.animation.action_name.magic");
	case hb::shared::action::Type::GetItem: return hb::client::tr("ui.debug_menu.animation.action_name.get_item");
	case hb::shared::action::Type::Damage: return hb::client::tr("ui.debug_menu.animation.action_name.damage");
	case hb::shared::action::Type::DamageMove: return hb::client::tr("ui.debug_menu.animation.action_name.damage_move");
	case hb::shared::action::Type::AttackMove: return hb::client::tr("ui.debug_menu.animation.action_name.attack_move");
	case hb::shared::action::Type::Dying: return hb::client::tr("ui.debug_menu.animation.action_name.dying");
	default:
		return hb::client::tr("ui.debug_menu.animation.action_fallback", {{"action", std::to_string(action)}});
	}
}

DialogBox_DebugMenu::DialogBox_DebugMenu(CGame* game)
	: IDialogBox(DialogBoxId::DebugMenu, game)
	, m_rows(game->get_panel_kit(), page_layout(), &m_alpha)
{
	set_default_rect(212, 67, dlg_w, dlg_h);
	build_controls();
}

// =============================================================================
// BUILDING
// =============================================================================
void DialogBox_DebugMenu::build_controls()
{
	m_controls.set_click_sound(play_click);
	m_frame = m_controls.add<cc::panel>(hb::client::debug_menu_controls::control_id::frame, cc::rect{0, 0, dlg_w, dlg_h});

	hb::client::menu_tab_kit::geometry geo;
	geo.column = tab_column;
	geo.pane = pane;
	geo.dialog_w = dlg_w;
	geo.dialog_h = dlg_h;
	geo.tab_x = tab_x;
	geo.tab_y = tab_y;
	geo.tab_w = tab_w;
	geo.tab_h = tab_h;
	geo.tab_step = tab_step;
	geo.tab_bottom = tab_column.y + tab_column.h - 6;
	m_tabs = std::make_unique<hb::client::menu_tab_kit>(m_game->get_panel_kit(), m_rows, m_frame, geo, &m_alpha);

	m_tabs->add_tab(hb::client::tr("ui.debug_menu.animation.tab"), [this](cc::panel* page) { build_animation(page); });
	// Overflow check: set test_tab_count above 8 to add that many placeholder tabs (a heading and a long page of rows)
	for (int i = 1; i <= test_tab_count; i++)
	{
		m_tabs->add_tab(hb::client::tr("ui.debug_menu.test.tab_label", {{"tab", std::to_string(i)}}), [this, i](cc::panel* page)
		{
			m_rows.add_heading(page, hb::client::tr("ui.debug_menu.test.placeholder"));
			for (int row = 1; row <= 6 + i; row++)
				m_rows.add_info(page, hb::client::tr("ui.debug_menu.test.row_label", {{"row", std::to_string(row)}}),
					[i] { return hb::client::tr("ui.debug_menu.test.row_value", {{"tab", std::to_string(i)}}); });
		});
	}
	m_tabs->finish();
}

void DialogBox_DebugMenu::build_animation(cc::panel* page)
{
	tune::tuning& view = tune::tuning::get();
	const auto rehold = [this, &view](uint16_t object_id)
	{
		const int speed = tune_speeds[std::clamp(m_tune_speed->selected(), 0, static_cast<int>(std::size(tune_speeds)) - 1)];
		view.hold(object_id, std::max(0, m_tune_action->selected()),
			static_cast<hb::shared::direction::direction>(std::max(0, m_tune_dir->selected()) + 1), speed / 100.0, view.loop());
	};

	m_rows.add_heading(page, hb::client::tr("ui.debug_menu.animation.heading"));
	m_tune_entity = m_rows.add_dropdown(page, hb::client::tr("ui.debug_menu.animation.entity"), [this, rehold, &view](int i)
	{
		if (i >= 1 && i <= static_cast<int>(m_tune_ids.size()))
			rehold(m_tune_ids[i - 1]);
		else
			view.release();
	});
	m_tune_entity->set_options({hb::client::tr("ui.debug_menu.animation.no_entity")});

	m_tune_action = m_rows.add_dropdown(page, hb::client::tr("ui.debug_menu.animation.action"), [rehold, &view](int)
	{
		if (view.object_id() != 0)
			rehold(view.object_id());
	});
	std::vector<std::string> actions;
	for (int action = 0; action < hb::client::config::TotalAction; action++)
		actions.push_back(tune_action_name(action));
	m_tune_action->set_options(std::move(actions), hb::shared::action::Type::Attack);

	m_tune_dir = m_rows.add_dropdown(page, hb::client::tr("ui.debug_menu.animation.facing"), [rehold, &view](int)
	{
		if (view.object_id() != 0)
			rehold(view.object_id());
	});
	m_tune_dir->set_options({
		hb::client::tr("ui.debug_menu.animation.facing.north"),
		hb::client::tr("ui.debug_menu.animation.facing.north_east"),
		hb::client::tr("ui.debug_menu.animation.facing.east"),
		hb::client::tr("ui.debug_menu.animation.facing.south_east"),
		hb::client::tr("ui.debug_menu.animation.facing.south"),
		hb::client::tr("ui.debug_menu.animation.facing.south_west"),
		hb::client::tr("ui.debug_menu.animation.facing.west"),
		hb::client::tr("ui.debug_menu.animation.facing.north_west"),
	}, 4);

	m_tune_speed = m_rows.add_dropdown(page, hb::client::tr("ui.debug_menu.animation.speed"), [&view](int i)
	{
		view.set_speed(tune_speeds[std::clamp(i, 0, static_cast<int>(std::size(tune_speeds)) - 1)] / 100.0);
	});
	std::vector<std::string> speeds;
	for (const int speed : tune_speeds)
		speeds.push_back(hb::client::tr("ui.debug_menu.animation.speed_option", {{"value", std::to_string(speed)}}));
	m_tune_speed->set_options(std::move(speeds));

	m_rows.track(m_rows.add_check(page, hb::client::tr("ui.debug_menu.animation.loop"), [&view](bool on) { view.set_loop(on); }), [&view] { return view.loop(); });
	m_rows.track(m_rows.add_check(page, hb::client::tr("ui.debug_menu.animation.paused"), [&view](bool on) { view.set_paused(on); }), [&view] { return view.paused(); });
	m_rows.add_info(page, hb::client::tr("ui.debug_menu.animation.frame"), [&view]
	{
		return view.object_id() != 0
			? hb::client::tr("ui.debug_menu.animation.frame_readout", {
				{"frame", std::to_string(view.frame())}, {"milliseconds", std::to_string(view.frame_ms())}})
			: std::string("-");
	});

	m_rows.add_label(page, hb::client::tr("ui.debug_menu.animation.step_frame"));
	for (const int step : {-1, 1})
	{
		m_rows.add_button(page, step < 0 ? ctl_x : ctl_x + 36, {32, 18}, step < 0 ? "<" : ">")->set_on_click([&view, step](int)
		{
			view.seek(std::max(0, view.frame() + step));
		});
	}
	m_rows.skip_row(1);   // a button is taller than a row

	m_rows.add_label(page, hb::client::tr("ui.debug_menu.animation.clips"));
	m_rows.add_button(page, ctl_x, hb::client::regular_button, hb::client::tr("ui.debug_menu.animation.reload"))->set_on_click([this, &view](int)
	{
		bool loaded = false;
		try
		{
			loaded = tune::library::get().load(hb::client::asset_library::get().read_text("general/config/animations.json"));
		}
		catch (const std::exception& e)
		{
			hb::logger::error("animations reload: {}", e.what());
		}
		view.restart();
		m_tune_reload = loaded ? hb::client::tr("ui.debug_menu.animation.reload_success") : hb::client::tr("ui.debug_menu.animation.reload_failed");
	});
	m_rows.skip_row(2);
	m_rows.add_button(page, ctl_x, hb::client::regular_button, hb::client::tr("ui.debug_menu.animation.release"))->set_on_click([&view](int) { view.release(); });
	m_rows.skip_row();
	m_rows.add_info(page, hb::client::tr("ui.debug_menu.animation.last_reload"), [this] { return m_tune_reload; });
}

// =============================================================================
// PER FRAME
// =============================================================================
void DialogBox_DebugMenu::sync_animation()
{
	const tune::tuning& view = tune::tuning::get();
	// The entity rows: every loaded entity but the local player (d-040), by id; rebuilt only while the list is closed
	if (!m_tune_entity->is_open() && m_game->m_map_data && m_game->m_player)
	{
		std::vector<std::pair<uint16_t, std::string>> found;
		const int self = m_game->m_player->m_player_object_id;
		for (int x = 0; x < hb::client::config::MapDataSizeX; x++)
		{
			for (int y = 0; y < hb::client::config::MapDataSizeY; y++)
			{
				const CTile& cell = m_game->m_map_data->m_data[x][y];
				if (cell.m_owner_type == 0 || cell.m_object_id == 0 || cell.m_object_id == self)
					continue;
				const std::string name = cell.m_npc_config_id >= 0 ? hb::client::get_npc_config_name_by_id(m_game, cell.m_npc_config_id)
					: cell.m_owner_name;
				found.emplace_back(cell.m_object_id, hb::client::tr("ui.debug_menu.animation.entity_option",
					{{"name", name}, {"object_id", std::to_string(cell.m_object_id)}}));
			}
		}
		std::sort(found.begin(), found.end());
		std::vector<uint16_t> ids;
		for (const auto& entry : found)
			ids.push_back(entry.first);
		const auto& options = m_tune_entity->options();
		const bool labels_match = options.size() == found.size() + 1
			&& std::equal(found.begin(), found.end(), options.begin() + 1,
				[](const auto& entry, const auto& label) { return entry.second == label; });
		if (ids != m_tune_ids || !labels_match)
		{
			std::vector<std::string> labels{hb::client::tr("ui.debug_menu.animation.no_entity")};
			for (auto& entry : found)
				labels.push_back(std::move(entry.second));
			m_tune_ids = std::move(ids);
			m_tune_entity->set_options(std::move(labels));
		}
	}
	const auto held = std::find(m_tune_ids.begin(), m_tune_ids.end(), view.object_id());
	m_tune_entity->set_selected(view.object_id() != 0 && held != m_tune_ids.end() ? static_cast<int>(held - m_tune_ids.begin()) + 1 : 0);
	if (view.object_id() != 0)
	{
		m_tune_action->set_selected(view.action());
		m_tune_dir->set_selected(static_cast<int>(view.dir()) - 1);
	}
	int speed_row = 0;
	for (int i = 0; i < static_cast<int>(std::size(tune_speeds)); i++)
	{
		if (std::abs(tune_speeds[i] - view.speed() * 100.0) < std::abs(tune_speeds[speed_row] - view.speed() * 100.0))
			speed_row = i;
	}
	m_tune_speed->set_selected(speed_row);
}

cc::input_state DialogBox_DebugMenu::controls_input()
{
	namespace input = hb::shared::input;
	cc::input_state state;
	// The wheel as a level: the deltas this dialog has seen (update_all runs once per presented frame)
	m_wheel_delta = input::get_mouse_wheel_delta();
	m_wheel_total += m_wheel_delta;
	state.mouse_wheel = m_wheel_total;

	const bool left = input::is_mouse_button_down(input::MouseButton::Left);
	// An open list sees every press, so a click anywhere (off the menu too) closes it
	const bool ours = !input::is_suppressed() && (any_list_open() || manager().dialog_at_mouse() == DialogBoxId::DebugMenu);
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

void DialogBox_DebugMenu::on_update()
{
	m_frame->set_local_bounds({m_x, m_y, dlg_w, dlg_h});
	// A list opens upward rather than past the dialog's bottom, so it never hangs over the world
	m_controls.set_screen_size(m_x + dlg_w, m_y + dlg_h);
	m_alpha = hb::client::dialog_alpha(config_manager::get().is_dialog_transparency_enabled());

	sync_animation();
	m_rows.sync_checks();
	m_rows.sync_labels();
	// The kit skins draw at the control's opacity: the dialog transparency setting
	m_frame->walk([this](cc::control& c) { c.set_opacity(m_alpha); });
	m_tabs->layout();

	m_input = controls_input();
	if (!m_input.mouse_left_down)
		m_is_scroll_selected = false;
	// The wheel: an open list scrolls itself (the collection hands it the wheel); otherwise this dialog's own
	const bool list_open = any_list_open();
	const int wheel = m_wheel_delta;
	m_controls.update(m_input, GameClock::get_time_ms());
	m_tabs->handle_drag(m_input.mouse_y);
	if (wheel != 0 && !list_open && !any_list_open())
		m_tabs->handle_wheel(wheel > 0 ? 1 : -1);
}

void DialogBox_DebugMenu::on_draw()
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	const hb::client::kit_dialog frame(kit, hb::client::kit_point{dlg_w, dlg_h}, hb::client::kit_point{m_x, m_y}, m_alpha,
		hb::client::panel_style{"stone_cloth", "wood_light", "gold"});
	const std::string_view title = hb::client::tr("ui.debug_menu.title");
	frame.title(title, title_y, kit_layout::title_fill);
	const int wave_y = frame.title_cap_middle(title, title_y);
	const int reach = kit.drawn_width("title_red", title) / 2 + 22;
	frame.flourish("divider_wave", dlg_w / 2 - reach, wave_y, false, 0.336f);
	frame.flourish("divider_wave", dlg_w / 2 + reach, wave_y, true, 0.336f);
	m_tabs->draw_fields(frame);
	// As the system menu: the pages keep their rows inside the pane, an open list may cover the whole menu
	clip_content(m_x, m_y, {0, 0, dlg_w, dlg_h});
	m_controls.render();
	if (const std::string cut = hb::client::cut_dropdown_text(*m_frame, kit); !cut.empty())
		add_hint_line(cut);
}

bool DialogBox_DebugMenu::on_click()
{
	// The controls act on the release themselves (on_update); the click stays with the menu
	return true;
}

PressResult DialogBox_DebugMenu::on_press()
{
	// A press on a control or an open list is not the start of a dialog drag
	if (any_list_open())
		return PressResult::ScrollClaimed;
	const int mx = hb::shared::input::get_mouse_x();
	const int my = hb::shared::input::get_mouse_y();
	bool on_control = false;
	m_frame->walk([&](const cc::control& c)
	{
		on_control = on_control || (c.is_focusable() && c.is_effectively_visible() && c.is_effectively_enabled() &&
			cc::rect_contains(c.screen_bounds(), mx, my));
	});
	return on_control ? PressResult::ScrollClaimed : PressResult::Normal;
}

bool DialogBox_DebugMenu::on_enable(int, int64_t, int, std::string_view)
{
	// The click or key that opened the menu is not a click on its controls
	m_controls.discard_pending_input(controls_input());
	return true;
}

bool DialogBox_DebugMenu::on_disable()
{
	m_rows.close_lists();
	return true;
}
#endif
