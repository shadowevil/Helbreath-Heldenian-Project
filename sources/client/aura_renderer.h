#pragma once

#include <cstdint>
#include "appearance.h"

class CGame;

namespace hb::client
{
	/// <summary>Draws the buff auras around a player, such as defense shield and protection from magic or arrow.</summary>
	/// <tags>aura, defense shield, magic protection, protection from arrow</tags>
	void check_active_aura(CGame* game, short sX, short sY, uint32_t time, short owner_type);

	/// <summary>Draws the poison aura around a player.</summary>
	/// <tags>aura, poison</tags>
	void check_active_aura2(CGame* game, short sX, short sY, uint32_t time, short owner_type);

	/// <summary>Returns the hero set the character wears: 0 none, 1 warrior, 2 mage.</summary>
	/// <tags>hero set, hero armor, warrior, mage</tags>
	int has_hero_set(CGame* game, const hb::shared::entity::PlayerAppearance& appr, short OwnerType);
}
