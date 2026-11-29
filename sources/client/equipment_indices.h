#pragma once

#include <cstdint>

class CEntityRenderState;

/// <summary>Computes every equipment sprite index of one drawn entity in one place, instead of repeating the blocks in each DrawObject_On* function.</summary>
/// <tags>appearance, paper doll, sprite layers</tags>
struct EquipmentIndices
{
	// Sprite indices (-1 = not drawn)
	int m_body_index;
	int m_undies_index;
	int m_hair_index;
	int m_body_armor_index;
	int m_arm_armor_index;
	int m_pants_index;
	int m_boots_index;
	int m_weapon_index;
	int m_shield_index;
	int m_mantle_index;
	int m_helm_index;

	// Equipment colors (0 = no tint, >0 = palette index)
	int m_weapon_color;
	int m_shield_color;
	int m_armor_color;
	int m_mantle_color;
	int m_arm_color;
	int m_pants_color;
	int m_boots_color;
	int m_helm_color;

	// Weapon item ID (for item config lookups — dk_glare, two-hand detection, etc.)
	int16_t m_weapon_item_id;

	int m_weapon_glare;
	int m_shield_glare;

	// Female skirt flag (pants type 1 on female character)
	int m_skirt_draw;

	/// <summary>Calculates all equipment indices for a player character.</summary>
	/// <tags>appearance, animation pose, hide armor</tags>
	/// <param name="bodyPose">Animation pose 0-11 for the body, cosmetic and equipment layers.</param>
	/// <param name="drawWeapon">False sets the weapon (or shield) index to -1, for example while casting magic.</param>
	/// <remarks>Body: 500 + (ownerType-1)*8*15 + bodyPose*8, from m_sprite. Undies and hair: old base + type*15 + bodyPose, from m_sprite. Equipment: equip_sprite::index(female, display_id, bodyPose), from m_equip_sprites.</remarks>
	static EquipmentIndices CalcPlayer(const CEntityRenderState& state, int bodyPose, bool drawWeapon = true, bool drawShield = true);

	/// <summary>Calculates the body index for an NPC or mob; every equipment index is set to -1.</summary>
	/// <tags>npc, mob, animation pose</tags>
	/// <param name="npcPose">Animation pose for the mob sprite.</param>
	/// <remarks>Body: DEF_SPRID_MOB + (ownerType-10)*8*7 + npcPose*8. If HasNpcSpecialState() the caller overrides the body index and frame afterwards.</remarks>
	static EquipmentIndices CalcNpc(const CEntityRenderState& state, int npcPose);

	/// <summary>Fills the colour and glare fields from the entity's appearance; at detail level 0 every colour is 0 (no tint).</summary>
	/// <tags>equipment tint, glare, detail level</tags>
	/// <remarks>The glare fields are swapped in the original code.</remarks>
	void calc_colors(const CEntityRenderState& state);
};
