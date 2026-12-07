#pragma once
#include "dialog_box.h"
#include "sprite_types.h"

#include <optional>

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

	/// <summary>Spectating, opening the bag shows the watched player's real layout again, undoing the GM's local moves.</summary>
	bool on_enable(int type, int64_t v1, int v2, std::string_view string) override;

	bool cancels_text_input_on_enable() const override { return false; }

	/// <summary>Returns where a picture with the frame rect draws for a stored position, relative to the dialog: moved by
	/// as little as keeps the whole picture inside the bag's art.</summary>
	/// <tags>inventory, item position, frame bounds</tags>
	static hb::client::kit_point shown_place(int stored_x, int stored_y, const hb::shared::sprite::SpriteRect& picture);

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

	/// <summary>Returns an item's shown_place. Drawing and hit-testing both use it; the stored position stays.</summary>
	/// <tags>inventory, item position, hit test, frame bounds</tags>
	hb::client::kit_point item_place(const CItem& item, const CItem& cfg) const;
	/// <summary>The box an item without a config takes in the bag, its "Item" and id text at its stored place: what is drawn and what a press hits.</summary>
	/// <tags>inventory, missing item, hit test</tags>
	hb::client::kit_rect unknown_item_box(const CItem& item) const;
	/// <summary>Returns an item's place in the bag when the mouse is on its picture, or on its box when it has no config; nothing otherwise.</summary>
	/// <tags>inventory, missing item, hit test</tags>
	std::optional<hb::client::kit_point> pressed_place(const CItem& item, const CItem* cfg, short mouse_x, short mouse_y) const;
	/// <summary>Draws one inventory item with its colour and state (selected, equipped, count).</summary>
	/// <tags>item, draw</tags>
	void draw_inventory_item(CItem* item, int itemIdx, int baseX, int baseY);
};
