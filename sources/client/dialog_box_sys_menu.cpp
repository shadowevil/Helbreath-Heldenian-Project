#include "dialog_box_sys_menu.h"
#include "game.h"
#include "chat_manager.h"
#include "dialog_box_manager.h"
#include "event_list_manager.h"
#include "global_def.h"
#include "game/localization_language.h"
#include "localization.h"
#include "audio_manager.h"
#include "config_manager.h"
#include "input.h"
#include "renderer_factory.h"
#include "text_renderer.h"
#include "panel_kit.h"
#include "ccontrols.h"
#include "screen_on_game.h"
#include "item_tooltip.h"
#include "game_fonts.h"
#include "common_types.h"
#include "text_lib.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <format>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace render = hb::shared::render;
using hb::client::kit_rect;
using hb::shared::render::Color;

constexpr int dlg_w = 420;
constexpr int dlg_h = 303;
constexpr kit_rect tab_column{14, 42, 96, 247};
constexpr kit_rect pane{116, 42, 290, 220};
constexpr int tab_w = hb::client::regular_button.x;
constexpr int tab_h = hb::client::regular_button.y;
constexpr int tab_x = tab_column.x + (tab_column.w - tab_w) / 2;
constexpr int tab_y = 51;
constexpr int tab_step = 26;
constexpr int logout_y = 260;
constexpr int restart_y = logout_y - tab_step;
constexpr int head_x = pane.x + 10;
constexpr int head_w = pane.w - 35;   // the rule ends 8 px short of the scrollbar's arrow (menu_tab_kit: pane.x + pane.w - 17)
constexpr int label_x = pane.x + 14;
constexpr int label_w = 122;   // the widest label ("World Anti-Aliasing")
constexpr int ctl_x = label_x + label_w + 4;
constexpr int ctl_w = 388 - ctl_x;
constexpr int row_h = 19;
constexpr int head_h = 16;
constexpr int first_row_y = pane.y + 12;   // a row's y is its text's cap middle; controls sit 8 px above it
constexpr int slider_x = ctl_x + 16;   // after the row's on/off box
constexpr int slider_w = 116;          // 100 px of travel; the knob centre is 8 px in at volume 0
constexpr int slider_knob_x = 8;
constexpr int footer_y = 276;
constexpr int footer_button_y = 266;
constexpr int title_y = 22;   // the sprite title's cap top (measured, HH-0065)
constexpr int list_rows = 8;

// ---- Anti-aliasing row hints, broken into tooltip lines: the world's is Helbreath-SDL's (HB-0396); the UI's says
// what the shader here covers (SFMLSprite pixel art drawn magnified, not text or draw_texture_region kit panels)
constexpr int hint_mouse_gap_x = 12;   // the hint box's corner from the mouse, below and right of the cursor
constexpr int hint_mouse_gap_y = 18;
constexpr int hint_padding_x = 6;      // item_tooltip's own padding, for the edge clamp

// ---- The keep-or-revert popup (mockup b2 panel 3), centred on the menu
constexpr int popup_w = 315;
constexpr int popup_h = 120;
constexpr uint32_t confirm_ms = 15000;

// ---- The Hotkeys page's rows: the key field in the control column, the reset button after it, inside the scrollbar
constexpr int hotkey_field_w = 86;
constexpr int hotkey_right = head_x + head_w;   // the content's right edge: where the group rules end, clear of the scrollbar
constexpr int hotkey_field_x = hotkey_right - hotkey_field_w;
constexpr int hotkey_reset_w = 34;
constexpr int hotkey_reset_x = hotkey_field_x - 4 - hotkey_reset_w;   // 5 px clear of the label column's end
constexpr int hotkey_control_h = 16;
constexpr int reset_all_w = 60;   // narrower than a regular button so the footer line fits beside it
#ifdef DEF_CLAUDE_TESTING
constexpr int reset_all_x = dlg_w - 14 - tab_w - 6 - reset_all_w;
#else
constexpr int reset_all_x = dlg_w - 14 - reset_all_w;
#endif
constexpr int footer_text_gap = 6;   // the footer line's clip ends this far short of a footer button

// ---- Text: the shared dialog text styles (d-046)
namespace role = hb::client::dialog_text::role;
using hb::client::dialog_text::draw;

namespace hb::client::sys_menu_controls
{
	namespace control_id
	{
		enum type
		{
			frame = 1,
			main,
			popup,
			keep,
			revert_popup,
			logout,
			restart,
			apply,
			revert,
#ifdef DEF_CLAUDE_TESTING
			debug,
#endif
			reset_all,
			hotkey_popup,
			prompt_swap,
			prompt_cancel,
			prompt_ok,
		};
	}
}

/// <summary>The display model in effect (the window's, which config_manager mirrors).</summary>
/// <tags>system menu, display</tags>
static const render::display_settings& current_display()
{
	return render::Window::get()->get_display_settings();
}

/// <summary>Applies a display change through the graphics protocol (nothing saved); false when the window had to fall back.</summary>
/// <tags>system menu, display, apply</tags>
static bool apply_to_window(const render::display_settings& settings)
{
	render::IWindow* window = render::Window::get();
	if (!window)
		return false;
	const bool exact = window->apply_display_settings(settings);
	if (hb::shared::input::get())
		hb::shared::input::get()->set_window_active(true);
	return exact;
}

/// <summary>Saves what took effect.</summary>
/// <tags>system menu, display, save, resolution</tags>
/// <remarks>The saved size stays unless the player picked another resolution: the window's size may be the start-up snap to a smaller desktop, which is for this session only. After a resolution change the size in effect is saved (a mode the monitor answered with a nearby size).</remarks>
static void persist_display(const render::display_settings& requested, const render::display_settings& before)
{
	render::display_settings saved = current_display();
	const bool resized = requested.width != before.width || requested.height != before.height;
	if (!resized)
	{
		const render::display_settings& config = config_manager::get().get_display_settings();
		saved.width = config.width;
		saved.height = config.height;
	}
	config_manager::get().set_display_settings(saved);
}

/// <summary>Applies a change that takes effect at once (VSync, window border) and saves it.</summary>
/// <tags>system menu, display, vsync, border</tags>
static void apply_display_now(const render::display_settings& request)
{
	const render::display_settings before = current_display();   // a copy: the apply replaces it
	apply_to_window(request);
	persist_display(request, before);
}

static std::string_view window_mode_text(render::window_mode::type mode)
{
	switch (mode)
	{
	case render::window_mode::borderless_fullscreen: return hb::client::tr("ui.system_menu.graphics.window_mode.borderless_fullscreen");
	case render::window_mode::exclusive_fullscreen: return hb::client::tr("ui.system_menu.graphics.window_mode.exclusive_fullscreen");
	default: return hb::client::tr("ui.system_menu.graphics.window_mode.windowed");
	}
}

static std::string date_time_text()
{
	const std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
	std::tm local_time{};
#ifdef _WIN32
	localtime_s(&local_time, &t);
#else
	localtime_r(&t, &local_time);
#endif
	const int hour12 = local_time.tm_hour % 12 == 0 ? 12 : local_time.tm_hour % 12;
	return hb::client::tr("ui.system_menu.information.local_time_format", {
		{"month", std::format("{:02}", local_time.tm_mon + 1)},
		{"day", std::format("{:02}", local_time.tm_mday)},
		{"year", std::format("{:04}", local_time.tm_year + 1900)},
		{"hour", std::to_string(hour12)},
		{"minute", std::format("{:02}", local_time.tm_min)},
		{"second", std::format("{:02}", local_time.tm_sec)},
		{"period", local_time.tm_hour < 12
			? hb::client::tr("ui.system_menu.information.am")
			: hb::client::tr("ui.system_menu.information.pm")},
	});
}

/// <summary>The server's clock as UTC HH:MM:SS, or "-" until the first time sync reply.</summary>
/// <tags>system menu, server time, clock</tags>
/// <remarks>HH-0137.</remarks>
static std::string server_time_text(const hb::client::server_clock& clock)
{
	if (!clock.has_sync()) return "-";
	const std::time_t t = static_cast<std::time_t>(clock.now_server_unix_ms() / 1000);
	std::tm utc_time{};
#ifdef _WIN32
	gmtime_s(&utc_time, &t);
#else
	gmtime_r(&t, &utc_time);
#endif
	return hb::client::tr("ui.system_menu.information.server_time_format", {
		{"hour", std::format("{:02}", utc_time.tm_hour)},
		{"minute", std::format("{:02}", utc_time.tm_min)},
		{"second", std::format("{:02}", utc_time.tm_sec)},
	});
}

// The shared kit's helpers (menu_tab_kit.h): a hide or grey that leaves no stale click, and the small kit button
using hb::client::enable_control;
using hb::client::kit_button_handler;
using hb::client::show_control;

static void play_click()
{
	audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
}

// Where the pages' rows sit
static hb::client::menu_layout page_layout()
{
	hb::client::menu_layout layout;
	layout.head_x = head_x;
	layout.head_w = head_w;
	layout.label_x = label_x;
	layout.ctl_x = ctl_x;
	layout.ctl_w = ctl_w;
	layout.first_row_y = first_row_y;
	layout.row_h = row_h;
	layout.head_h = head_h;
	layout.list_rows = list_rows;
	return layout;
}

DialogBox_SysMenu::DialogBox_SysMenu(CGame* game)
	: IDialogBox(DialogBoxId::SystemMenu, game)
	, m_rows(game->get_panel_kit(), page_layout(), &m_alpha)
{
	set_default_rect(192, 67, dlg_w, dlg_h);
	build_controls();
}

DialogBox_SysMenu::~DialogBox_SysMenu()
{
	// The capture's handler points here: a waiting capture must not outlive the menu
	cancel_capture();
}

// =============================================================================
// BUILDING
// =============================================================================
void DialogBox_SysMenu::build_controls()
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	m_controls.set_click_sound(play_click);
	m_frame = m_controls.add<cc::panel>(hb::client::sys_menu_controls::control_id::frame, cc::rect{0, 0, dlg_w, dlg_h});
	m_main = m_frame->add<cc::panel>(hb::client::sys_menu_controls::control_id::main, cc::rect{0, 0, dlg_w, dlg_h});

	// Tab column and pages (the shared kit): the active tab stays lit. Restart (when dead) sits above Log Out /
	// Continue at the column's foot, so the tabs end above Restart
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
	geo.tab_bottom = restart_y;
	m_tabs = std::make_unique<hb::client::menu_tab_kit>(kit, m_rows, m_main, geo, &m_alpha);

	m_logout = m_main->add<cc::button>(hb::client::sys_menu_controls::control_id::logout, cc::rect{tab_x, logout_y, tab_w, tab_h});
	m_logout->set_render_handler(kit_button_handler(kit,
		[this] {
			return m_game->on_game()->m_logout_count == -1
				? hb::client::tr("ui.button.log_out")
				: hb::client::tr("ui.button.continue");
		}, nullptr, &m_alpha));
	m_logout->set_on_click([this](int)
	{
		if (m_game->m_force_disconn)
			return;
		if (m_game->on_game()->m_logout_count == -1)
		{
			const std::string_view refusal = m_game->on_game()->logout_refusal();
			if (!refusal.empty())
			{
				event_list_manager::get().add_event(std::string(refusal).c_str(), 10);
				return;
			}
			m_game->on_game()->m_logout_count = 11;
			m_game->on_game()->m_logout_count_time = GameClock::get_time_ms();
		}
		else
		{
			m_game->on_game()->m_logout_count = -1;
			add_event_list(hb::client::tr("notice.logout.countdown_stopped"), 10);
			disable_this_dialog();
		}
	});

	m_restart = m_main->add<cc::button>(hb::client::sys_menu_controls::control_id::restart, cc::rect{tab_x, restart_y, tab_w, tab_h});
	m_restart->set_render_handler(kit_button_handler(kit, [] { return hb::client::tr("ui.button.restart"); }, nullptr, &m_alpha));
	m_restart->set_on_click([this](int)
	{
		m_game->m_restart_count = 5;
		m_game->m_restart_count_time = GameClock::get_time_ms();
		disable_this_dialog();
		add_event_list(hb::client::tr("ui.restart.countdown", {{"seconds", std::format("{}", m_game->m_restart_count)}}).c_str(), 10);
	});

#ifdef DEF_CLAUDE_TESTING
	// Testing builds: a Debug button opposite Log Out opens the debug menu or raises it (HH-0622)
	m_debug = m_main->add<cc::button>(hb::client::sys_menu_controls::control_id::debug, cc::rect{dlg_w - 14 - tab_w, logout_y, tab_w, tab_h});
	m_debug->set_render_handler(kit_button_handler(kit, [] { return hb::client::tr("ui.button.debug"); }, nullptr, &m_alpha));
	m_debug->set_on_click([this](int)
	{
		m_game->get_dialog_box_manager().enable_dialog_box(DialogBoxId::DebugMenu, 0, 0, 0);   // raises it when already open
	});
#endif

	// The pages, in the order of the tab enum, then the scrollbar over them
	m_tabs->add_tab(hb::client::tr("ui.button.general"), [this](cc::panel* page) { build_general(page); });
	m_tabs->add_tab(hb::client::tr("ui.button.graphics"), [this](cc::panel* page) { build_graphics(page); });
	m_tabs->add_tab(hb::client::tr("ui.button.audio"), [this](cc::panel* page) { build_audio(page); });
	m_tabs->add_tab(hb::client::tr("ui.system_menu.tab.gameplay"), [this](cc::panel* page) { build_gameplay(page); });
	m_tabs->add_tab(hb::client::tr("ui.system_menu.tab.hotkeys"), [this](cc::panel* page) { build_hotkeys(page); });
	m_tabs->finish();

	// Footer: Revert and Apply while a display change is staged
	m_revert = m_main->add<cc::button>(hb::client::sys_menu_controls::control_id::revert, cc::rect{dlg_w - 14 - hb::client::regular_button.x - 80, footer_button_y,
		hb::client::regular_button.x, hb::client::regular_button.y});
	m_revert->set_render_handler(kit_button_handler(kit, [] { return hb::client::tr("ui.button.revert"); }, nullptr, &m_alpha));
	m_revert->set_on_click([this](int) { m_staged = current_display(); });
	m_apply = m_main->add<cc::button>(hb::client::sys_menu_controls::control_id::apply, cc::rect{dlg_w - 14 - hb::client::regular_button.x, footer_button_y,
		hb::client::regular_button.x, hb::client::regular_button.y});
	m_apply->set_render_handler(kit_button_handler(kit, [] { return hb::client::tr("ui.button.apply"); }, [] { return true; }, &m_alpha));
	m_apply->set_on_click([this](int) { apply_pending(); });
	// Reset All, on the Hotkeys page in the footer's right corner (left of Debug in testing builds); a staged display
	// change takes the footer back
	m_reset_all = m_main->add<cc::button>(hb::client::sys_menu_controls::control_id::reset_all, cc::rect{reset_all_x, footer_button_y,
		reset_all_w, hb::client::regular_button.y});
	m_reset_all->set_render_handler(kit_button_handler(kit, [] { return hb::client::tr("ui.button.reset_all"); }, nullptr, &m_alpha));
	m_reset_all->set_on_click([this](int)
	{
		cancel_capture();
		hb::client::hotkey_bindings::get().reset_all();
		apply_hotkeys();
	});

	build_popup();
	build_hotkey_popup();
}

void DialogBox_SysMenu::build_popup()
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	m_popup = m_frame->add<cc::panel>(hb::client::sys_menu_controls::control_id::popup, cc::rect{(dlg_w - popup_w) / 2, (dlg_h - popup_h) / 2, popup_w, popup_h});
	m_popup->set_visible(false);
	// A rivet-cornered notice with the question and the countdown; opaque whatever the transparency setting
	m_popup->set_render_handler([this, &kit](const cc::control& c)
	{
		const cc::rect sb = c.screen_bounds();
		const hb::client::kit_dialog popup(kit, hb::client::kit_point{popup_w, popup_h}, hb::client::kit_point{sb.x, sb.y}, 1.0f,
			hb::client::panel_style{"stone_cloth", "wood_light", "rivet"});
		popup.inset({14, 14, 287, 58});
		const int cx = sb.x + popup_w / 2;
		draw(kit, "section_title", hb::client::tr("ui.system_menu.display.confirm"), cx, sb.y + 32, hb::client::text_anchor::cap, role::heading);
		const uint32_t now = GameClock::get_time_ms();
		const uint32_t left_ms = m_confirm.deadline_ms > now ? m_confirm.deadline_ms - now : 0;
		draw(kit, "row_value", hb::client::localization::get().count("ui.system_menu.display.revert_countdown", (left_ms + 999) / 1000), cx, sb.y + 54,
			hb::client::text_anchor::cap, role::label);
	});
	auto* keep = m_popup->add<cc::button>(hb::client::sys_menu_controls::control_id::keep, cc::rect{popup_w / 2 - 80, 84,
		hb::client::regular_button.x, hb::client::regular_button.y});
	keep->set_render_handler(kit_button_handler(kit, [] { return hb::client::tr("ui.button.keep"); }, [] { return true; }, nullptr));
	keep->set_on_click([this](int) { keep_display(); });
	auto* revert = m_popup->add<cc::button>(hb::client::sys_menu_controls::control_id::revert_popup, cc::rect{popup_w / 2 + 6, 84,
		hb::client::regular_button.x, hb::client::regular_button.y});
	revert->set_render_handler(kit_button_handler(kit, [] { return hb::client::tr("ui.button.revert"); }, nullptr, nullptr));
	revert->set_on_click([this](int) { revert_display(); });
}

/// <summary>The second line of a refused key's popup: why it cannot be bound.</summary>
/// <tags>system menu, hotkeys, refusal</tags>
static std::string refusal_text(hb::client::hotkey_refusal::type refusal, hb::client::hotkey_action::type owner)
{
	namespace refused = hb::client::hotkey_refusal;
	switch (refusal)
	{
	case refused::reserved: return hb::client::tr("ui.system_menu.hotkeys.refused.reserved");
	case refused::fixed: return hb::client::tr("ui.system_menu.hotkeys.refused.fixed");
	case refused::ctrl_assigns: return hb::client::tr("ui.system_menu.hotkeys.refused.ctrl_assigns");
	case refused::types_text: return hb::client::tr("ui.system_menu.hotkeys.refused.types_text");
	case refused::taken:
		return hb::client::tr("ui.system_menu.hotkeys.refused.taken", {{"action", hb::client::tr(hb::client::hotkey_info_of(owner).label_key)}});
	default: return hb::client::tr("ui.system_menu.hotkeys.refused.unsupported");
	}
}

void DialogBox_SysMenu::build_hotkey_popup()
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	namespace control_id = hb::client::sys_menu_controls::control_id;
	m_hotkey_popup = m_frame->add<cc::panel>(control_id::hotkey_popup, cc::rect{(dlg_w - popup_w) / 2, (dlg_h - popup_h) / 2, popup_w, popup_h});
	m_hotkey_popup->set_visible(false);
	// The keep-or-revert popup's look: the key and who holds it, then the question or the reason
	m_hotkey_popup->set_render_handler([this, &kit](const cc::control& c)
	{
		const cc::rect sb = c.screen_bounds();
		const hb::client::kit_dialog popup(kit, hb::client::kit_point{popup_w, popup_h}, hb::client::kit_point{sb.x, sb.y}, 1.0f,
			hb::client::panel_style{"stone_cloth", "wood_light", "rivet"});
		popup.inset({14, 14, 287, 58});
		const int cx = sb.x + popup_w / 2;
		const std::string key = hb::client::combo_text(m_prompt.combo);
		const bool conflict = m_prompt.mode == hotkey_prompt::conflict;
		const std::string title = hb::client::tr(conflict ? "ui.system_menu.hotkeys.conflict.title" : "ui.system_menu.hotkeys.refused.title", {{"key", key}});
		const std::string detail = conflict
			? hb::client::tr("ui.system_menu.hotkeys.conflict.question", {{"action", hb::client::tr(hb::client::hotkey_info_of(m_prompt.other).label_key)}})
			: refusal_text(m_prompt.refusal, m_prompt.other);
		// The text is clipped to the inset (d-082): a long key or action name never runs past the popup
		render::IRenderer* renderer = render::Renderer::get();
		const hb::shared::geometry::GameRectangle outer = renderer->get_clip_area();
		renderer->set_clip_area(sb.x + 16, sb.y + 16, 283, 54);
		draw(kit, "section_title", title, cx, sb.y + 32, hb::client::text_anchor::cap, role::heading);
		draw(kit, "row_value", detail, cx, sb.y + 54, hb::client::text_anchor::cap, role::label);
		renderer->set_clip_area(outer.x, outer.y, outer.width, outer.height);
	});
	const auto add_button = [this, &kit](int id, int x, std::string_view label_key, std::function<void()> on_click)
	{
		auto* button = m_hotkey_popup->add<cc::button>(id, cc::rect{x, 84, hb::client::regular_button.x, hb::client::regular_button.y});
		button->set_render_handler(kit_button_handler(kit, [label_key] { return hb::client::tr(label_key); }, nullptr, nullptr));
		button->set_on_click([on_click = std::move(on_click)](int) { on_click(); });
		return button;
	};
	m_prompt_swap = add_button(control_id::prompt_swap, popup_w / 2 - 80, "ui.button.swap", [this]
	{
		hb::client::hotkey_bindings::get().swap(m_prompt.action, m_prompt.other, m_prompt.combo);
		apply_hotkeys();
		m_prompt = {};
	});
	m_prompt_cancel = add_button(control_id::prompt_cancel, popup_w / 2 + 6, "ui.button.cancel", [this] { m_prompt = {}; });
	m_prompt_ok = add_button(control_id::prompt_ok, (popup_w - hb::client::regular_button.x) / 2, "ui.button.ok", [this] { m_prompt = {}; });
}

cc::dropdown* DialogBox_SysMenu::add_aa_row(cc::panel* page, std::string_view text, const char* hint,
	int render::anti_aliasing::* field)
{
	cc::dropdown* list = m_rows.add_dropdown(page, text, [field](int i)
	{
		render::anti_aliasing strengths = config_manager::get().get_anti_aliasing();
		strengths.*field = render::aa_strength_steps[static_cast<size_t>(std::clamp(i, 0,
			static_cast<int>(render::aa_strength_steps.size()) - 1))];
		config_manager::get().set_anti_aliasing(strengths);
		if (render::IRenderer* renderer = render::Renderer::get())
			renderer->set_anti_aliasing(strengths);
	});
	std::vector<std::string> options;
	for (const int step : render::aa_strength_steps)
		options.push_back(hb::client::tr("ui.system_menu.graphics.anti_aliasing_strength", {{"value", std::to_string(step)}}));
	list->set_options(std::move(options));
	list->set_tooltip(hint);
	m_rows.last_label()->set_tooltip(hint);
	return list;
}

void DialogBox_SysMenu::draw_hint(std::string_view hint) const
{
	item_tooltip box;
	box.set_wrap_width(0);   // the hint's own line breaks are kept; widest below relies on them
	int widest = 0;
	for (std::string_view rest = hint; !rest.empty();)
	{
		const size_t end = rest.find('\n');
		const std::string line(rest.substr(0, end));
		widest = (std::max)(widest, hb::shared::text::measure_drawn_width(GameFont::Default, line));
		box.add_line(line, GameColors::UIWhite);
		rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
	}
	// Beside the mouse, kept inside the logical screen on the right
	const int x = (std::min)(hb::shared::input::get_mouse_x() + hint_mouse_gap_x, LOGICAL_WIDTH() - widest - hint_padding_x * 2);
	box.draw((std::max)(0, x), hb::shared::input::get_mouse_y() + hint_mouse_gap_y, render::Renderer::get());
}

void DialogBox_SysMenu::add_volume(cc::panel* page, std::string_view text, volume_row row)
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	const int index = static_cast<int>(m_volumes.size());
	using rows = hb::client::menu_rows;
	cc::label* label = m_rows.add_label(page, text, rows::check_top, rows::check_h);
	row.enabled = page->add<cc::check_box>(m_rows.next_id(),
		cc::rect{ctl_x, m_rows.row_y() + rows::check_top, rows::check_h, rows::check_h});
	hb::client::skin_check_box(*row.enabled, kit);
	m_rows.link(label, row.enabled);

	// The slider is a button: a press on it drags the knob (handle_drags) until the mouse button is up
	row.slider = page->add<cc::button>(m_rows.next_id(), cc::rect{slider_x, m_rows.row_y() - 8, slider_w, 16});
	row.slider->set_click_sound(nullptr);
	row.slider->set_render_handler([this, &kit, index](const cc::control& c)
	{
		const cc::rect sb = c.screen_bounds();
		// A groove for the track and the kit's framed box (btn_box_b, user 2026-11-25) for the knob
		kit.groove({sb.x + 2, sb.y + 6, sb.w - 4, 5}, m_alpha);
		kit.piece("btn_box_b", sb.x + slider_knob_x + m_volumes[index].get() - 7, sb.y, m_alpha);
	});
	m_volumes.push_back(std::move(row));
	m_rows.skip_row();
}

void DialogBox_SysMenu::build_general(cc::panel* page)
{
	const auto& languages = hb::shared::supported_localization_languages;
	std::vector<std::string> language_options;
	for (const auto language : languages)
		language_options.emplace_back(hb::shared::localization_language_display_name(language));

	auto* language = m_rows.add_dropdown(page, hb::client::tr("ui.system_menu.general.language"), [](int index)
	{
		config_manager::get().set_language(hb::shared::supported_localization_languages[index]);
	});
	const auto selected = std::find(languages.begin(), languages.end(), config_manager::get().get_language());
	language->set_options(std::move(language_options), static_cast<int>(selected - languages.begin()));
	const auto& hint = hb::client::tr("ui.system_menu.general.language_hint");
	language->set_tooltip(hint.c_str());
	m_rows.last_label()->set_tooltip(hint.c_str());

	m_rows.add_heading(page, hb::client::tr("ui.system_menu.information.heading"));
	m_rows.add_info(page, hb::client::tr("ui.system_menu.information.server"), [] { return hb::client::tr("ui.select_character.server_label"); });
	m_rows.add_info(page, hb::client::tr("ui.system_menu.information.local_time"), [] { return date_time_text(); });
	m_rows.add_info(page, hb::client::tr("ui.system_menu.information.server_time"), [this] { return server_time_text(m_game->m_server_clock); });
	m_rows.add_info(page, hb::client::tr("ui.system_menu.information.ping"), [this] { return m_game->m_latency_ms > 0 ? hb::client::tr("ui.system_menu.information.ping_format", {{"milliseconds", std::to_string(m_game->m_latency_ms)}}) : std::string("-"); });
}

void DialogBox_SysMenu::build_graphics(cc::panel* page)
{
	auto check = [this, page](std::string_view text, std::function<bool()> get, std::function<void(bool)> set)
	{
		m_rows.track(m_rows.add_check(page, text, std::move(set)), std::move(get));
	};

	// Display: staged, except VSync and the window border, which apply at once
	m_rows.add_heading(page, hb::client::tr("ui.system_menu.graphics.display_heading"));
	m_window_mode = m_rows.add_dropdown(page, hb::client::tr("ui.system_menu.graphics.window_mode.label"), [this](int i) { m_staged.mode = m_modes[i]; });
	m_resolution = m_rows.add_dropdown(page, hb::client::tr("ui.system_menu.graphics.resolution.label"), [this](int i)
	{
		m_staged.width = m_resolutions[i].width;
		m_staged.height = m_resolutions[i].height;
	});
	m_refresh = m_rows.add_dropdown(page, hb::client::tr("ui.system_menu.graphics.refresh_rate.label"), [this](int i) { m_staged.refresh_rate = m_refresh_rates[i].rate; });
	m_vsync = m_rows.add_check(page, hb::client::tr("ui.system_menu.graphics.vsync"), [](bool on)
	{
		render::display_settings request = current_display();
		request.vsync = on;
		apply_display_now(request);
	});
	m_aspect = m_rows.add_dropdown(page, hb::client::tr("ui.system_menu.graphics.aspect"), [this](int i)
	{
		m_staged.aspect = i == 1 ? render::aspect_mode::stretch : render::aspect_mode::letterbox;
	});
	m_aspect->set_options({hb::client::tr("ui.system_menu.graphics.aspect.letterbox"), hb::client::tr("ui.system_menu.graphics.aspect.stretch")});
	m_window_border = m_rows.add_check(page, hb::client::tr("ui.system_menu.graphics.borderless_window"), [](bool on)
	{
		render::display_settings request = current_display();
		request.windowed_borderless = on;
		apply_display_now(request);
	});

	m_rows.add_heading(page, hb::client::tr("ui.system_menu.graphics.quality_heading"));
	m_detail = m_rows.add_dropdown(page, hb::client::tr("ui.system_menu.graphics.detail.label"), [this](int i)
	{
		config_manager::get().set_detail_level(i);
		const std::string_view messages[] = {
			hb::client::tr("ui.system_menu.graphics.detail.changed.low"),
			hb::client::tr("ui.system_menu.graphics.detail.changed.medium"),
			hb::client::tr("ui.system_menu.graphics.detail.changed.high"),
		};
		add_event_list(messages[std::clamp(i, 0, 2)], 10);
	});
	m_detail->set_options({hb::client::tr("ui.system_menu.graphics.detail.low"), hb::client::tr("ui.system_menu.graphics.detail.normal"), hb::client::tr("ui.system_menu.graphics.detail.high")});
	check(hb::client::tr("ui.system_menu.graphics.transparency"), [] { return config_manager::get().is_dialog_transparency_enabled(); },
		[](bool on) { config_manager::get().set_dialog_transparency_enabled(on); });
	// Hints the pixel faces (HH-0621); off keeps them antialiased, only unhinted. Applies at once
	check(hb::client::tr("ui.system_menu.graphics.font_hinting"), [] { return config_manager::get().is_font_hinting_enabled(); }, [](bool on)
	{
		config_manager::get().set_font_hinting_enabled(on);
		if (hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer())
			text->set_font_hinting(on);
	});
	// On = a zoomed tier (mid or in), off = the whole map
	check(hb::client::tr("ui.system_menu.graphics.map_zoom"), [] { return config_manager::get().get_minimap_zoom_level() > 0; },
		[](bool on) { config_manager::get().set_minimap_zoom_level(on ? 1 : 0); });
	m_world_aa = add_aa_row(page, hb::client::tr("ui.system_menu.graphics.world_anti_aliasing"), hb::client::tr("ui.system_menu.graphics.world_anti_aliasing_hint").c_str(), &render::anti_aliasing::world);
	m_ui_aa = add_aa_row(page, hb::client::tr("ui.system_menu.graphics.ui_anti_aliasing"), hb::client::tr("ui.system_menu.graphics.ui_anti_aliasing_hint").c_str(), &render::anti_aliasing::ui);

	m_rows.add_heading(page, hb::client::tr("ui.system_menu.graphics.interface_heading"));
	check(hb::client::tr("ui.system_menu.graphics.show_fps"), [] { return config_manager::get().is_show_fps_enabled(); },
		[](bool on) { config_manager::get().set_show_fps_enabled(on); });
	check(hb::client::tr("ui.system_menu.graphics.show_latency"), [] { return config_manager::get().is_show_latency_enabled(); },
		[](bool on) { config_manager::get().set_show_latency_enabled(on); });
	check(hb::client::tr("ui.system_menu.graphics.power_saving"), [] { return config_manager::get().is_background_fps_throttle_enabled(); }, [](bool on)
	{
		config_manager::get().set_background_fps_throttle_enabled(on);
		render::Window::get()->set_background_fps_limit(on ? 5 : 0);
	});
#ifdef _DEBUG
	check(hb::client::tr("ui.system_menu.graphics.tile_grid"), [] { return config_manager::get().is_tile_grid_enabled(); },
		[](bool on) { config_manager::get().set_tile_grid_enabled(on); });
	check(hb::client::tr("ui.system_menu.graphics.patching_grid"), [] { return config_manager::get().is_patching_grid_enabled(); },
		[](bool on) { config_manager::get().set_patching_grid_enabled(on); });
#endif
}

void DialogBox_SysMenu::build_audio(cc::panel* page)
{
	// A row: its on/off box (is_on / set_on, saved at once) and its slider (get / set live, save on release)
	auto volume = [this, page](std::string_view text, std::function<bool()> is_on, std::function<void(bool)> set_on,
		std::function<int()> get, std::function<void(int)> set, std::function<void(int)> save)
	{
		volume_row row;
		row.get = get;
		row.set = std::move(set);
		row.save = [get, save = std::move(save)] { save(get()); };
		add_volume(page, text, std::move(row));
		cc::check_box* box = m_volumes.back().enabled;
		box->set_on_change([set_on = std::move(set_on)](int, bool on)
		{
			set_on(on);
			config_manager::get().save();
		});
		m_rows.track(box, std::move(is_on));
	};
	audio_manager& audio = audio_manager::get();
	config_manager& config = config_manager::get();
	m_rows.add_heading(page, hb::client::tr("ui.system_menu.audio.volume_heading"));
	volume(hb::client::tr("ui.system_menu.audio.master"), [&audio] { return audio.is_master_enabled(); },
		[&audio, &config](bool on) { audio.set_master_enabled(on); config.set_master_enabled(on); },
		[&audio] { return audio.get_master_volume(); }, [&audio](int v) { audio.set_master_volume(v); },
		[&config](int v) { config.set_master_volume(v); });
	volume(hb::client::tr("ui.system_menu.audio.effects"), [&audio] { return audio.is_sound_enabled(); },
		[&audio, &config](bool on) { audio.set_sound_enabled(on); config.set_sound_enabled(on); },
		[&audio] { return audio.get_sound_volume(); }, [&audio](int v) { audio.set_sound_volume(v); },
		[&config](int v) { config.set_sound_volume(v); });
	volume(hb::client::tr("ui.system_menu.audio.ambient"), [&audio] { return audio.is_ambient_enabled(); },
		[&audio, &config](bool on) { audio.set_ambient_enabled(on); config.set_ambient_enabled(on); },
		[&audio] { return audio.get_ambient_volume(); }, [&audio](int v) { audio.set_ambient_volume(v); },
		[&config](int v) { config.set_ambient_volume(v); });
	volume(hb::client::tr("ui.system_menu.audio.ui"), [&audio] { return audio.is_ui_enabled(); },
		[&audio, &config](bool on) { audio.set_ui_enabled(on); config.set_ui_enabled(on); },
		[&audio] { return audio.get_ui_volume(); }, [&audio](int v) { audio.set_ui_volume(v); },
		[&config](int v) { config.set_ui_volume(v); });
	volume(hb::client::tr("ui.system_menu.audio.music"), [&audio] { return audio.is_music_enabled(); },
		[this, &audio, &config](bool on)
		{
			audio.set_music_enabled(on);
			config.set_music_enabled(on);
			if (on)
				hb::client::start_bgm(m_game);
			else
				audio.stop_music();
		},
		[&audio] { return audio.get_music_volume(); }, [&audio](int v) { audio.set_music_volume(v); },
		[&config](int v) { config.set_music_volume(v); });
}

void DialogBox_SysMenu::build_gameplay(cc::panel* page)
{
	auto check = [this, page](std::string_view text, std::function<bool()> get, std::function<void(bool)> set)
	{
		m_rows.track(m_rows.add_check(page, text, std::move(set)), std::move(get));
	};
	m_rows.add_heading(page, hb::client::tr("ui.system_menu.gameplay.heading"));
	check(hb::client::tr("ui.system_menu.gameplay.running_mode"), [] { return config_manager::get().is_running_mode_enabled(); },
		[](bool on) { config_manager::get().set_running_mode_enabled(on); });
	check(hb::client::tr("ui.system_menu.gameplay.capture_mouse"), [] { return config_manager::get().is_mouse_capture_enabled(); }, [](bool on)
	{
		config_manager::get().set_mouse_capture_enabled(on);
		render::Window::get()->set_mouse_capture_enabled(on);
	});
	check(hb::client::tr("ui.system_menu.gameplay.reduced_motion"), [] { return config_manager::get().is_reduced_motion_enabled(); },
		[](bool on) { config_manager::get().set_reduced_motion_enabled(on); });
	check(hb::client::tr("ui.system_menu.gameplay.toggle_to_chat"), [] { return config_manager::get().is_toggle_to_chat_enabled(); },
		[](bool on) { config_manager::get().set_toggle_to_chat_enabled(on); });

	m_rows.add_heading(page, hb::client::tr("ui.system_menu.gameplay.chat_and_map_heading"));
	check(hb::client::tr("ui.system_menu.gameplay.whisper"), [] { return ChatManager::get().is_whisper_enabled(); }, [this](bool on)
	{
		ChatManager::get().set_whisper_enabled(on);
		add_event_list(on
			? hb::client::tr("ui.system_menu.gameplay.whisper_enabled")
			: hb::client::tr("ui.system_menu.gameplay.whisper_disabled"), 10);
	});
	check(hb::client::tr("ui.system_menu.gameplay.shout"), [] { return ChatManager::get().is_shout_enabled(); }, [this](bool on)
	{
		ChatManager::get().set_shout_enabled(on);
		add_event_list(on
			? hb::client::tr("ui.system_menu.gameplay.shout_enabled")
			: hb::client::tr("chat.public.unavailable"), 10);
	});
	check(hb::client::tr("ui.system_menu.gameplay.guide_map"), [this] { return m_game->get_dialog_box_manager().is_enabled(DialogBoxId::GuideMap); }, [this](bool on)
	{
		if (on)
			enable_dialog_box(DialogBoxId::GuideMap, 0, 0, 0);
		else
			disable_dialog_box(DialogBoxId::GuideMap);
	});
}

void DialogBox_SysMenu::build_hotkeys(cc::panel* page)
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	namespace hotkey_action = hb::client::hotkey_action;
	constexpr std::array<std::string_view, hb::client::hotkey_group::count> group_titles{
		"ui.system_menu.hotkeys.group.windows",
		"ui.system_menu.hotkeys.group.combat",
		"ui.system_menu.hotkeys.group.interface",
	};
	// The rebindable actions by group: label | key field | Reset (shown while the key is not the default)
	for (int group = 0; group < hb::client::hotkey_group::count; group++)
	{
		m_rows.add_heading(page, hb::client::tr(group_titles[group]));
		for (int i = 0; i < hotkey_action::count; i++)
		{
			const auto action = static_cast<hotkey_action::type>(i);
			const hb::client::hotkey_info& info = hb::client::hotkey_info_of(action);
			if (info.group != group)
				continue;
			hotkey_row row;
			row.action = action;
			cc::label* label = m_rows.add_label(page, hb::client::tr(info.label_key));
			row.key = page->add<cc::button>(m_rows.next_id(), cc::rect{hotkey_field_x, m_rows.row_y() - 8, hotkey_field_w, hotkey_control_h});
			// A field like a collapsed list's: the key, or the prompt while it waits for one
			row.key->set_render_handler([this, &kit, action](const cc::control& c)
			{
				const cc::rect sb = c.screen_bounds();
				const hb::client::form_style style;
				const bool capturing = m_capturing == action;
				const hb::client::key_combo& combo = hb::client::hotkey_bindings::get().combo(action);
				kit.inset({sb.x, sb.y, sb.w, sb.h}, style.field, style.field_darken, m_alpha);
				const std::string text = capturing ? hb::client::tr("ui.system_menu.hotkeys.press_key")
					: combo.empty() ? hb::client::tr("ui.system_menu.hotkeys.unbound") : hb::client::combo_text(combo);
				const Color& color = capturing ? style.text_open : (c.is_highlighted() ? style.text_current : style.text);
				kit.clipped_text({sb.x + style.text_x, sb.y, sb.w - 2 * style.text_x, sb.h}, text, color, 1.0f, hb::shared::text::Align::Center);
			});
			row.key->set_on_click([this, action](int) { toggle_capture(action); });
			m_rows.link(label, row.key);
			row.reset = page->add<cc::button>(m_rows.next_id(), cc::rect{hotkey_reset_x, m_rows.row_y() - 8, hotkey_reset_w, hotkey_control_h});
			row.reset->set_render_handler([this, &kit](const cc::control& c)
			{
				if (!c.is_effectively_enabled())
					return;
				const cc::rect sb = c.screen_bounds();
				kit.button(kit.style_of(hb::client::button_layout::small), hb::client::tr("ui.button.reset"), {sb.x, sb.y, sb.w, sb.h},
					c.is_highlighted(), m_alpha);
			});
			row.reset->set_on_click([this, action](int)
			{
				cancel_capture();
				hb::client::hotkey_bindings::get().reset(action);
				apply_hotkeys();
			});
			m_hotkey_rows.push_back(row);
			m_rows.skip_row();
		}
	}

	// The fixed keys, shown but not bindable
	m_rows.add_heading(page, hb::client::tr("ui.system_menu.hotkeys.group.fixed"));
	const auto fixed = [this, page](std::string_view label_key, hb::client::key_combo combo)
	{
		m_rows.add_info_centered(page, hb::client::tr(label_key), [combo] { return hb::client::combo_text(combo); }, hotkey_field_x, hotkey_field_w);
	};
	fixed("ui.system_menu.hotkeys.fixed.chat", {KeyCode::Enter});
	fixed("ui.system_menu.hotkeys.fixed.full_screen", {KeyCode::Enter, false, false, true});
	fixed("ui.system_menu.hotkeys.fixed.log_out", {KeyCode::F4, false, false, true});
	fixed("ui.system_menu.hotkeys.fixed.cancel", {KeyCode::Escape});
	m_rows.add_info_centered(page, hb::client::tr("ui.system_menu.hotkeys.fixed.whisper_recall"),
		[] { return hb::client::tr("ui.system_menu.hotkeys.fixed.whisper_recall_keys"); }, hotkey_field_x, hotkey_field_w);
	m_rows.add_info_centered(page, hb::client::tr("ui.system_menu.hotkeys.fixed.text_editing"),
		[] { return hb::client::tr("ui.system_menu.hotkeys.fixed.text_editing_keys"); }, hotkey_field_x, hotkey_field_w);
}

void DialogBox_SysMenu::toggle_capture(hb::client::hotkey_action::type action)
{
	if (m_capturing == action)
	{
		cancel_capture();
		return;
	}
	m_capturing = action;
	hb::client::hotkey_capture::get().begin([this, action](hb::client::hotkey_capture_result::type result, const hb::client::key_combo& combo)
	{
		on_captured(action, result, combo);
	});
}

void DialogBox_SysMenu::cancel_capture()
{
	if (m_capturing < 0)
		return;
	m_capturing = -1;
	hb::client::hotkey_capture::get().cancel();
}

void DialogBox_SysMenu::on_captured(hb::client::hotkey_action::type action, hb::client::hotkey_capture_result::type result,
	const hb::client::key_combo& combo)
{
	namespace refusal = hb::client::hotkey_refusal;
	m_capturing = -1;
	hb::client::hotkey_bindings& bindings = hb::client::hotkey_bindings::get();
	if (result == hb::client::hotkey_capture_result::cancelled)
		return;
	if (result == hb::client::hotkey_capture_result::cleared)
	{
		bindings.assign(action, {});
		apply_hotkeys();
		return;
	}
	if (combo == bindings.combo(action))
		return;
	if (const refusal::type why = bindings.check_assignable(action, combo); why != refusal::none)
	{
		m_prompt = {hotkey_prompt::refused, action, action, combo, why};
		return;
	}
	if (const auto taken = bindings.variant_owner_of(action, combo))
	{
		m_prompt = {hotkey_prompt::refused, action, *taken, combo, refusal::taken};
		return;
	}
	if (const auto owner = bindings.owner_of(combo, action))
	{
		m_prompt = {hotkey_prompt::conflict, action, *owner, combo, refusal::none};
		return;
	}
	bindings.assign(action, combo);
	apply_hotkeys();
}

void DialogBox_SysMenu::apply_hotkeys()
{
	if (Screen_OnGame* screen = m_game->on_game())
		screen->register_hotkeys();
}

// =============================================================================
// PER FRAME
// =============================================================================
cc::input_state DialogBox_SysMenu::controls_input()
{
	namespace input = hb::shared::input;
	cc::input_state state;
	// The wheel as a level: the deltas this dialog has seen (update_all runs once per presented frame)
	m_wheel_delta = input::get_mouse_wheel_delta();
	m_wheel_total += m_wheel_delta;
	state.mouse_wheel = m_wheel_total;

	const bool left = input::is_mouse_button_down(input::MouseButton::Left);
	// An open list sees every press, so a click anywhere (off the menu too) closes it
	const bool ours = !input::is_suppressed() && (any_list_open() || manager().dialog_at_mouse() == DialogBoxId::SystemMenu);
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

void DialogBox_SysMenu::sync_controls()
{
	const bool confirming = m_confirm.active;
	const bool prompting = is_hotkey_prompt_active();
	show_control(*m_popup, confirming);
	show_control(*m_hotkey_popup, prompting);
	show_control(*m_prompt_swap, m_prompt.mode == hotkey_prompt::conflict);
	show_control(*m_prompt_cancel, m_prompt.mode == hotkey_prompt::conflict);
	show_control(*m_prompt_ok, m_prompt.mode == hotkey_prompt::refused);
	enable_control(*m_main, !confirming && !prompting);
	show_control(*m_restart, player().m_hp <= 0 && m_game->m_restart_count == -1);
	const bool pending = is_display_pending();
	show_control(*m_apply, pending);
	show_control(*m_revert, pending);
	// Reset All while a key is rebound; the capture's hint takes the footer while it waits
	const hb::client::hotkey_bindings& bindings = hb::client::hotkey_bindings::get();
	show_control(*m_reset_all, m_tabs->active() == tab::hotkeys && !pending && m_capturing < 0 && !bindings.all_default());
	for (const hotkey_row& row : m_hotkey_rows)
		enable_control(*row.reset, !bindings.is_default(row.action));
#ifdef DEF_CLAUDE_TESTING
	show_control(*m_debug, !pending);   // Apply takes the corner while a display change is staged
#endif

	m_rows.sync_checks();
	const bool sound = audio_manager::get().is_sound_available();
	for (volume_row& row : m_volumes)
		enable_control(*row.enabled, sound);

	// Display rows: the staged picks, greyed by the staged mode (Resolution under borderless shows the desktop,
	// Aspect is for the fullscreen modes); Refresh Rate is the frame cap, so VSync greys it outside exclusive
	const render::display_settings& current = current_display();
	const auto mode_row = std::find(m_modes.begin(), m_modes.end(), m_staged.mode);
	m_window_mode->set_selected(mode_row != m_modes.end() ? static_cast<int>(mode_row - m_modes.begin()) : 0);

	const bool borderless = m_staged.mode == render::window_mode::borderless_fullscreen;
	int resolution_row = 0;
	if (borderless)
	{
		const auto desktop = std::find_if(m_resolutions.begin(), m_resolutions.end(),
			[](const render::resolution_option& r) { return r.desktop; });
		resolution_row = desktop != m_resolutions.end() ? static_cast<int>(desktop - m_resolutions.begin()) : 0;
	}
	else if (const render::resolution_option* nearest = render::nearest_resolution(m_resolutions, m_staged.width, m_staged.height))
		resolution_row = static_cast<int>(nearest - m_resolutions.data());
	m_resolution->set_selected(resolution_row);
	enable_control(*m_resolution, !borderless);

	int refresh_row = 0;
	for (size_t i = 0; i < m_refresh_rates.size(); i++)
	{
		if (std::abs(m_refresh_rates[i].rate - m_staged.refresh_rate) < std::abs(m_refresh_rates[refresh_row].rate - m_staged.refresh_rate))
			refresh_row = static_cast<int>(i);
	}
	m_refresh->set_selected(refresh_row);
	enable_control(*m_refresh, !current.vsync || m_staged.mode == render::window_mode::exclusive_fullscreen);

	m_vsync->set_checked(current.vsync);
	m_aspect->set_selected(m_staged.aspect == render::aspect_mode::stretch ? 1 : 0);
	enable_control(*m_aspect, m_staged.mode != render::window_mode::windowed);
	m_window_border->set_checked(current.windowed_borderless);
	enable_control(*m_window_border, current.mode == render::window_mode::windowed && m_staged.mode == render::window_mode::windowed);
	m_detail->set_selected(config_manager::get().get_detail_level());
	const auto step_row = [](int strength)
	{
		const auto at = std::ranges::find(render::aa_strength_steps, render::snap_aa_strength(strength));
		return static_cast<int>(at - render::aa_strength_steps.begin());
	};
	m_world_aa->set_selected(step_row(config_manager::get().get_anti_aliasing().world));
	m_ui_aa->set_selected(step_row(config_manager::get().get_anti_aliasing().ui));

	m_rows.sync_labels();
	// The kit skins draw at the control's opacity: the dialog transparency setting
	m_main->walk([this](cc::control& c) { c.set_opacity(m_alpha); });
}

void DialogBox_SysMenu::handle_drags()
{
	// A held control keeps its hold while the mouse button is down, wherever the mouse goes
	m_tabs->handle_drag(m_input.mouse_y);
	for (int i = 0; i < static_cast<int>(m_volumes.size()); i++)
	{
		volume_row& row = m_volumes[i];
		if (row.slider->is_held())
		{
			const int knob_x = row.slider->screen_bounds().x + slider_knob_x;
			row.set(std::clamp(m_input.mouse_x - knob_x, 0, 100));
			m_dragged_volume = i;
		}
		else if (m_dragged_volume == i)
		{
			row.save();   // saved once, when the drag ends
			m_dragged_volume = -1;
		}
	}
}

void DialogBox_SysMenu::update_controls()
{
	m_frame->set_local_bounds({m_x, m_y, dlg_w, dlg_h});
	// A list opens upward rather than past the dialog's bottom, so it never hangs over the world
	m_controls.set_screen_size(m_x + dlg_w, m_y + dlg_h);
	m_alpha = hb::client::dialog_alpha();

	// Nothing staged: the rows follow what is in effect (a change made elsewhere, an exclusive mode's answer)
	if (!m_confirm.active && !is_display_pending())
		m_staged = current_display();
	sync_controls();
	m_tabs->layout();

	const bool was_left = m_prev_left;
	m_input = controls_input();
	if (!m_input.mouse_left_down)
		m_is_scroll_selected = false;
	// A waiting capture ends on another tab or a press anywhere but its own field (whose click ends it itself)
	if (m_capturing >= 0)
	{
		const auto row = std::ranges::find(m_hotkey_rows, m_capturing, [](const hotkey_row& r) { return static_cast<int>(r.action); });
		const bool pressed = m_prev_left && !was_left;
		const bool on_field = row != m_hotkey_rows.end() && row->key->is_hovered();
		if (m_tabs->active() != tab::hotkeys || (pressed && !on_field))
			cancel_capture();
	}
	// The wheel: an open list scrolls itself (the collection hands it the wheel); otherwise this dialog's own
	const bool list_open = any_list_open();
	const int wheel = m_wheel_delta;
	m_controls.update(m_input, GameClock::get_time_ms());
	handle_drags();
	if (wheel != 0 && !list_open && !any_list_open() && !m_confirm.active && !is_hotkey_prompt_active())
		m_tabs->handle_wheel(wheel > 0 ? 1 : -1);
}

// =============================================================================
// DISPLAY STAGING
// =============================================================================
void DialogBox_SysMenu::rebuild_display_options()
{
	const render::IWindow* window = render::Window::get();
	if (!window)
		return;
	m_modes.clear();
	std::vector<std::string> labels;
	for (const render::window_mode::type mode : {render::window_mode::windowed, render::window_mode::borderless_fullscreen,
		render::window_mode::exclusive_fullscreen})
	{
		if (window->is_window_mode_supported(mode))
		{
			m_modes.push_back(mode);
			labels.emplace_back(window_mode_text(mode));
		}
	}
	m_window_mode->set_options(std::move(labels));

	m_resolutions = window->get_resolution_options();
	labels.clear();
	for (const render::resolution_option& option : m_resolutions)
	{
		const auto aspect = render::resolution_aspect_ratio(option.width, option.height);
		const auto width = std::to_string(option.width);
		const auto height = std::to_string(option.height);
		const auto aspect_width = std::to_string(aspect.width);
		const auto aspect_height = std::to_string(aspect.height);
		const std::initializer_list<hb::client::localization::value_pair> values{
			{"width", width},
			{"height", height},
			{"aspect_width", aspect_width},
			{"aspect_height", aspect_height},
		};
		labels.push_back(option.desktop
			? hb::client::tr("ui.system_menu.graphics.resolution.desktop_option", values)
			: hb::client::tr("ui.system_menu.graphics.resolution.option", values));
	}
	m_resolution->set_options(std::move(labels));

	m_refresh_rates = window->get_refresh_options();
	labels.clear();
	for (const render::refresh_option& option : m_refresh_rates)
	{
		labels.push_back(option.rate > 0
			? hb::client::tr("ui.system_menu.graphics.refresh_rate.option", {{"hertz", std::to_string(option.rate)}})
			: hb::client::tr("ui.system_menu.graphics.refresh_rate.unlimited"));
	}
	m_refresh->set_options(std::move(labels));
}

bool DialogBox_SysMenu::is_display_pending() const
{
	if (m_confirm.active)
		return false;
	const render::display_settings& current = current_display();
	// Borderless always uses the desktop, so its size is not a pick
	const bool resized = m_staged.mode != render::window_mode::borderless_fullscreen &&
		(m_staged.width != current.width || m_staged.height != current.height);
	return m_staged.mode != current.mode || m_staged.refresh_rate != current.refresh_rate ||
		m_staged.aspect != current.aspect || resized;
}

void DialogBox_SysMenu::apply_pending()
{
	render::display_settings request = current_display();
	request.mode = m_staged.mode;
	request.refresh_rate = m_staged.refresh_rate;
	request.aspect = m_staged.aspect;
	if (m_staged.mode != render::window_mode::borderless_fullscreen)
	{
		request.width = m_staged.width;
		request.height = m_staged.height;
	}
	apply_staged(request);
	m_staged = current_display();   // what took effect (an exclusive mode can answer with a nearby size)
}

void DialogBox_SysMenu::apply_staged(const render::display_settings& request)
{
	m_confirm.before = current_display();   // a copy: the apply replaces it
	m_confirm.requested = request;
	if (!apply_to_window(request))
		add_event_list(hb::client::tr("ui.system_menu.display.apply_inexact"), 10);
	m_confirm.deadline_ms = GameClock::get_time_ms() + confirm_ms;
	m_confirm.active = true;
}

void DialogBox_SysMenu::keep_display()
{
	if (!m_confirm.active)
		return;
	m_confirm.active = false;
	persist_display(m_confirm.requested, m_confirm.before);
}

void DialogBox_SysMenu::revert_display()
{
	if (!m_confirm.active)
		return;
	m_confirm.active = false;
	// What was in effect before Apply: the saved settings never changed, so there is nothing to save. The staged
	// rows go back with it, or they would show the reverted change as pending
	if (!apply_to_window(m_confirm.before))
		add_event_list(hb::client::tr("ui.system_menu.display.restore_inexact"), 10);
	// Teardown can reach here (on_uninitialize) after the window is gone
	if (render::Window::get())
		m_staged = current_display();
}

// =============================================================================
// DIALOG HOOKS
// =============================================================================
bool DialogBox_SysMenu::on_enable(int, int64_t, int, std::string_view)
{
	// Every way out without Keep reverts, so a confirm still marked active on a reopen is stale: drop it, never
	// revert. (enable_dialog_box also calls this on an open menu; its popup stays.)
	if (!is_enabled())
	{
		m_confirm = {};
		m_prompt = {};
	}
	rebuild_display_options();
	m_staged = current_display();
	// The click that opened the menu is not a click on its controls
	m_controls.discard_pending_input(controls_input());
	return true;
}

bool DialogBox_SysMenu::on_disable()
{
	// Closing the menu while the popup asks is not a Keep; a waiting capture or a hotkey question ends with it
	revert_display();
	cancel_capture();
	m_prompt = {};
	m_rows.close_lists();
	return true;
}

void DialogBox_SysMenu::on_update()
{
	if (m_confirm.active && static_cast<int32_t>(GameClock::get_time_ms() - m_confirm.deadline_ms) >= 0)
		revert_display();
	update_controls();
}

void DialogBox_SysMenu::on_draw()
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	const hb::client::kit_dialog frame(kit, hb::client::kit_point{dlg_w, dlg_h}, hb::client::kit_point{m_x, m_y}, m_alpha,
		hb::client::panel_style{"stone_cloth", "wood_light", "gold"});
	const auto& title = hb::client::tr("ui.system_menu.title");
	frame.title(title, title_y, kit_layout::title_fill);
	// The waves 22 px from the title's ink each side, smaller than elsewhere: 0.336 keeps their old 32 px with the
	// higher-resolution art (HH-0624)
	const int wave_y = frame.title_cap_middle(title, title_y);
	const int reach = kit.drawn_width("title_red", title) / 2 + 22;
	frame.flourish("divider_wave", dlg_w / 2 - reach, wave_y, false, 0.336f);
	frame.flourish("divider_wave", dlg_w / 2 + reach, wave_y, true, 0.336f);
	m_tabs->draw_fields(frame);
	// The pages keep their rows inside the pane themselves (menu_tab_kit); an open list and the popup may cover the
	// whole menu, never the world
	clip_content(m_x, m_y, {0, 0, dlg_w, dlg_h});

	// Footer: a staged display change, else (outside the information page) that changes apply at once. Text stays
	// opaque under dialog transparency, as the sprite menu's did
	if (is_display_pending())
		draw_footer_text(hb::client::tr("ui.system_menu.display.pending"), role::warning);
	else if (m_capturing >= 0)
		draw_footer_text(hb::client::tr("ui.system_menu.hotkeys.capture_hint"), role::label);
	else if (m_tabs->active() != tab::general && !m_confirm.active)
		draw_footer_text(hb::client::tr("ui.system_menu.display.applies_immediately"), role::disabled);

	m_controls.render();
	const std::string cut = m_confirm.active ? std::string{} : hb::client::cut_dropdown_text(*m_frame, kit);
	if (const char* hint = m_controls.active_tooltip(); hint && !any_list_open())
	{
		const frame_layer layer(*this);
		const std::string lines = cut.empty() ? std::string(hint) : std::format("{}\n{}", cut, hint);
		draw_hint(lines);
	}
	else if (!cut.empty())
	{
		add_hint_line(cut);
	}
}

void DialogBox_SysMenu::draw_footer_text(std::string_view text, role::type text_role) const
{
	int right = pane.x + pane.w;
#ifdef DEF_CLAUDE_TESTING
	for (const cc::button* button : {m_revert, m_apply, m_reset_all, m_debug})
#else
	for (const cc::button* button : {m_revert, m_apply, m_reset_all})
#endif
	{
		if (button && button->is_visible())
			right = (std::min)(right, button->local_bounds().x - footer_text_gap);
	}
	render::IRenderer* renderer = render::Renderer::get();
	const hb::shared::geometry::GameRectangle outer = renderer->get_clip_area();
	renderer->set_clip_area(m_x + pane.x, m_y + footer_button_y, right - pane.x, hb::client::regular_button.y);
	draw(m_game->get_panel_kit(), "row_value", text, m_x + label_x, m_y + footer_y, hb::client::text_anchor::lcap, text_role);
	renderer->set_clip_area(outer.x, outer.y, outer.width, outer.height);
}

bool DialogBox_SysMenu::on_click()
{
	// The controls act on the release themselves (update_controls); the click stays with the menu
	return true;
}

PressResult DialogBox_SysMenu::on_press()
{
	// A press on a control, an open list or the popup is not the start of a dialog drag
	if (m_confirm.active || is_hotkey_prompt_active() || any_list_open())
		return PressResult::ScrollClaimed;
	const int mx = hb::shared::input::get_mouse_x();
	const int my = hb::shared::input::get_mouse_y();
	bool on_control = false;
	m_main->walk([&](const cc::control& c)
	{
		on_control = on_control || (c.is_focusable() && c.is_effectively_visible() && c.is_effectively_enabled() &&
			cc::rect_contains(c.screen_bounds(), mx, my));
	});
	return on_control ? PressResult::ScrollClaimed : PressResult::Normal;
}
