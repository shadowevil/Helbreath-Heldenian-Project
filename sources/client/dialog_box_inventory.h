#pragma once
#include "dialog_box.h"

class CItem;

class DialogBox_Inventory : public IDialogBox
{
public:
	DialogBox_Inventory(CGame* game);
	~DialogBox_Inventory() override = default;

	void on_draw() override;
	bool on_click() override;
	bool on_double_click() override;
	PressResult on_press() override;
	bool on_item_drop() override;

	bool cancels_text_input_on_enable() const override { return false; }
private:
	static constexpr int ITEM_OFFSET_X = 32;
	static constexpr int ITEM_OFFSET_Y = 44;
	static constexpr int COUNT_OFFSET_X = 39;  // 29 + 10
	static constexpr int COUNT_OFFSET_Y = 51;  // 41 + 10

	static constexpr int BTN_UPGRADE_X1 = 23;
	static constexpr int BTN_UPGRADE_X2 = 76;
	static constexpr int BTN_MANUFACTURE_X1 = 140;
	static constexpr int BTN_MANUFACTURE_X2 = 212;
	static constexpr int BTN_Y1 = 172;
	static constexpr int BTN_Y2 = 184;

	/// <summary>Returns where an item's picture draws, relative to the dialog: its stored position, moved by as little as
	/// keeps the whole picture inside the bag's art. Drawing and hit-testing both use it; the stored position stays.</summary>
	/// <tags>inventory, item position, hit test, frame bounds</tags>
	hb::client::kit_point item_place(const CItem& item, const CItem& cfg) const;
	/// <summary>Draws one inventory item with its colour and state (selected, equipped, count).</summary>
	/// <tags>item, draw</tags>
	void draw_inventory_item(CItem* item, int itemIdx, int baseX, int baseY);
};
