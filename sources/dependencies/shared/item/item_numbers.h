#pragma once

#include <cstdint>

namespace hb::shared::item
{
	/// <summary>The highest +N any item can be made with; an item's own limit is its config's plus_max.</summary>
	constexpr int max_made_plus = 3;

	/// <summary>What an item made with one +N has instead of its config's numbers (the items table's plusN columns, d-117).</summary>
	/// <tags>item config, made with</tags>
	struct plus_numbers
	{
		short level = 0;
		uint16_t durability = 0;
		uint32_t price = 0;
		uint16_t weight = 0;
	};

	/// <summary>The numbers of one item, the +N it was made with counted in. damage is added to both damage bonuses.</summary>
	/// <tags>item, made with, level, price, weight, durability, damage</tags>
	struct item_numbers
	{
		short level = 0;
		uint16_t durability = 0;
		uint32_t price = 0;
		uint16_t weight = 0;
		int damage = 0;
	};
}
