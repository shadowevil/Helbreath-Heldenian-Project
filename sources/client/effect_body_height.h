#pragma once

#include "game_constants.h"
#include <iterator>

namespace entity_visual
{
	/// <summary>The body height of an owner type, or 0 for a type the height table has no row for.</summary>
	/// <tags>effect offset, aura, attacker height</tags>
	inline int body_height(int owner_type)
	{
		if (owner_type < 0 || owner_type >= static_cast<int>(std::size(attacker_height))) return 0;
		return attacker_height[owner_type];
	}
}
