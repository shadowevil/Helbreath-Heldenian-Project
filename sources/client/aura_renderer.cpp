#include "aura_renderer.h"
#include "game.h"
#include "client_items.h"
#include "effect_body_height.h"
#include "game_constants.h"

#include <cstdint>

namespace hb::client
{
	/// <summary>Draws the status auras of the entity being drawn (shields, protections, illusion, slates, hero flag) at the start of character drawing.</summary>
	/// <tags>aura, status effects, character drawing, slate, hero flag</tags>
	void check_active_aura(CGame* game, short sX, short sY, uint32_t time, short owner_type)
	{
		if (game->m_entity_state.m_status.defense_shield)
			game->m_effect_sprites[80]->draw(sX + 75, sY + 107, game->m_entity_state.m_effect_frame % 17, hb::shared::sprite::DrawParams::alpha_blend(0.5f));

		if (game->m_entity_state.m_status.magic_protection)
			game->m_effect_sprites[79]->draw(sX + 101, sY + 135, game->m_entity_state.m_effect_frame % 15, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		if (game->m_entity_state.m_status.protection_from_arrow)
			game->m_effect_sprites[72]->draw(sX, sY + 35, game->m_entity_state.m_effect_frame % 30, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		if (game->m_entity_state.m_status.illusion)
			game->m_effect_sprites[73]->draw(sX + 125, sY + 130 - entity_visual::body_height(owner_type), game->m_entity_state.m_effect_frame % 24, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		if ((game->m_entity_state.m_status.illusion_movement) != 0)
			game->m_effect_sprites[151]->draw(sX + 90, sY + 90 - entity_visual::body_height(owner_type), game->m_entity_state.m_effect_frame % 24, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		// Slate red (HP)
		if (game->m_entity_state.m_status.slate_invincible)
			game->m_effect_sprites[149]->draw(sX + 90, sY + 120, game->m_entity_state.m_effect_frame % 15, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		// Slate Blue (Mana)
		if (game->m_entity_state.m_status.slate_mana)
			game->m_effect_sprites[150]->draw(sX + 1, sY + 26, game->m_entity_state.m_effect_frame % 15, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		// Slate Green (XP)
		if (game->m_entity_state.m_status.slate_exp)
			game->m_effect_sprites[148]->draw(sX, sY + 32, game->m_entity_state.m_effect_frame % 23, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		// Hero Flag (Heldenian)
		if (game->m_entity_state.m_status.hero)
			game->m_effect_sprites[87]->draw(sX + 53, sY + 54, game->m_entity_state.m_effect_frame % 29, hb::shared::sprite::DrawParams::alpha_blend(0.7f));
	}

	/// <summary>Draws the poison aura of the entity being drawn.</summary>
	/// <tags>aura, poison, status effects</tags>
	void check_active_aura2(CGame* game, short sX, short sY, uint32_t time, short owner_type)
	{
		if (game->m_entity_state.m_status.poisoned)
			game->m_effect_sprites[81]->draw(sX + 115, sY + 120 - entity_visual::body_height(owner_type), game->m_entity_state.m_effect_frame % 21, hb::shared::sprite::DrawParams::alpha_blend(0.7f));
	}

	/// <summary>Returns the hero set the character wears, or 0 when the armor, leggings, helm and arm pieces do not all share one non-zero set id.</summary>
	/// <tags>hero set, armor, set id, heldenian</tags>
	/// <returns>The shared set id, which encodes the set type: 1 warrior, 2 mage.</returns>
	int has_hero_set(CGame* game, const hb::shared::entity::PlayerAppearance& appr, short OwnerType)
	{
		auto get_set = [game](int16_t item_id) -> int16_t {
			if (item_id <= 0) return 0;
			CItem* cfg = hb::client::get_item_config(game, item_id);
			return cfg ? cfg->m_set_id : 0;
		};

		int16_t armor_set = get_set(appr.armor_item_id);
		if (armor_set == 0) return 0;
		int16_t leg_set = get_set(appr.pants_item_id);
		int16_t hat_set = get_set(appr.helm_item_id);
		int16_t berk_set = get_set(appr.arm_item_id);

		if (armor_set == leg_set && armor_set == hat_set && armor_set == berk_set)
			return armor_set;
		return 0;
	}
}
