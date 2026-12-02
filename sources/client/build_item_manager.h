#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include "net_constants.h"

class build_item;
class CGame;

class build_item_manager
{
public:
	static build_item_manager& get();
	void set_game(CGame* game);

	/// <summary>Drops every recipe and the display list (a new login's Recipes set replaces them). The recipes come from the server's Recipes config set (cache_process_recipe_config).</summary>
	/// <tags>manufacture, recipe, config cache, login</tags>
	void clear_recipes();

	/// <summary>Reads one Recipes config page into the recipes, each at its build id; a page with index 0 starts the set over. Returns whether the page was well formed.</summary>
	/// <tags>manufacture, recipe, config cache, protocol</tags>
	bool apply_recipe_page(const char* data, uint32_t msg_size);
	/// <summary>Rebuilds the display list from the recipes the manufacture skill allows, flagging each ingredient slot the inventory covers and enabling a recipe when all six are covered. Ingredients match by item id, as the server's build handler does.</summary>
	/// <tags>manufacture, recipe, ingredients</tags>
	bool update_available_recipes();
	/// <summary>True when the items placed in the Manufacture dialog's six slots are exactly the selected recipe's ingredients: each of the right item id and count, each placed item used once, nothing extra placed.</summary>
	/// <tags>manufacture, recipe, ingredients</tags>
	bool validate_current_recipe();

	/// <summary>Drops the last session's display list; the recipes stay.</summary>
	/// <tags>manufacture, recipe, session</tags>
	void reset_session();

	auto& get_display_list() { return m_display_recipes; }

private:
	build_item_manager();
	~build_item_manager();

	CGame* m_game = nullptr;
	std::array<std::unique_ptr<build_item>, hb::shared::limits::MaxBuildItems> m_recipes;   // by build id
	std::array<std::unique_ptr<build_item>, hb::shared::limits::MaxBuildItems> m_display_recipes;
};

namespace hb::client
{
	/// <summary>Reads one Recipes config page into the manufacture recipes and caches it locally; returns whether the page was well formed.</summary>
	/// <tags>manufacture, recipe, config cache, protocol</tags>
	bool cache_process_recipe_config(CGame* game, char* data, uint32_t msg_size);
}
