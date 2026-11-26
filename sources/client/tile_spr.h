// tile_spr.h: interface for the CTileSpr class.
//
//////////////////////////////////////////////////////////////////////

#pragma once


class CTileSpr
{
public:
	inline CTileSpr()
	{
		m_sTileSprite = 0;
		m_sTileSpriteFrame = 0;
		m_sObjectSprite = 0;
		m_sObjectSpriteFrame = 0;
		m_bIsMoveAllowed = true;
		m_bIsTeleport = false;
	}

	inline ~CTileSpr()
	{
	}

	short m_sTileSprite;
	short m_sTileSpriteFrame;
	short m_sObjectSprite;
	short m_sObjectSpriteFrame;
	bool  m_bIsMoveAllowed;
	bool  m_bIsTeleport;
};

namespace hb::client
{
	// Trees are the object sprites 100..199; each has its shadow 50 indices on, and detail level 0 draws one of
	// four stand-ins in its place (draw_objects, and the map's tile sprite pins)
	inline constexpr bool is_tree_sprite(int object) { return object >= 100 && object < 200; }
	inline constexpr int tree_shadow_sprite(int tree) { return tree + 50; }
	inline constexpr int tree_stand_in_sprite(int tree)
	{
		return tree < 111 ? 104 : tree < 123 ? 109 : tree < 132 ? 123 : 132;
	}
}
