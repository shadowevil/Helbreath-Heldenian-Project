#pragma once
#include "dialog_box.h"
#include "control_collection.h"
#include "dialog_text_styles.h"
#include "display_settings.h"
#include "hotkey_bindings.h"
#include "menu_tab_kit.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cc
{
	class button;
	class check_box;
	class dropdown;
	class label;
}

// The system menu (mockup b2, HH-0119): a tab column (General, Graphics, Audio, Gameplay, Hotkeys, then Log Out and
// Restart), a settings pane of labelled dropdowns, check boxes and sliders, and a footer. Every control is a
// CControls control; the frame panel follows the dialog. The display rows are staged (HH-0118): Apply applies
// them and a popup keeps them or reverts after 15 s; VSync and the window border apply at once. The Hotkeys page
// (HH-0681) rebinds the game's hotkeys: click a key, press the new one; a conflict or a refused key asks in a popup.
class DialogBox_SysMenu : public IDialogBox
{
public:
	DialogBox_SysMenu(CGame* game);
	~DialogBox_SysMenu() override;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;
	PressResult on_press() override;
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;
	bool on_disable() override;
	// Leaving the game or a map reset is not a Keep: an applied, unconfirmed display change goes back; a waiting
	// key capture and a hotkey question end too (these paths skip on_disable)
	void discard_unconfirmed_display()
	{
		revert_display();
		cancel_capture();
		m_prompt = {};
	}
	// The keep-or-revert popup is up: the display is not the player's to change meanwhile
	bool is_display_confirm_active() const { return m_confirm.active; }

private:
	struct tab
	{
		enum type
		{
			general,
			graphics,
			audio,
			gameplay,
			hotkeys,
			count
		};
	};

	// A Hotkeys page row: the action, its key field (click to capture) and its reset button
	struct hotkey_row
	{
		hb::client::hotkey_action::type action = hb::client::hotkey_action::help;
		cc::button* key = nullptr;
		cc::button* reset = nullptr;
	};

	// The Hotkeys page's popup: a conflict (Swap or Cancel) or a refused key (Ok)
	struct hotkey_prompt
	{
		enum mode_type
		{
			none,
			conflict,
			refused
		};
		mode_type mode = none;
		hb::client::hotkey_action::type action = hb::client::hotkey_action::help;
		hb::client::hotkey_action::type other = hb::client::hotkey_action::help;   // the conflict's (or the taken variant's) owner
		hb::client::key_combo combo;
		hb::client::hotkey_refusal::type refusal = hb::client::hotkey_refusal::none;
	};

	// A volume row: its on/off box and slider, read from and written to the audio manager
	struct volume_row
	{
		cc::check_box* enabled = nullptr;
		cc::button* slider = nullptr;
		std::function<int()> get;
		std::function<void(int)> set;
		std::function<void()> save;
	};

	void build_controls();
	void build_general(cc::panel* page);
	void build_graphics(cc::panel* page);
	void build_audio(cc::panel* page);
	void build_gameplay(cc::panel* page);
	void build_hotkeys(cc::panel* page);
	void build_popup();
	void build_hotkey_popup();

	/// <summary>Starts or stops capturing a row's new key (a second click on the same field stops it).</summary>
	/// <tags>system menu, hotkeys, key capture</tags>
	void toggle_capture(hb::client::hotkey_action::type action);
	void cancel_capture();
	/// <summary>The capture's result: clear, refuse, ask about a conflict, or bind; the hotkeys are registered again at once.</summary>
	/// <tags>system menu, hotkeys, conflict, rebinding</tags>
	void on_captured(hb::client::hotkey_action::type action, hb::client::hotkey_capture_result::type result, const hb::client::key_combo& combo);
	/// <summary>Registers the game's hotkeys again from the changed bindings.</summary>
	void apply_hotkeys();
	bool is_hotkey_prompt_active() const { return m_prompt.mode != hotkey_prompt::none; }
	/// <summary>Draws the footer's line, clipped short of the first footer button showing so neither covers the other (d-082).</summary>
	/// <tags>system menu, footer, clipping</tags>
	void draw_footer_text(std::string_view text, hb::client::dialog_text::role::type text_role) const;

	// The rows and tab column are the shared menu_tab_kit's (HH-0208); the volume and anti-aliasing rows are this menu's
	void add_volume(cc::panel* page, std::string_view text, volume_row row);
	/// <summary>An anti-aliasing strength row: a dropdown of the steps writing one field, applied at once, its hint a tooltip on the row.</summary>
	/// <tags>system menu, anti-aliasing, dropdown</tags>
	/// <remarks>HH-0206.</remarks>
	cc::dropdown* add_aa_row(cc::panel* page, std::string_view text, const char* hint,
		int hb::shared::render::anti_aliasing::* field);
	/// <summary>Draws the hovered row's tooltip beside the mouse (lines split at '\n').</summary>
	/// <tags>system menu, tooltip, hint</tags>
	void draw_hint(std::string_view hint) const;

	void update_controls();
	void sync_controls();         // values, enabled and visible states from the settings
	void handle_drags();
	bool any_list_open() const { return m_rows.any_list_open(); }
	/// <summary>The mouse for the controls: away unless this dialog is the one under it (or a press began here). Mouse and wheel only.</summary>
	/// <tags>system menu, input, mouse</tags>
	/// <remarks>The keys belong to the game (chat, hotkeys) while the menu is open.</remarks>
	cc::input_state controls_input();

	void rebuild_display_options();   // the mode, resolution and refresh lists the window offers
	bool is_display_pending() const;  // a staged row differs from what is in effect
	void apply_pending();             // Apply: the staged rows over the current settings
	// Apply through the window with a keep-or-revert popup; nothing is saved until Keep
	void apply_staged(const hb::shared::render::display_settings& request);
	void keep_display();
	void revert_display();

	struct display_confirm
	{
		bool active = false;
		hb::shared::render::display_settings before;      // what Revert re-applies
		hb::shared::render::display_settings requested;   // what Keep saves
		uint32_t deadline_ms = 0;                         // Revert by itself at this time
	};
	display_confirm m_confirm;
	// Window mode, size, refresh rate and aspect as picked; the other fields are unused
	hb::shared::render::display_settings m_staged;
	std::vector<hb::shared::render::window_mode::type> m_modes;   // the window mode dropdown's rows
	std::vector<hb::shared::render::resolution_option> m_resolutions;
	std::vector<hb::shared::render::refresh_option> m_refresh_rates;

	cc::control_collection m_controls;
	cc::panel* m_frame = nullptr;     // at the dialog's position
	cc::panel* m_main = nullptr;      // everything but the popup (disabled while it asks)
	cc::panel* m_popup = nullptr;
	hb::client::menu_rows m_rows;                       // the pages' row builders
	std::unique_ptr<hb::client::menu_tab_kit> m_tabs;   // the tab column and pages
	cc::button* m_logout = nullptr;
	cc::button* m_restart = nullptr;
	cc::button* m_apply = nullptr;
	cc::button* m_revert = nullptr;
#ifdef DEF_CLAUDE_TESTING
	cc::button* m_debug = nullptr;   // opens the debug menu (testing builds only, HH-0622)
#endif
	std::vector<volume_row> m_volumes;
	std::vector<hotkey_row> m_hotkey_rows;
	cc::button* m_reset_all = nullptr;
	cc::panel* m_hotkey_popup = nullptr;
	cc::button* m_prompt_swap = nullptr;
	cc::button* m_prompt_cancel = nullptr;
	cc::button* m_prompt_ok = nullptr;
	hotkey_prompt m_prompt;
	int m_capturing = -1;   // the action whose new key is awaited, -1 none

	cc::dropdown* m_window_mode = nullptr;
	cc::dropdown* m_resolution = nullptr;
	cc::dropdown* m_refresh = nullptr;
	cc::check_box* m_vsync = nullptr;
	cc::dropdown* m_aspect = nullptr;
	cc::check_box* m_window_border = nullptr;
	cc::dropdown* m_detail = nullptr;
	cc::dropdown* m_world_aa = nullptr;   // anti-aliasing strengths, one row per render::aa_strength_steps choice
	cc::dropdown* m_ui_aa = nullptr;

	float m_alpha = 1.0f;
	cc::input_state m_input;   // this frame's controls input
	int m_wheel_total = 0;   // the wheel as a level, for the collection
	int m_wheel_delta = 0;   // this frame's share of it, for the menu's own wheel
	bool m_press_ours = false;
	bool m_prev_left = false;
	int m_dragged_volume = -1;   // the volume slider being dragged, saved on release
};
