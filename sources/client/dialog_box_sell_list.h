#pragma once
#include "dialog_box.h"
#include "game_constants.h"
#include "item_slot_ref.h"

class DialogBox_SellList : public IDialogBox
{
public:
	DialogBox_SellList(CGame* game);
	~DialogBox_SellList() override = default;

	void on_update() override;
	void on_draw() override;
	bool on_click() override;
	bool on_item_drop() override;

	bool on_disable() override;

	struct SellEntry { int index = -1; int amount = 0; hb::client::item_slot_ref item; };

	void reset();
	bool add_item(int index, int amount);
	const SellEntry& get_entry(int i) const;

private:
	SellEntry m_items[game_limits::max_sell_list]{};

	/// <summary>Takes the entry off the list and unlocks its item; the entries after it move up.</summary>
	/// <tags>sell list, item lock</tags>
	void remove_entry(int i);
	/// <summary>Takes off every entry whose slot no longer holds the item that was listed.</summary>
	/// <tags>sell list, item slot</tags>
	void remove_lost_entries();

	void draw_item_list(short sX, short sY, short size_x, short mouse_x, short mouse_y, int& empty_count);
	void draw_empty_list_message(short sX, short sY, short size_x);
	void draw_buttons(short sX, short sY, short mouse_x, short mouse_y, bool has_items);
};
