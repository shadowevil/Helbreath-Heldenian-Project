#pragma once

#include "inventory_manager.h"
#include "player.h"
#include "item/item.h"
#include "net/net_constants.h"
#include <cstdint>

namespace hb::client
{
	/// <summary>The inventory slot a dialog is about, with the slot's generation when the dialog took it.</summary>
	/// <tags>inventory, item slot, slot generation, dialog</tags>
	/// <remarks>The item's address is not compared: a new item can get the address of the one it replaces.</remarks>
	struct item_slot_ref
	{
		int slot = -1;
		uint32_t generation = 0;

		static bool in_range(int slot) { return slot >= 0 && slot < hb::shared::limits::MaxItems; }

		/// <summary>Takes the slot and the item in it. False, holding nothing, when the slot is empty or no slot.</summary>
		bool take(const CPlayer& player, int new_slot)
		{
			clear();
			if (!in_range(new_slot) || player.m_item_list[new_slot] == nullptr) return false;
			slot = new_slot;
			generation = inventory_manager::get().slot_generation(new_slot);
			return true;
		}

		void clear() { slot = -1; }

		/// <summary>True while the slot still holds that same item, not emptied and not refilled.</summary>
		bool holds(const CPlayer& player) const
		{
			return in_range(slot) && player.m_item_list[slot] != nullptr && inventory_manager::get().slot_generation(slot) == generation;
		}
	};
}
