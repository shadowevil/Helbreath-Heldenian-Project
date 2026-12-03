#pragma once

#include "common_types.h"
#include "portion.h"
#include "game.h"

#include <cstddef>

class CraftingManager
{
public:
	CraftingManager();
	~CraftingManager();

	void set_game(CGame* game) { m_game = game; }

	void init_arrays();
	void cleanup_arrays();

	/// <summary>Brews a potion: matches the up to six offered items against the potion recipes, rolls the alchemy skill, and consumes the ingredients on success.</summary>
	/// <tags>potion, alchemy, recipe, skill roll</tags>
	void req_create_portion_handler(int client_h, char* data, std::size_t msg_size);
	/// <summary>Crafts an item: matches the up to six offered items against the crafting recipes, rolls the recipe difficulty, and consumes the ingredients on success.</summary>
	/// <tags>recipe, purity, contribution, merien stone</tags>
	/// <remarks>Purity is averaged from the offered items (a Merien stone counts as 100, stacked items have none) and rerolled between 80 percent and 100 percent of that average. Without purity items it is random 20 to 100, and neck recipes need 10 contribution and carry no purity. A failed craft always uses up a Merien stone and risks the other equipment or material by the recipe's skill_limit percent. The client works out its new contribution itself; no message tells it.</remarks>
	void req_create_crafting_handler(int client_h, char* data, std::size_t msg_size);

	CPortion* m_portion_config_list[hb::server::config::MaxPortionTypes]{};
	CPortion* m_crafting_config_list[hb::server::config::MaxPortionTypes]{};

private:
	CGame* m_game = nullptr;
};
