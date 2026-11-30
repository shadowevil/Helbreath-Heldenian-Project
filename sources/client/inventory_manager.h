#pragma once

#include "item/item_enums.h"

class CGame;

class inventory_manager
{
public:
	static inventory_manager& get();

	void set_game(CGame* game);

	void set_item_order(int where, int item_id);

	int calc_total_weight();
	int get_total_item_count();
	int get_bank_item_count();

	/// <summary>Returns whether the player's pack holds an item whose config has the given sub type.</summary>
	/// <tags>inventory, item sub type, ammo</tags>
	bool has_item_with_sub_type(hb::shared::item::item_sub_type::item_sub_type sub_type);

	/// <summary>Returns whether the player holds something in hand that counts for combat: a left-hand or two-hand item, or a right-hand item that is not a wand.</summary>
	/// <tags>inventory, equipment, hand, combat</tags>
	bool is_item_on_hand();

	void erase_item(int item_id);
	bool check_item_operation_enabled(int item_id);

	// Item lock (delegates to CItem::m_locked)
	void lock_item(int slot);
	bool try_lock_item(int slot);
	void unlock_item(int slot);
	bool is_locked(int slot) const;
	bool warn_if_locked(int slot);
	void unlock_all();

	void unequip_slot(int equip_pos);
	void equip_item(int item_id);

private:
	inventory_manager() = default;
	CGame* m_game = nullptr;
};
