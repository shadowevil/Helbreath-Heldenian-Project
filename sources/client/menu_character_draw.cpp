#include "menu_character_draw.h"
#include "config_manager.h"
#include "equipment_indices.h"
#include "floating_text_manager.h"
#include "game.h"
#include "render_helpers.h"
#include "sprite_id.h"

using namespace hb::client::sprite_id;

namespace hb::client
{
	/// <summary>Sprite indices and colours of the equipment layers of a character drawn in the menu.</summary>
	struct MenuCharEquipment {
		int body, undies, hair, bodyArmor, armArmor, pants, boots, weapon, shield, mantle, helm;
		int weaponColor, shieldColor, armorColor, mantleColor, armColor, pantsColor, bootsColor, helmColor;
		bool skirtDraw;
	};

	/// <summary>Fills the sprite indices of a male or female human for the menu: body, undies and hair index m_sprite by the old base ids, the equipment indexes m_equip_sprites through equip_sprite::index.</summary>
	/// <tags>menu, character, equipment, sprite index, skirt</tags>
	/// <remarks>Walking uses pose 3 and standing pose 2. The skirt flag is computed at broadcast time.</remarks>
	static void CalcHumanEquipment(const CEntityRenderState& state, bool female, MenuCharEquipment& eq)
	{
		const auto& appr = state.m_appearance;

		bool walking = appr.is_walking;
		int pose = walking ? 3 : 2;

		eq.body = 500 + (state.m_owner_type - 1) * 8 * 15 + (pose * 8);

		int UNDIES = female ? UndiesW : UndiesM;
		int HAIR   = female ? HairW  : HairM;
		eq.undies = UNDIES + appr.underwear_type * 15 + pose;
		eq.hair   = HAIR + appr.hair_style * 15 + pose;

		eq.bodyArmor = (!appr.hide_armor && appr.armor_item_id > 0)  ? equip_sprite::index(female, appr.armor_display_id, pose)   : -1;
		eq.armArmor  = (appr.arm_item_id > 0)    ? equip_sprite::index(female, appr.arm_display_id, pose)    : -1;
		eq.pants     = (appr.pants_item_id > 0)   ? equip_sprite::index(female, appr.pants_display_id, pose)  : -1;
		eq.boots     = (appr.boots_item_id > 0)   ? equip_sprite::index(female, appr.boots_display_id, pose)  : -1;
		eq.mantle    = (appr.mantle_item_id > 0)  ? equip_sprite::index(female, appr.mantle_display_id, pose) : -1;
		eq.helm      = (appr.helm_item_id > 0)    ? equip_sprite::index(female, appr.helm_display_id, pose)   : -1;
		eq.weapon    = (appr.weapon_item_id > 0)  ? equip_sprite::index(female, appr.weapon_display_id, pose) : -1;
		eq.shield    = (appr.shield_item_id > 0)  ? equip_sprite::index(female, appr.shield_display_id, pose) : -1;

		eq.skirtDraw = female && appr.is_skirt;
	}

	hb::shared::sprite::BoundRect draw_object_on_move_for_menu(CGame* game, int indexX, int indexY, int sX, int sY, bool trans, uint32_t time, bool draw_shadow)
	{
		if (game->m_entity_state.m_dir < 1 || game->m_entity_state.m_dir > 8) return {};

		MenuCharEquipment eq = {};
		eq.weaponColor = game->m_entity_state.m_appearance.weapon_color;
		eq.shieldColor = game->m_entity_state.m_appearance.shield_color;
		eq.armorColor  = game->m_entity_state.m_appearance.armor_color;
		eq.mantleColor = game->m_entity_state.m_appearance.mantle_color;
		eq.armColor    = game->m_entity_state.m_appearance.arm_color;
		eq.pantsColor  = game->m_entity_state.m_appearance.pants_color;
		eq.bootsColor  = game->m_entity_state.m_appearance.boots_color;
		eq.helmColor   = game->m_entity_state.m_appearance.helm_color;

		bool mob = false;
		switch (game->m_entity_state.m_owner_type) {
		case 1: case 2: case 3:  // Male
			CalcHumanEquipment(game->m_entity_state, false, eq);
			break;
		case 4: case 5: case 6:  // Female
			CalcHumanEquipment(game->m_entity_state, true, eq);
			break;
		default:  // Mob/NPC
			if (game->m_entity_state.m_owner_type < 10) return {};
			eq.body = Mob + (game->m_entity_state.m_owner_type - 10) * 8 * 7 + (1 * 8);
			eq.undies = eq.hair = eq.bodyArmor = eq.armArmor = -1;
			eq.boots = eq.pants = eq.weapon = eq.shield = eq.helm = eq.mantle = -1;
			mob = true;
			break;
		}
		int dirFrame = (game->m_entity_state.m_dir - 1) * 8 + game->m_entity_state.m_frame;
		int hairColor = game->m_entity_state.m_appearance.hair_color;

		auto drawCosmeticLayer = [&](int idx, int color) {
			if (idx == -1) return;
			if (color == 0)
				game->m_sprite[idx]->draw(sX, sY, dirFrame);
			else
				game->m_sprite[idx]->draw(sX, sY, dirFrame, hb::shared::sprite::DrawParams::tint(game->m_color_palette[color].r, game->m_color_palette[color].g, game->m_color_palette[color].b));
		};

		auto drawEquipLayer = [&](int idx, int color) {
			if (idx == -1) return;
			if (color == 0)
				game->m_equip_sprites[idx]->draw(sX, sY, dirFrame);
			else
				game->m_equip_sprites[idx]->draw(sX, sY, dirFrame, hb::shared::sprite::DrawParams::tint(game->m_color_palette[color].r, game->m_color_palette[color].g, game->m_color_palette[color].b));
		};

		auto drawWeapon = [&]() {
			if (eq.weapon == -1) return;
			if (eq.weaponColor == 0)
				game->m_equip_sprites[eq.weapon]->draw(sX, sY, dirFrame);
			else
				game->m_equip_sprites[eq.weapon]->draw(sX, sY, dirFrame, hb::shared::sprite::DrawParams::tint(game->m_color_palette[eq.weaponColor].r, game->m_color_palette[eq.weaponColor].g, game->m_color_palette[eq.weaponColor].b));
		};

		auto drawMantle = [&](int order) {
			if (eq.mantle != -1 && mantle_draw_order[game->m_entity_state.m_dir] == order)
				drawEquipLayer(eq.mantle, eq.mantleColor);
		};

		auto shouldSkipShadow = [&]() {
			switch (game->m_entity_state.m_owner_type) {
			case hb::shared::owner::Slime: case hb::shared::owner::EnergySphere: case hb::shared::owner::TigerWorm: case hb::shared::owner::Catapult: case hb::shared::owner::CannibalPlant: case hb::shared::owner::IceGolem: case hb::shared::owner::Abaddon: case hb::shared::owner::Gate:
				return true;
			default:
				return false;
			}
		};

		if (draw_shadow && !shouldSkipShadow() && config_manager::get().get_detail_level() != 0 && !mob)
			game->m_sprite[eq.body + (game->m_entity_state.m_dir - 1)]->draw(sX, sY, game->m_entity_state.m_frame, hb::shared::sprite::DrawParams::shadow());

		if (weapon_draw_order[game->m_entity_state.m_dir] == 1)
			drawWeapon();

		if (mob)
			game->m_sprite[eq.body + (game->m_entity_state.m_dir - 1)]->draw(sX, sY, game->m_entity_state.m_frame, hb::shared::sprite::DrawParams::alpha_blend(0.5f));
		else
			game->m_sprite[eq.body + (game->m_entity_state.m_dir - 1)]->draw(sX, sY, game->m_entity_state.m_frame);

		drawMantle(0);  // Mantle behind body
		drawCosmeticLayer(eq.undies, 0);  // Undies from m_sprite

		if (eq.hair != -1 && eq.helm == -1)
		{
			const auto& hc = game->m_color_palette[hairColor];
			game->m_sprite[eq.hair]->draw(sX, sY, dirFrame, hb::shared::sprite::DrawParams::tint(hc.r, hc.g, hc.b));
		}

		// A skirt draws over the boots, so the boots go first; otherwise they go after the pants
		if (eq.skirtDraw)
			drawEquipLayer(eq.boots, eq.bootsColor);

		drawEquipLayer(eq.pants, eq.pantsColor);
		drawEquipLayer(eq.armArmor, eq.armColor);

		if (!eq.skirtDraw)
			drawEquipLayer(eq.boots, eq.bootsColor);

		drawEquipLayer(eq.bodyArmor, eq.armorColor);
		drawEquipLayer(eq.helm, eq.helmColor);
		drawMantle(2);  // Mantle over armor
		drawEquipLayer(eq.shield, eq.shieldColor);
		drawMantle(1);  // Mantle in front

		if (weapon_draw_order[game->m_entity_state.m_dir] != 1)
			drawWeapon();

		if (game->m_entity_state.m_chat_index != 0)
		{
			if (game->get_floating_text().is_occupied(game->m_entity_state.m_chat_index))
				game->get_floating_text().draw_single(game->m_entity_state.m_chat_index, sX, sY, game->m_cur_time, game->m_Renderer);
			else
				game->m_map_data->clear_chat_msg(indexX, indexY);
		}

		game->m_entity_state.m_move_offset_x = 0;
		game->m_entity_state.m_move_offset_y = 0;
		return game->m_sprite[eq.body + (game->m_entity_state.m_dir - 1)]->GetBoundRect();
	}
} // namespace hb::client
