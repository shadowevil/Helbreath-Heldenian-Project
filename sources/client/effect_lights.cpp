// effect_lights.cpp: draw_effect_lights implementation

#include "effect_manager.h"
#include "game.h"
#include "sprite.h"
#include "effect.h"
#include "effect_sprites.h"
#include "global_def.h"

namespace hb::client::effect_lights
{
	/// <summary>An effect whose light is being drawn, with where the sprites and the camera are.</summary>
	/// <tags>visual effects, lighting</tags>
	struct effect_light
	{
		const CEffect& effect;
		CGame* game;
		hb::shared::sprite::SpriteCollection& sprites;
	};

	/// <summary>The ground light of an explosion: full until frame fade_frame, then dimmed by the frames past dark_frame.</summary>
	static void draw_explosion_light(const effect_light& l, int dark_frame, int fade_frame)
	{
		int dX, dY, dvalue;
		if (l.effect.m_frame >= 0)
		{
			dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
			dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
			dvalue = (l.effect.m_frame - dark_frame) * (-1);
			if (l.effect.m_frame < fade_frame)
				l.sprites[effect_sprite::ground_light]->draw(dX, dY + 30, 0, hb::shared::sprite::DrawParams::additive_no_color_key());
			else l.sprites[effect_sprite::ground_light]->draw(dX, dY + 30, 0, hb::shared::sprite::DrawParams::additive_tinted(dvalue, dvalue, dvalue));
		}
	}

	/// <summary>The dim ground light under a flying spell.</summary>
	static void draw_projectile_light(const effect_light& l)
	{
		int dX, dY, dvalue;
		dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
		dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
		dvalue = -5;
		l.sprites[effect_sprite::ground_light]->draw(dX, dY + 30, 0, hb::shared::sprite::DrawParams::additive_tinted(dvalue, dvalue, dvalue));
	}

	static void draw_faint_ground_light(const effect_light& l)
	{
		int dX, dY;
		dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
		dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
		l.sprites[effect_sprite::ground_light]->draw(dX, dY + 30, 0, hb::shared::sprite::DrawParams::additive(0.25f));
	}

	static void draw_chill_wind_light(const effect_light& l)
	{
		int dX, dY, dvalue;
		if (l.effect.m_frame >= 0)
		{
			dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
			dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
			dvalue = (l.effect.m_frame - 7) * (-1);
			if (l.effect.m_frame < 6)
				l.sprites[effect_sprite::ground_light]->draw(dX, dY, 0, hb::shared::sprite::DrawParams::additive());
			else l.sprites[effect_sprite::ground_light]->draw(dX, dY, 0, hb::shared::sprite::DrawParams::additive_tinted(dvalue, dvalue, dvalue));
		}
	}

	/// <summary>An animated light where the effect is, once its first frame is reached.</summary>
	static void draw_started_light(const effect_light& l, effect_sprite::id sprite)
	{
		int dX, dY;
		if (l.effect.m_frame >= 0)
		{
			dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
			dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
			l.sprites[sprite]->draw(dX, dY, l.effect.m_frame, hb::shared::sprite::DrawParams::additive_no_color_key());
		}
	}

	static void draw_aura_light(const effect_light& l, effect_sprite::id sprite, int down)
	{
		int dX, dY;
		dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
		dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
		l.sprites[sprite]->draw(dX, dY + down, l.effect.m_frame, hb::shared::sprite::DrawParams::additive());
	}

	/// <summary>An ice golem's shard light, moved by its destination step every frame.</summary>
	static void draw_ice_golem_light(const effect_light& l, effect_sprite::id sprite)
	{
		int dX, dY;
		dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
		dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
		l.sprites[sprite]->draw(dX + l.effect.m_dest_x * l.effect.m_frame, dY + l.effect.m_dest_y * l.effect.m_frame, l.effect.m_frame, hb::shared::sprite::DrawParams::additive(0.25f));
	}

	/// <summary>An animated light on the effect's destination tile, down pixels below its corner.</summary>
	static void draw_target_light(const effect_light& l, effect_sprite::id sprite, int down)
	{
		int dX, dY;
		dX = (l.effect.m_dest_x * 32) - l.game->m_Camera.get_x();
		dY = (l.effect.m_dest_y * 32) - l.game->m_Camera.get_y();
		l.sprites[sprite]->draw(dX, dY + down, l.effect.m_frame, hb::shared::sprite::DrawParams::additive_no_color_key());
	}

	/// <summary>Draws the light of one effect by its type; a type that is not listed has none.</summary>
	/// <tags>visual effects, lighting, effect type, dispatch</tags>
	static void draw_light(const effect_light& l)
	{
		switch (l.effect.m_type) {
		case EffectType::NORMAL_HIT: break;
		case EffectType::ARROW_FLYING: break;
		case EffectType::GOLD_DROP: break;
		case EffectType::FIREBALL_EXPLOSION: draw_explosion_light(l, 7, 6); break; // Fire Explosion
		case EffectType::ENERGY_BOLT_EXPLOSION: // Energy Bolt
		case EffectType::LIGHTNING_ARROW_EXPLOSION: draw_explosion_light(l, 9, 8); break; // Lightning Arrow
		case EffectType::MAGIC_MISSILE_EXPLOSION: draw_explosion_light(l, 2, 2); break; // Magic Missile Explosion
		case EffectType::PROJECTILE_GENERIC:
		case EffectType::FIRE_AURA_GROUND:
		case EffectType::METEOR_STRIKE_GROUND_FIRE:
		case EffectType::MS_CRUSADE_EXPLOSION:
		case EffectType::MAGIC_MISSILE_FLYING:
		case EffectType::ENERGY_BOLT_FLYING:
		case EffectType::FIRE_BALL_FLYING:
		case EffectType::FIRE_STRIKE_FLYING:
		case EffectType::LIGHTNING_ARROW_FLYING: draw_projectile_light(l); break; // Lightning arrow
		case EffectType::LIGHT_EFFECT_1:
		case EffectType::LIGHT_EFFECT_2: draw_faint_ground_light(l); break;
		case EffectType::IMPACT_EFFECT: break;
		case EffectType::CHILL_WIND_IMPACT:
		case EffectType::MASS_CHILL_WIND: draw_chill_wind_light(l); break;
		case EffectType::PROTECTION_RING: draw_started_light(l, effect_sprite::protection_from_arrow_ring); break; // Protection Ring
		case EffectType::BUFF_EFFECT_LIGHT: draw_started_light(l, effect_sprite::casting_circle); break;
		case EffectType::AURA_EFFECT_1: draw_aura_light(l, effect_sprite::ice_golem_ring, -34); break;
		case EffectType::AURA_EFFECT_2: draw_aura_light(l, effect_sprite::ice_golem_ground_ring, 35); break;
		case EffectType::ICE_GOLEM_EFFECT_1: draw_ice_golem_light(l, effect_sprite::ice_golem_mist_1); break; // Icegolem
		case EffectType::ICE_GOLEM_EFFECT_2: draw_ice_golem_light(l, effect_sprite::ice_golem_mist_2); break; // Icegolem
		case EffectType::ICE_GOLEM_EFFECT_3: draw_ice_golem_light(l, effect_sprite::ice_golem_mist_3); break; // Icegolem
		case EffectType::BERSERK: draw_target_light(l, effect_sprite::berserk, 0); break; // Berserk : Cirlcle 6 magic
		case EffectType::ILLUSION: draw_target_light(l, effect_sprite::illusion_circle, 0); break; // Ilusion
		case EffectType::MASS_ILLUSION: draw_target_light(l, effect_sprite::mass_illusion_circle, 0); break; // Mass Illusion
		case EffectType::ILLUSION_MOVEMENT: draw_target_light(l, effect_sprite::illusion_movement_circle, 30); break; // Illusion mvt
		case EffectType::MASS_ILLUSION_MOVEMENT: draw_target_light(l, effect_sprite::mass_illusion_movement_circle, 30); break; // Mass Illusion mvt
		case EffectType::INHIBITION_CASTING: draw_target_light(l, effect_sprite::inhibition_casting_light, 40); break; // Inhibition casting
		}
	}
}

/// <summary>Draws the additive light sprites of the live effects: the glow of an explosion fading with its frame, the
/// ground light under a flying spell, and the aura, shield and illusion lights.</summary>
/// <tags>visual effects, lighting, additive blend, spells</tags>
void effect_manager::draw_effect_lights_impl()
{
	for (int i = 0; i < game_limits::max_effects; i++)
		if (m_effect_list[i] != 0)
			hb::client::effect_lights::draw_light({ *m_effect_list[i], m_game, *m_effect_sprites });
}
