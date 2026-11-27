#include "dialog_box_debug_menu.h"

#ifdef DEF_CLAUDE_TESTING
#include "game.h"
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
#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <string>

namespace tune = hb::client::animation;

namespace
{
	// ---- Layout (dialog-relative)
	constexpr int dlg_w = 360;
	constexpr int dlg_h = 290;
	constexpr hb::client::kit_rect pane{14, 42, 332, 232};
	constexpr int head_x = pane.x + 10;
	constexpr int head_w = pane.w - 20;
	constexpr int label_x = pane.x + 14;
	constexpr int ctl_x = 190;
	constexpr int ctl_w = 140;
	constexpr int row_h = 19;
	constexpr int head_h = 16;
	constexpr int first_row_y = pane.y + 12;   // a row's y is its text's cap middle; controls sit 8 px above it
	constexpr int title_y = 22;
	constexpr int list_rows = 8;

	constexpr int tune_speeds[] = {100, 50, 25, 10, 5};   // percent of the clip's speed
	constexpr const char* tune_dirs[] = {"North", "North-East", "East", "South-East", "South", "South-West", "West",
		"North-West"};

	namespace role = hb::client::dialog_text::role;
	using hb::client::dialog_text::draw;

	namespace control_id
	{
		enum type
		{
			frame = 1,
		};
	}

	void play_click()
	{
		audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
	}

	std::string tune_action_name(int action)
	{
		namespace Type = hb::shared::action::Type;
		switch (action)
		{
		case Type::stop: return "Stop";
		case Type::Move: return "Move";
		case Type::Run: return "Run";
		case Type::Attack: return "Attack";
		case Type::Magic: return "Magic";
		case Type::GetItem: return "Get Item";
		case Type::Damage: return "Damage";
		case Type::DamageMove: return "Damage Move";
		case Type::AttackMove: return "Attack Move";
		case Type::Dying: return "Dying";
		default: return std::format("Action {}", action);
		}
	}
}

DialogBox_DebugMenu::DialogBox_DebugMenu(CGame* game)
	: IDialogBox(DialogBoxId::DebugMenu, game)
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
	m_frame = m_controls.add<cc::panel>(control_id::frame, cc::rect{0, 0, dlg_w, dlg_h});
	m_row_y = first_row_y;
	build_animation();
}

void DialogBox_DebugMenu::add_heading(const char* text)
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	auto* head = m_frame->add<cc::label>(m_next_id++, cc::rect{head_x, m_row_y - 8, head_w, 16}, text);
	// Small heading at the left, a groove rule from its ink to the row's end
	head->set_render_handler([this, &kit](const cc::control& c)
	{
		const auto& l = static_cast<const cc::label&>(c);
		const cc::rect sb = c.screen_bounds();
		const int cy = sb.y + 8;
		draw(kit, "field_label", l.text(), sb.x, cy, hb::client::text_anchor::lcap, role::heading);
		const int rule_x = sb.x + kit.text_width("field_label", l.text()) + 6;
		kit.rule(rule_x, cy, sb.x + sb.w - rule_x, m_alpha);
	});
	m_row_y += head_h;
}

cc::label* DialogBox_DebugMenu::add_label(const char* text)
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	auto* label = m_frame->add<cc::label>(m_next_id++, cc::rect{label_x, m_row_y - 8, ctl_x - label_x - 4, 16}, text);
	label->set_render_handler([&kit](const cc::control& c)
	{
		const cc::rect sb = c.screen_bounds();
		draw(kit, "field_label", static_cast<const cc::label&>(c).text(), sb.x, sb.y + 8, hb::client::text_anchor::lcap,
			c.is_effectively_enabled() ? role::label : role::disabled);
	});
	return label;
}

cc::check_box* DialogBox_DebugMenu::add_check(const char* text, std::function<void(bool)> on_change)
{
	cc::label* label = add_label(text);
	auto* box = m_frame->add<cc::check_box>(m_next_id++, cc::rect{ctl_x, m_row_y - 7, 13, 13});
	box->set_on_change([on_change = std::move(on_change)](int, bool checked) { on_change(checked); });
	hb::client::skin_check_box(*box, m_game->get_panel_kit());
	m_label_links.emplace_back(label, box);
	m_row_y += row_h;
	return box;
}

cc::dropdown* DialogBox_DebugMenu::add_dropdown(const char* text, std::function<void(int)> on_change)
{
	cc::label* label = add_label(text);
	auto* list = m_frame->add<cc::dropdown>(m_next_id++, cc::rect{ctl_x, m_row_y - 8, ctl_w, 16});
	list->set_max_visible_rows(list_rows);
	list->set_on_change([on_change = std::move(on_change)](int, int index) { on_change(index); });
	hb::client::skin_dropdown(*list, m_game->get_panel_kit());
	m_label_links.emplace_back(label, list);
	m_lists.push_back(list);
	m_row_y += row_h;
	return list;
}

void DialogBox_DebugMenu::add_info(const char* text, std::function<std::string()> value)
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	add_label(text);
	auto* field = m_frame->add<cc::label>(m_next_id++, cc::rect{ctl_x + 2, m_row_y - 8, ctl_w - 2, 16});
	field->set_render_handler([&kit, value = std::move(value)](const cc::control& c)
	{
		const cc::rect sb = c.screen_bounds();
		draw(kit, "field_label", value(), sb.x, sb.y + 8, hb::client::text_anchor::lcap, role::value);
	});
	m_row_y += row_h;
}

// A small kit button on the row at m_row_y, x dialog-relative; the caller advances m_row_y
cc::button* DialogBox_DebugMenu::add_button(int x, int w, std::string text)
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	auto* button = m_frame->add<cc::button>(m_next_id++, cc::rect{x, m_row_y - 9, w, 18});
	button->set_render_handler([this, &kit, text = std::move(text)](const cc::control& c)
	{
		const cc::rect sb = c.screen_bounds();
		kit.button(kit.style_of(hb::client::button_layout::small), text, {sb.x, sb.y, sb.w, sb.h}, c.is_highlighted(), m_alpha);
	});
	return button;
}

void DialogBox_DebugMenu::build_animation()
{
	tune::tuning& view = tune::tuning::get();
	const auto rehold = [this, &view](uint16_t object_id)
	{
		const int speed = tune_speeds[std::clamp(m_tune_speed->selected(), 0, static_cast<int>(std::size(tune_speeds)) - 1)];
		view.hold(object_id, std::max(0, m_tune_action->selected()),
			static_cast<hb::shared::direction::direction>(std::max(0, m_tune_dir->selected()) + 1), speed / 100.0, view.loop());
	};

	add_heading("Animation Tuning");
	m_tune_entity = add_dropdown("Entity", [this, rehold, &view](int i)
	{
		if (i >= 1 && i <= static_cast<int>(m_tune_ids.size()))
			rehold(m_tune_ids[i - 1]);
		else
			view.release();
	});
	m_tune_entity->set_options({"None"});

	m_tune_action = add_dropdown("Action", [rehold, &view](int)
	{
		if (view.object_id() != 0)
			rehold(view.object_id());
	});
	std::vector<std::string> actions;
	for (int action = 0; action < hb::client::config::TotalAction; action++)
		actions.push_back(tune_action_name(action));
	m_tune_action->set_options(std::move(actions), hb::shared::action::Type::Attack);

	m_tune_dir = add_dropdown("Facing", [rehold, &view](int)
	{
		if (view.object_id() != 0)
			rehold(view.object_id());
	});
	m_tune_dir->set_options(std::vector<std::string>(std::begin(tune_dirs), std::end(tune_dirs)), 4);

	m_tune_speed = add_dropdown("Speed", [&view](int i)
	{
		view.set_speed(tune_speeds[std::clamp(i, 0, static_cast<int>(std::size(tune_speeds)) - 1)] / 100.0);
	});
	std::vector<std::string> speeds;
	for (const int speed : tune_speeds)
		speeds.push_back(std::format("{}%", speed));
	m_tune_speed->set_options(std::move(speeds));

	m_checks.emplace_back(add_check("Loop", [&view](bool on) { view.set_loop(on); }), [&view] { return view.loop(); });
	m_checks.emplace_back(add_check("Paused", [&view](bool on) { view.set_paused(on); }), [&view] { return view.paused(); });
	add_info("Frame", [&view]
	{
		return view.object_id() != 0 ? std::format("{} ({} ms a frame)", view.frame(), view.frame_ms()) : std::string("-");
	});

	// Step: show the previous or next frame, paused
	add_label("Step Frame");
	for (const int step : {-1, 1})
	{
		add_button(step < 0 ? ctl_x : ctl_x + 36, 32, step < 0 ? "<" : ">")->set_on_click([&view, step](int)
		{
			view.seek(std::max(0, view.frame() + step));
		});
	}
	m_row_y += row_h;

	add_label("Clips");
	add_button(ctl_x, 68, "Reload")->set_on_click([this, &view](int)
	{
		const bool loaded = tune::library::get().load("contents/animations.json");
		view.restart();
		m_tune_reload = loaded ? "Loaded" : "Failed (see the log)";
	});
	add_button(ctl_x + 72, 68, "Release")->set_on_click([&view](int) { view.release(); });
	m_row_y += row_h;
	add_info("Last Reload", [this] { return m_tune_reload; });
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
				const std::string name = cell.m_npc_config_id >= 0 ? m_game->get_npc_config_name_by_id(cell.m_npc_config_id)
					: cell.m_owner_name;
				found.emplace_back(cell.m_object_id, std::format("{} #{}", name, cell.m_object_id));
			}
		}
		std::sort(found.begin(), found.end());
		std::vector<uint16_t> ids;
		for (const auto& entry : found)
			ids.push_back(entry.first);
		if (ids != m_tune_ids)
		{
			std::vector<std::string> labels{"None"};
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

bool DialogBox_DebugMenu::any_list_open() const
{
	return std::any_of(m_lists.begin(), m_lists.end(), [](const cc::dropdown* list) { return list->is_open(); });
}

cc::input_state DialogBox_DebugMenu::controls_input()
{
	namespace input = hb::shared::input;
	cc::input_state state;
	// The wheel as a level: the deltas this dialog has seen (update_all runs once per presented frame)
	m_wheel_total += input::get_mouse_wheel_delta();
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
	for (auto& [box, get] : m_checks)
		box->set_checked(get());
	for (auto& [label, control] : m_label_links)
		label->set_enabled(control->is_enabled());
	// The kit skins draw at the control's opacity: the dialog transparency setting
	m_frame->walk([this](cc::control& c) { c.set_opacity(m_alpha); });

	m_input = controls_input();
	if (!m_input.mouse_left_down)
		m_is_scroll_selected = false;
	m_controls.update(m_input, GameClock::get_time_ms());
}

void DialogBox_DebugMenu::on_draw()
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	const hb::client::kit_dialog frame(kit, hb::client::kit_point{dlg_w, dlg_h}, hb::client::kit_point{m_x, m_y}, m_alpha,
		hb::client::panel_style{"stone_cloth", "wood_light", "gold"});
	constexpr std::string_view title = "Debug Menu";
	frame.title(title, title_y, kit_layout::title_fill);
	const int wave_y = frame.title_cap_middle(title, title_y);
	const int reach = kit.text_width("title_red", title) / 2 + 22;
	frame.flourish("divider_wave", dlg_w / 2 - reach, wave_y, false, 0.56f);
	frame.flourish("divider_wave", dlg_w / 2 + reach, wave_y, true, 0.56f);
	frame.inset(pane);
	m_controls.render();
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

bool DialogBox_DebugMenu::on_enable(int, int64_t, int, const char*)
{
	// The click or key that opened the menu is not a click on its controls
	m_controls.discard_pending_input(controls_input());
	return true;
}

bool DialogBox_DebugMenu::on_disable()
{
	for (cc::dropdown* list : m_lists)
		list->close();
	return true;
}
#endif
