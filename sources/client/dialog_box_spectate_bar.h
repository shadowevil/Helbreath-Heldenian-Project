#pragma once

#include "dialog_box.h"
#include "control_collection.h"
#include <cstdint>
#include <string_view>

namespace cc
{
	class check_box;
}

/// <summary>The /spectate cycle bar (HH-0679): in place of the HUD panel while a GM watches another player. Previous,
/// the watched player's name, side and place in the cycle, next, and leave; each button sends its /spectate
/// sub-command. An "Auto-cycle" check box (off by default, off again on each start) sends "next" every
/// spectate_bar::auto_cycle_interval_ms; a manual cycle restarts the interval.</summary>
/// <remarks>Shown and hidden by hb::client::spectate::keep_bar, never by the player: not draggable, no right-click
/// close.</remarks>
class DialogBox_SpectateBar : public IDialogBox
{
public:
	DialogBox_SpectateBar(CGame* game);
	~DialogBox_SpectateBar() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;
	PressResult on_press() override;
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;
	bool is_draggable() const override { return false; }

private:
	/// <summary>The mouse for the controls: away unless this dialog is the one under it (or a press began here).</summary>
	/// <tags>spectate, input, mouse</tags>
	cc::input_state controls_input();

	/// <summary>Starts the auto-cycle interval from now: a manual cycle, the box being checked, or a cycle by the timer.</summary>
	/// <tags>spectate, auto-cycle, timer</tags>
	void restart_auto_cycle();

	cc::control_collection m_controls;
	cc::panel* m_frame = nullptr;   // at the dialog's position
	cc::check_box* m_auto_cycle = nullptr;
	std::uint32_t m_auto_cycle_start_ms = 0;   // GameClock time the interval began
	float m_alpha = 1.0f;
	bool m_press_ours = false;
	bool m_prev_left = false;
};
