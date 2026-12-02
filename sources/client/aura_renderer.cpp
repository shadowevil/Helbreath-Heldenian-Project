#include "aura_renderer.h"
#include "game.h"
#include "effect_body_height.h"
#include "effect_sprites.h"
#include "game_constants.h"

#include <cstdint>

namespace hb::client
{
	/// <summary>Draws the status auras of the entity being drawn (shields, protections, illusion, slates, hero flag) at the start of character drawing.</summary>
	/// <tags>aura, status effects, character drawing, slate, hero flag</tags>
	void check_active_aura(CGame* game, short sX, short sY, uint32_t time, short owner_type)
	{
		if (game->m_entity_state.m_status.defense_shield)
			game->m_effect_sprites[effect_sprite::aura_defense_shield]->draw(sX + 75, sY + 107, game->m_entity_state.m_effect_frame % 17, hb::shared::sprite::DrawParams::alpha_blend(0.5f));

		if (game->m_entity_state.m_status.magic_protection)
			game->m_effect_sprites[effect_sprite::aura_magic_protection]->draw(sX + 101, sY + 135, game->m_entity_state.m_effect_frame % 15, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		if (game->m_entity_state.m_status.protection_from_arrow)
			game->m_effect_sprites[effect_sprite::aura_protection_from_arrow]->draw(sX, sY + 35, game->m_entity_state.m_effect_frame % 30, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		if (game->m_entity_state.m_status.illusion)
			game->m_effect_sprites[effect_sprite::aura_illusion]->draw(sX + 125, sY + 130 - entity_visual::body_height(owner_type), game->m_entity_state.m_effect_frame % 24, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		if ((game->m_entity_state.m_status.illusion_movement) != 0)
			game->m_effect_sprites[effect_sprite::aura_illusion_movement]->draw(sX + 90, sY + 90 - entity_visual::body_height(owner_type), game->m_entity_state.m_effect_frame % 24, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		// Slate red (HP)
		if (game->m_entity_state.m_status.slate_invincible)
			game->m_effect_sprites[effect_sprite::aura_slate_health]->draw(sX + 90, sY + 120, game->m_entity_state.m_effect_frame % 15, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		// Slate Blue (Mana)
		if (game->m_entity_state.m_status.slate_mana)
			game->m_effect_sprites[effect_sprite::aura_slate_mana]->draw(sX + 1, sY + 26, game->m_entity_state.m_effect_frame % 15, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		// Slate Green (XP)
		if (game->m_entity_state.m_status.slate_exp)
			game->m_effect_sprites[effect_sprite::aura_slate_experience]->draw(sX, sY + 32, game->m_entity_state.m_effect_frame % 23, hb::shared::sprite::DrawParams::alpha_blend(0.7f));

		// Hero Flag (Heldenian)
		if (game->m_entity_state.m_status.hero)
			game->m_effect_sprites[effect_sprite::aura_hero_flag]->draw(sX + 53, sY + 54, game->m_entity_state.m_effect_frame % 29, hb::shared::sprite::DrawParams::alpha_blend(0.7f));
	}

	/// <summary>Draws the poison aura of the entity being drawn.</summary>
	/// <tags>aura, poison, status effects</tags>
	void check_active_aura2(CGame* game, short sX, short sY, uint32_t time, short owner_type)
	{
		if (game->m_entity_state.m_status.poisoned)
			game->m_effect_sprites[effect_sprite::aura_poison]->draw(sX + 115, sY + 120 - entity_visual::body_height(owner_type), game->m_entity_state.m_effect_frame % 21, hb::shared::sprite::DrawParams::alpha_blend(0.7f));
	}

	/// <summary>Returns the hero set the character wears: 1 warrior, 2 mage, 0 none. Matched by item id as the 3.82 server's
	/// _cCheckHeroItemEquipped does, since the warrior and mage sets share the hauberk and leggings (one set id per item
	/// cannot tell them apart).</summary>
	/// <tags>hero set, armor, heldenian, warrior, mage</tags>
	/// <remarks>Each of the four variants (Aresden and Elvine, male and female) is a full set of one variant index: warrior
	/// helm 403+i and armor 411+i, or mage cap 407+i and robe 415+i, both with hauberk 419+i and leggings 423+i.</remarks>
	int has_hero_set(CGame* game, const hb::shared::entity::PlayerAppearance& appr, short OwnerType)
	{
		constexpr int16_t warrior_helm = 403;
		constexpr int16_t mage_cap = 407;
		constexpr int16_t warrior_armor = 411;
		constexpr int16_t mage_robe = 415;
		constexpr int16_t hauberk = 419;
		constexpr int16_t leggings = 423;
		constexpr int16_t variants = 4;

		const int16_t variant = appr.arm_item_id - hauberk;
		if (variant < 0 || variant >= variants || appr.pants_item_id != leggings + variant)
			return 0;
		if (appr.helm_item_id == warrior_helm + variant && appr.armor_item_id == warrior_armor + variant)
			return 1;
		if (appr.helm_item_id == mage_cap + variant && appr.armor_item_id == mage_robe + variant)
			return 2;
		return 0;
	}
}
