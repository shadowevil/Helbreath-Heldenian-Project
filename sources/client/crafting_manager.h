// crafting_manager.h: Handles client-side crafting/portion network messages.
// Extracted from network_messages_crafting.cpp (Phase B2).

#pragma once

#include <cstdint>

class CGame;

class crafting_manager
{
public:
	crafting_manager() = default;
	~crafting_manager() = default;

	void set_game(CGame* game) { m_game = game; }

	/// <summary>Crafting succeeded: deducts the contribution price, closes the notice dialog and plays the success
	/// sounds, with the voice set by the player's gender.</summary>
	/// <tags>contribution, notify</tags>
	void handle_crafting_success(char* data, uint32_t msg_size);

	/// <summary>Crafting failed: clears the price and reports the reason (1 no material, 2 not enough contribution,
	/// anything else a plain failure).</summary>
	/// <tags>contribution, notify</tags>
	void handle_crafting_fail(char* data, uint32_t msg_size);

	/// <summary>Manufacturing succeeded: opens the manufacture dialog's result page with the item's result value
	/// and built type, and plays the success sounds.</summary>
	/// <tags>manufacture, build item, notify</tags>
	void handle_build_item_success(char* data, uint32_t msg_size);

	/// <summary>Manufacturing failed: reopens the manufacture dialog on its failure page.</summary>
	/// <tags>manufacture, build item, notify</tags>
	void handle_build_item_fail(char* data, uint32_t msg_size);

	/// <summary>Reports a successful potion brew in the event list.</summary>
	/// <tags>alchemy, potion, notify</tags>
	void handle_portion_success(char* data, uint32_t msg_size);

	/// <summary>Reports a failed potion brew in the event list.</summary>
	/// <tags>alchemy, potion, notify</tags>
	void handle_portion_fail(char* data, uint32_t msg_size);

	/// <summary>Reports that the alchemy skill is too low for the potion.</summary>
	/// <tags>alchemy, potion, skill, notify</tags>
	void handle_low_portion_skill(char* data, uint32_t msg_size);

	/// <summary>Reports that the ingredients match no potion recipe.</summary>
	/// <tags>alchemy, potion, recipe, notify</tags>
	void handle_no_matching_portion(char* data, uint32_t msg_size);

private:
	CGame* m_game = nullptr;
};
