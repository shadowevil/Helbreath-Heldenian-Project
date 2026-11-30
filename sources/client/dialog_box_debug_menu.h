#pragma once
#include "claude_testing.h"

#ifdef DEF_CLAUDE_TESTING
#include "dialog_box.h"
#include "control_collection.h"
#include "menu_tab_kit.h"
#include <cstdint>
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

// The debug menu (HH-0204, HH-0208): a Debug-build-only dialog, opened with Ctrl+Shift+D, that hosts the developer views
// kept off the player's System Menu, one per tab of a left-hand tab column like the System Menu's (any number of tabs).
// The first tab is the animation tuning view (HH-0140 G4 S6), the CControls face of
// animation::tuning that the agent bridge's anim_tune command also drives. Picking an entity holds it with the chosen
// action, facing and speed; a new action or facing plays from frame 0. The rows re-read the view every frame, so a
// bridge change shows here too.
class DialogBox_DebugMenu : public IDialogBox
{
public:
	DialogBox_DebugMenu(CGame* game);
	~DialogBox_DebugMenu() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;
	PressResult on_press() override;
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;
	bool on_disable() override;

private:
	/// <summary>Registers the tabs, one call each (menu_tab_kit, shared with the System Menu); a tab's page is built by a function taking its panel, its rows from m_rows.</summary>
	/// <tags>debug menu, tabs, controls</tags>
	void build_controls();
	void build_animation(cc::panel* page);
	void sync_animation();

	bool any_list_open() const { return m_rows.any_list_open(); }
	/// <summary>The mouse for the controls: away unless this dialog is the one under it (or a press began here).</summary>
	/// <tags>debug menu, input, mouse</tags>
	cc::input_state controls_input();

	cc::control_collection m_controls;
	cc::panel* m_frame = nullptr;   // at the dialog's position
	hb::client::menu_rows m_rows;                       // the pages' row builders
	std::unique_ptr<hb::client::menu_tab_kit> m_tabs;   // the tab column and pages

	cc::dropdown* m_tune_entity = nullptr;
	cc::dropdown* m_tune_action = nullptr;
	cc::dropdown* m_tune_dir = nullptr;
	cc::dropdown* m_tune_speed = nullptr;
	std::vector<uint16_t> m_tune_ids;   // the entity list's rows after "None"
	std::string m_tune_reload = "-";    // the last reload's result

	float m_alpha = 1.0f;
	cc::input_state m_input;   // this frame's controls input
	int m_wheel_total = 0;     // the wheel as a level, for the collection
	int m_wheel_delta = 0;     // this frame's share of it, for the menu's own wheel
	bool m_press_ours = false;
	bool m_prev_left = false;
};
#endif
