#pragma once

#include <array>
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

	bool load_recipes();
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

	/// <summary>Reads recipes from the contents/bitemcfg.txt text, one per line. Blank lines and // comments are skipped; any other line must be a whole recipe. Returns true when at least one recipe was read.</summary>
	/// <tags>manufacture, recipe, bitemcfg</tags>
	bool parse_recipe_file(const std::string& buffer);

	CGame* m_game = nullptr;
	std::array<std::unique_ptr<build_item>, hb::shared::limits::MaxBuildItems> m_recipes;
	std::array<std::unique_ptr<build_item>, hb::shared::limits::MaxBuildItems> m_display_recipes;
};
