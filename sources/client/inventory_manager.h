#pragma once

#include "item/item_enums.h"
#include "net/net_constants.h"
#include <array>
#include <cstdint>
#include <vector>

class CGame;
class CItem;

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

	/// <summary>Empties the worn position that names the item and takes back its angelic bonus; a position another item has taken since stays, and so does its bonus.</summary>
	/// <tags>inventory, equipment, item slot, angelic pendant</tags>
	void clear_worn_position(int item_id);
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
	/// <summary>Puts the item on; a weapon asked for during a swing waits for the swing's end (d-134).</summary>
	/// <tags>inventory, equipment, weapon swap, swing</tags>
	void equip_item(int item_id);
	/// <summary>Takes a worn item off; a weapon taken off during a swing waits for the swing's end (d-134). The server's reply brings the message and the sound.</summary>
	/// <tags>inventory, equipment, weapon swap, swing</tags>
	/// <returns>False when the item is not worn or has no config.</returns>
	bool take_off_item(int item_id);
	/// <summary>Per frame, before the next command starts: once no swing runs, does the swaps that waited, each checked again as if asked for now.</summary>
	/// <tags>inventory, weapon swap, swing</tags>
	void send_waiting_swaps();
	/// <summary>Forgets the swaps that wait: death, a new map, a new session.</summary>
	/// <tags>inventory, weapon swap, death, map change, session</tags>
	void drop_waiting_swaps() { m_waiting_swaps.clear(); }

private:
	struct waiting_swap
	{
		int slot = 0;
		uint32_t generation = 0; // slot_generation when it was asked for: another item there now is not the one asked for
		hb::shared::item::EquipPos equip_pos = hb::shared::item::EquipPos::None;
		bool puts_on = false;
	};

	/// <summary>Forgets the waiting swaps that putting this position on replaces: those of a hand it needs.</summary>
	void forget_replaced_swaps(hb::shared::item::EquipPos equip_pos);
	/// <summary>True when a swap of this position, asked for now, has to wait.</summary>
	[[nodiscard]] bool must_wait_for_swing(hb::shared::item::EquipPos equip_pos) const;
	/// <summary>Returns the item worn in the position, nullptr for none.</summary>
	[[nodiscard]] const CItem* worn_item(hb::shared::item::EquipPos equip_pos) const;
	/// <summary>Returns the worn weapon, one-handed or two-handed, nullptr for none.</summary>
	[[nodiscard]] const CItem* worn_weapon() const;
	/// <summary>Tells the action controller when the change just sent has changed the weapon or the strength (d-135): nothing else changes a swing.</summary>
	void note_swing_change(const CItem* weapon_before, int angelic_str_before);
	/// <summary>False, with the message, when a worn item may not be taken off now: a skill is in use or the item is locked.</summary>
	bool check_take_off_enabled(int item_id);
	/// <summary>The attack delay of the worn weapon by the server's own formula; 0 with bare hands.</summary>
	[[nodiscard]] int worn_weapon_delay() const;

	/// <summary>True when an open amount dialog, drop question, NPC menu, sell list, sell or repair confirm or trade (an accepted offer) is about the slot.</summary>
	/// <tags>inventory, item lock, dialog</tags>
	bool is_held_by_dialog(int slot) const;

	inventory_manager() = default;
	std::array<bool, hb::shared::limits::MaxItems> m_awaiting_reply{};
	std::array<uint32_t, hb::shared::limits::MaxItems> m_slot_generation{};
	std::vector<waiting_swap> m_waiting_swaps; // in the order asked for, at most one per hand position
	CGame* m_game = nullptr;
};
