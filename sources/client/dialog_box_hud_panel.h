#pragma once
#include "dialog_box.h"
#include "dialog_box_ids.h"
#include "global_def.h"
#include <string_view>

class DialogBox_HudPanel : public IDialogBox
{
public:
	DialogBox_HudPanel(CGame* game);
	~DialogBox_HudPanel() override = default;

	void on_draw() override;
	bool on_click() override;
	bool on_item_drop() override;

	// HudPanel is not draggable and doesn't cancel text input
	bool is_draggable() const override { return false; }
	bool cancels_text_input_on_enable() const override { return false; }

private:
	/// <summary>Lays the bar out across the window's width at its bottom, in UI units; sets m_x, m_y and the size to the bar. Run each draw.</summary>
	/// <tags>layout, window width, hit test</tags>
	/// <remarks>HH-0126: only the background (and the EXP fill over its top trim) stretches; every control keeps the UI's uniform scale and moves with its end of the bar. The dialog manager hit-tests all of it (the next frame's input reads the rect this frame drew). At exactly 800x600 UI units (4:3, letterbox) every shift is 0 and the bar is 0,547 800x53.</remarks>
	void update_layout();

	float m_bar_left = 0.0f;    // the background's span (the window's width in UI units, fractional)
	float m_bar_width = 0.0f;
	float m_bar_bottom = 0.0f;
	int m_left_dx = 0;          // the left group's shift from its place on an 800-wide bar (0 at 4:3)
	int m_right_dx = 0;         // the right group's shift

	// Y offset for resolution - shifts all Y positions when running at higher resolutions
	// At 640x480: offset = 0, At 800x600: offset = 120; follows the bar's top (m_y)
	int hud_y_offset() const { return m_y + ICON_PANEL_HEIGHT() - 480; }

	// X offset for resolution - centers the HUD when running at wider resolutions
	// At 640x480: offset = 0, At 800x600: offset = 80 (centered)
	static int hud_x_offset() { return (LOGICAL_WIDTH() - 640) / 2; }

	// The bar's two groups sit flush to its ends (HH-0100); these shift the original (centred) positions and
	// must match LEFT_DX / RIGHT_DX in tools/panel_kit/build_hud_kit.py, which places the art in hud_kit.json.
	// Left: tubes, SP, hunger, message frame and their text. Right: crusade icon, combat button, menu buttons.
	static constexpr int left_group_dx = -78;
	static constexpr int right_group_dx = 77;
	// The SP bar and message frame (with their text) shift a further INFO_DX right, past the hunger tube (HH-0102)
	static constexpr int info_block_dx = left_group_dx + 8;

	static constexpr int MAX_HUNGER = 100;

	// The HP bar's top (base value for 640x480; the Poisoned label sits on it)
	static constexpr int BASE_HP_BAR_Y = 437;
	int HP_BAR_Y() const { return BASE_HP_BAR_Y + hud_y_offset(); }

	// HP/MP/SP number positions
	static constexpr int BASE_HP_NUM_X = 80;
	static constexpr int BASE_HP_NUM_Y = 441;
	static constexpr int BASE_MP_NUM_Y = 463;
	static constexpr int BASE_SP_NUM_X = 230;
	static constexpr int BASE_SP_NUM_Y = 435;

	// The left group's x offset (the gauges, the message frame and their text)
	int left_x_offset() const { return hud_x_offset() + m_left_dx; }
	int HP_NUM_X() const { return BASE_HP_NUM_X + left_x_offset() + left_group_dx; }
	int HP_NUM_Y() const { return BASE_HP_NUM_Y + hud_y_offset(); }
	int MP_NUM_Y() const { return BASE_MP_NUM_Y + hud_y_offset(); }
	int SP_NUM_X() const { return BASE_SP_NUM_X + left_x_offset() + info_block_dx; }
	int SP_NUM_Y() const { return BASE_SP_NUM_Y + hud_y_offset(); }

	// Map message text position
	static constexpr int BASE_MAP_MSG_X1 = 142;
	static constexpr int BASE_MAP_MSG_X2 = 325;
	static constexpr int BASE_MAP_MSG_Y = 456;
	int MAP_MSG_X1() const { return BASE_MAP_MSG_X1 + left_x_offset() + info_block_dx; }
	int MAP_MSG_X2() const { return BASE_MAP_MSG_X2 + left_x_offset() + info_block_dx; }
	int MAP_MSG_Y() const { return BASE_MAP_MSG_Y + hud_y_offset(); }

	// Button regions (Y is shared, right-side X needs offset)
	static constexpr int BASE_BTN_Y1 = 434;
	static constexpr int BASE_BTN_Y2 = 475;
	int BTN_Y1() const { return BASE_BTN_Y1 + hud_y_offset(); }
	int BTN_Y2() const { return BASE_BTN_Y2 + hud_y_offset(); }

	// Right-side buttons (need X offset for wider resolutions)
	static constexpr int BASE_BTN_CRUSADE_X1 = 324;
	static constexpr int BASE_BTN_CRUSADE_X2 = 357;
	static constexpr int BASE_BTN_COMBAT_X1 = 362;
	static constexpr int BASE_BTN_COMBAT_X2 = 404;
	int BTN_CRUSADE_X1() const { return BASE_BTN_CRUSADE_X1 + menu_x_offset(); }
	int BTN_CRUSADE_X2() const { return BASE_BTN_CRUSADE_X2 + menu_x_offset(); }
	int BTN_COMBAT_X1() const { return BASE_BTN_COMBAT_X1 + menu_x_offset(); }
	int BTN_COMBAT_X2() const { return BASE_BTN_COMBAT_X2 + menu_x_offset(); }
	// The right group's x offset: the crusade and combat buttons, and the TOGGLE_BUTTONS x ranges
	int menu_x_offset() const { return hud_x_offset() + right_group_dx + m_right_dx; }

	// toggle button info structure
	struct ToggleButtonInfo {
		int x1, x2;
		std::string_view tooltip;
		DialogBoxId::Type dialogId;
	};

	static const ToggleButtonInfo TOGGLE_BUTTONS[];
	static constexpr int TOGGLE_BUTTON_COUNT = 6;

	// Level up text position (class constants, not the global functions)
	static constexpr int LOCAL_LEVELUP_TEXT_X = 32;
	static constexpr int LOCAL_LEVELUP_TEXT_Y = 448;

	// Tester menu text position (above Level Up text)
	static constexpr int BASE_TESTER_TEXT_Y = 433;

	void draw_gauge_bars();
	void draw_icon_buttons();
	void draw_status_icons();
	void draw_super_attack_overlay();
	bool is_in_button(int x1, int x2) const;
	void toggle_dialog_with_sound(DialogBoxId::Type dialogId);
};
