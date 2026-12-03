#pragma once
#include "dialog_box.h"
#include "dialog_box_ids.h"
#include "global_def.h"
#include <string_view>
#include <vector>

class DialogBox_StatusOverlay : public IDialogBox
{
public:
	DialogBox_StatusOverlay(CGame* game);
	~DialogBox_StatusOverlay() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;

	bool is_draggable() const override { return false; }
	bool cancels_text_input_on_enable() const override { return false; }

private:
	// One clickable notice above the HUD
	enum class entry
	{
		level_up,
		restart,
		tester,
	};

	struct row
	{
		entry kind;
		ui_rect rect;   // relative to the dialog origin
	};

	static constexpr int padding = 10;
	static constexpr int gap = 4;
	static constexpr int margin_right = 8;
	static constexpr int above_hud = 20;
	static constexpr uint32_t pulse_period_ms = 1530;   // one full rise and fall

	// Active entries in arrival order: the oldest first (drawn on top), the newest last (drawn at the bottom)
	std::vector<row> m_rows;

	bool is_active(entry kind) const;
	void handle_click(entry kind);
	static std::string_view label(entry kind);
};
