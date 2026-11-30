// menu_character_draw.h: Drawing of the character shown in the character and login menus

#pragma once

#include "sprite_types.h"

#include <cstdint>

class CGame;

namespace hb::client
{
	/// <summary>Draws the menu's character or mob at (sX, sY): shadow, then body, cosmetics and equipment layers in draw order, then its chat bubble; returns the body sprite's bound rect.</summary>
	/// <tags>menu, character, equipment layers, draw order, mantle, weapon</tags>
	/// <remarks>Equipment draws from m_equip_sprites, cosmetics from m_sprite. The weapon draws first or last by weapon_draw_order, and the mantle in one of three places by mantle_draw_order (behind the body, over the armor, or in front).</remarks>
	hb::shared::sprite::BoundRect draw_object_on_move_for_menu(CGame* game, int indexX, int indexY, int sX, int sY, bool trans, uint32_t time, bool draw_shadow = false);
}
