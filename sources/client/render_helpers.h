#pragma once

#include "equipment_indices.h"

class CGame;
class Screen_OnGame;
class CEntityRenderState;
namespace hb::shared::sprite { class SpriteCollection; }

// Drawing order arrays — indexed by direction (1-8), element [0] unused.
// weapon_draw_order: 1 = draw weapon BEFORE body, 0 = draw weapon AFTER body
// mantle_draw_order: 0 = behind body, 1 = in front, 2 = over armor
// mantle_draw_order_running: same semantics but for running animation
inline constexpr char weapon_draw_order[]          = { 0, 1, 0, 0, 0, 0, 0, 1, 1 };
inline constexpr char mantle_draw_order[]           = { 0, 1, 1, 1, 0, 0, 0, 2, 2 };
inline constexpr char mantle_draw_order_running[]   = { 0, 1, 1, 1, 1, 1, 1, 1, 1 };

namespace RenderHelpers
{
	/// <summary>Draws a single equipment layer (undies, armor, pants, boots, arm, helm, mantle) with an optional color tint; does nothing if spriteIndex == -1.</summary>
	/// <tags>equipment, layer, paperdoll</tags>
	/// <param name="sprites">The collection to draw from: m_sprite for cosmetics, m_equip_sprites for equipment.</param>
	/// <param name="frame">Usually (dir-1)*equipFrameMul + animFrame.</param>
	void draw_equip_layer(CGame& game, hb::shared::sprite::SpriteCollection& sprites, int spriteIndex, int sX, int sY, int frame,
	                    bool inv, int colorIndex, bool average_when_invisible = false);

	/// <summary>Draws the weapon sprite with color tint and the dk_glare overlay.</summary>
	/// <tags>weapon, glare, equipment</tags>
	/// <param name="sprites">The collection holding the weapon sprite (m_equip_sprites).</param>
	/// <param name="weaponFrame">(dir-1)*equipFrameMul + animFrame; the direction is in the frame, not the index.</param>
	void draw_weapon(CGame& game, hb::shared::sprite::SpriteCollection& sprites,
	                const EquipmentIndices& eq, int sX, int sY,
	                int weaponFrame, bool inv);

	/// <summary>Draws the shield sprite with color tint and glare overlay.</summary>
	/// <tags>shield, glare, equipment</tags>
	/// <param name="sprites">The collection holding the shield sprite (m_equip_sprites).</param>
	/// <param name="frame">(dir-1)*equipFrameMul + animFrame.</param>
	void draw_shield(CGame& game, hb::shared::sprite::SpriteCollection& sprites,
	                const EquipmentIndices& eq, int sX, int sY,
	                int frame, bool inv);

	/// <summary>Draws the body shadow; does nothing for shadow-exempt mob types or when detail level is 0.</summary>
	/// <tags>shadow, detail level</tags>
	void draw_shadow(CGame& game, int body_dir_index, int sX, int sY, int frame,
	                bool inv, short owner_type);

	/// <summary>Draws the body sprite with frozen tint, invisibility alpha, or Abaddon handling; also captures the body bounding rect into game.m_body_rect.</summary>
	/// <tags>body, frozen, invisible, abaddon</tags>
	/// <param name="admin_invis">True renders with red-tinted 50% alpha (admin invisible to higher-level GMs).</param>
	void draw_body(CGame& game, int body_dir_index, int sX, int sY, int frame,
	              bool inv, short owner_type, bool frozen, bool admin_invis = false);

	/// <summary>Draws the full player equipment stack in z-order: shadow, then weapon, body, equipment and shield in the order weapon_draw_order gives for the direction.</summary>
	/// <tags>player, equipment, z-order, paperdoll</tags>
	/// <param name="mantleOrder">mantle_draw_order or mantle_draw_order_running.</param>
	/// <param name="equipFrameMul">Frame multiplier for equipment layers: 8 by default, OnMagic uses 16, OnGetItem/OnDamage use 4.</param>
	void draw_player_layers(CGame& game, const EquipmentIndices& eq,
	                      const CEntityRenderState& state, int sX, int sY,
	                      bool inv, const char* mantleOrder, int equipFrameMul = 8,
	                      bool admin_invis = false);

	/// <summary>Draws the full NPC body: shadow and body sprite with the player's frozen logic, no equipment.</summary>
	/// <tags>npc, body, shadow</tags>
	void draw_npc_layers(CGame& game, const EquipmentIndices& eq,
	                   const CEntityRenderState& state, int sX, int sY,
	                   bool inv);

	/// <summary>Checks the invisibility state of an entity.</summary>
	/// <tags>invisible, admin, transparency</tags>
	/// <returns>True if the entity should NOT be drawn at all.</returns>
	/// <remarks>Sets inv when it is drawn with transparency (friendly invisible, always-invisible); sets admin_invis when it is admin invisible (red-tinted transparency).</remarks>
	bool check_invisibility(CGame& game, const CEntityRenderState& state, bool& inv, bool& admin_invis);

	/// <summary>Applies the single-direction monster overrides: Air Elemental always dir 1, Gate dir 3 or 5.</summary>
	/// <tags>direction, air elemental, gate</tags>
	void apply_direction_override(CEntityRenderState& state);

	void draw_name(Screen_OnGame& screen, const CEntityRenderState& state, int sX, int sY);

	/// <summary>Updates the chat message position, or clears an expired chat.</summary>
	/// <tags>chat, bubble, expire</tags>
	/// <param name="indexX">Needed to clear the chat message when it expires.</param>
	void update_chat(CGame& game, const CEntityRenderState& state,
	                int sX, int sY, int indexX, int indexY);

	/// <summary>Draws the NPC ground light effect (shopkeepers, guards and the like).</summary>
	/// <tags>npc, light, shopkeeper</tags>
	void draw_npc_light(CGame& game, short owner_type, int sX, int sY);

	/// <summary>Draws the special ability effect auras (attack and protect effects).</summary>
	/// <tags>aura, attack, protect, effect</tags>
	void draw_effect_auras(CGame& game, const CEntityRenderState& state, int sX, int sY);

	void draw_berserk_glow(CGame& game, const EquipmentIndices& eq, const CEntityRenderState& state,
	                     int sX, int sY);

	void draw_abaddon_effects(CGame& game, const CEntityRenderState& state, int sX, int sY);

	void draw_gm_effect(CGame& game, const CEntityRenderState& state, int sX, int sY);

	/// <summary>Returns how far after a GM tag drawn by draw_gm_name_tag the name starts: the tag's width and a gap (0 when
	/// the tag sprite is missing).</summary>
	/// <tags>game master, gm tag, chat, online list</tags>
	int gm_name_tag_advance(CGame& game);

	/// <summary>Draws the GM tag (the effect sprite status_game_master, the one draw_gm_effect shows over a GM) before a name
	/// on a text line whose top is y, and returns gm_name_tag_advance: the x offset the name starts at. The one tag drawer for
	/// the /online list, the top-left chat feed and the chat history.</summary>
	/// <tags>game master, gm tag, chat, online list, event list</tags>
	int draw_gm_name_tag(CGame& game, int x, int y);

	/// <summary>Draws the AFK indicator sprite above the local player's head.</summary>
	/// <tags>afk, indicator</tags>
	void draw_afk_effect(CGame& game, const CEntityRenderState& state, int sX, int sY, uint32_t time);
}
