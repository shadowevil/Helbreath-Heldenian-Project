#pragma once

#include "item/item_enums.h"
#include "net/net_constants.h"
#include <array>
#include <cstdint>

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

	/// <summary>Counts up whenever the slot is emptied or gets another item object; a count change of the same item does not.</summary>
	/// <tags>inventory, item slot, slot generation</tags>
	uint32_t slot_generation(int slot) const { return m_slot_generation[slot]; }
	/// <summary>Every write that empties the slot or puts another item object into it calls this.</summary>
	/// <tags>inventory, item slot, slot generation</tags>
	void slot_changed(int slot) { ++m_slot_generation[slot]; }

	void erase_item(int item_id);
	bool check_item_operation_enabled(int item_id);

	// Item lock (delegates to CItem::m_locked)
	void lock_item(int slot);
	bool try_lock_item(int slot);
	/// <summary>Unlocks the slot, unless a request about it still waits for the server's reply (release_reply ends that).</summary>
	/// <tags>inventory, item lock, dialog</tags>
	void unlock_item(int slot);
	/// <summary>Unlocks the slot unless an open dialog holds it or a request about it is unanswered.</summary>
	/// <tags>inventory, item lock</tags>
	void unlock_unless_held(int slot);
	/// <summary>Locks the slot until the server answers the request just sent about it. An empty slot and a dead player's, which the server does not answer, stay as they are.</summary>
	/// <tags>inventory, item lock, request</tags>
	void lock_for_reply(int slot);
	/// <summary>True while a request about the slot is unanswered.</summary>
	/// <tags>inventory, item lock, request</tags>
	bool is_awaiting_reply(int slot) const;
	/// <summary>The server answered about the slot: unlocks it unless an open dialog holds it.</summary>
	/// <tags>inventory, item lock, reply</tags>
	void release_reply(int slot);
	/// <summary>Releases every slot that waits for a reply; the server answers no request of a dead player.</summary>
	/// <tags>inventory, item lock, death</tags>
	void release_all_replies();
	bool is_locked(int slot) const;
	bool warn_if_locked(int slot);
	void unlock_all();
	/// <summary>Forgets the last session's pack order, worn items and unanswered requests.</summary>
	/// <tags>inventory, equipment, item lock, session</tags>
	void reset_session();

	void unequip_slot(int equip_pos);
	void equip_item(int item_id);

private:
	/// <summary>True when an open amount dialog, drop question, NPC menu, sell list, sell or repair confirm or trade (an accepted offer) is about the slot.</summary>
	/// <tags>inventory, item lock, dialog</tags>
	bool is_held_by_dialog(int slot) const;

	inventory_manager() = default;
	std::array<bool, hb::shared::limits::MaxItems> m_awaiting_reply{};
	std::array<uint32_t, hb::shared::limits::MaxItems> m_slot_generation{};
	CGame* m_game = nullptr;
};
