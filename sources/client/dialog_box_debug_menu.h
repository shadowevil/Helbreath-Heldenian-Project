#pragma once
#include "claude_testing.h"

#ifdef DEF_CLAUDE_TESTING
#include "dialog_box.h"
#include "control_collection.h"
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace cc
{
	class button;
	class check_box;
	class dropdown;
	class label;
}

// The debug menu (HH-0204): a Debug-build-only dialog, opened with Ctrl+Shift+D, that hosts the developer views kept off
// the player's System Menu. It holds the animation tuning view (HH-0140 G4 S6), the CControls face of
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
	bool on_enable(int type, int64_t v1, int v2, const char* string) override;
	bool on_disable() override;

private:
	void build_controls();
	void build_animation();
	void sync_animation();

	// Row builders at m_row_y (dialog-relative cap middle); each advances m_row_y
	void add_heading(const char* text);
	cc::label* add_label(const char* text);
	cc::check_box* add_check(const char* text, std::function<void(bool)> on_change);
	cc::dropdown* add_dropdown(const char* text, std::function<void(int)> on_change);
	void add_info(const char* text, std::function<std::string()> value);
	cc::button* add_button(int x, int w, std::string text);

	bool any_list_open() const;
	// The mouse for the controls: away unless this dialog is the one under it (or a press began here)
	cc::input_state controls_input();

	cc::control_collection m_controls;
	cc::panel* m_frame = nullptr;   // at the dialog's position
	std::vector<std::pair<cc::label*, cc::control*>> m_label_links;   // a row's label greys with its control
	std::vector<cc::dropdown*> m_lists;                               // every dropdown, for the open-list checks
	std::vector<std::pair<cc::check_box*, std::function<bool()>>> m_checks;   // boxes mirroring the view

	cc::dropdown* m_tune_entity = nullptr;
	cc::dropdown* m_tune_action = nullptr;
	cc::dropdown* m_tune_dir = nullptr;
	cc::dropdown* m_tune_speed = nullptr;
	std::vector<uint16_t> m_tune_ids;   // the entity list's rows after "None"
	std::string m_tune_reload = "-";    // the last reload's result

	int m_row_y = 0;
	int m_next_id = 100;
	float m_alpha = 1.0f;
	cc::input_state m_input;   // this frame's controls input
	int m_wheel_total = 0;     // the wheel as a level, for the collection
	bool m_press_ours = false;
	bool m_prev_left = false;
};
#endif
