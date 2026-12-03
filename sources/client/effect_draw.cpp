// effect_draw.cpp: effect_manager::draw_effects_impl

#include "effect_manager.h"
#include "game.h"
#include "sprite.h"
#include "effect.h"
#include "effect_sprites.h"
#include "global_def.h"
#include "misc.h"
#include "weather_manager.h"

namespace hb::client::effect_draw
{
	using hb::shared::sprite::DrawParams;

	/// <summary>An effect being drawn, with where the sprites and the camera are.</summary>
	/// <tags>visual effects, sprites</tags>
	/// <remarks>Its frame is never negative: draw_effects_impl skips effects that have not started.</remarks>
	struct drawn_effect
	{
		const CEffect& effect;
		CGame* game;
		hb::shared::sprite::SpriteCollection& sprites;
	};

	static int move_x(const drawn_effect& d)
	{
		return d.effect.m_move_x - d.game->m_Camera.get_x();
	}

	static int move_y(const drawn_effect& d)
	{
		return d.effect.m_move_y - d.game->m_Camera.get_y();
	}

	static int target_x(const drawn_effect& d)
	{
		return (d.effect.m_dest_x * 32) - d.game->m_Camera.get_x();
	}

	static int target_y(const drawn_effect& d)
	{
		return (d.effect.m_dest_y * 32) - d.game->m_Camera.get_y();
	}

	/// <summary>Draws a frame where the effect is, moved by x and y pixels.</summary>
	static void draw_moving(const drawn_effect& d, effect_sprite::id sprite, int frame, const DrawParams& params, int x = 0, int y = 0)
	{
		d.sprites[sprite]->draw(move_x(d) + x, move_y(d) + y, frame, params);
	}

	/// <summary>Draws the effect's frame at its destination tile, moved by x and y pixels.</summary>
	static void draw_at_target(const drawn_effect& d, effect_sprite::id sprite, const DrawParams& params, int x = 0, int y = 0)
	{
		d.sprites[sprite]->draw(target_x(d) + x, target_y(d) + y, d.effect.m_frame, params);
	}

	/// <summary>Draws a random frame of the first count where the effect is.</summary>
	static void draw_moving_random(const drawn_effect& d, effect_sprite::id sprite, int count)
	{
		d.sprites[sprite]->draw(move_x(d), move_y(d), (rand() % count), DrawParams::additive_no_color_key());
	}

	/// <summary>Draws a random frame of the first count at a position in the view, not in the world.</summary>
	static void draw_in_view_random(const drawn_effect& d, effect_sprite::id sprite, int count)
	{
		d.sprites[sprite]->draw(d.effect.m_move_x, d.effect.m_move_y, (rand() % count), DrawParams::additive_no_color_key());
	}

	/// <summary>Draws where the effect is: full until frame full_frames, then tinted by the frames past dark_frame times rate.</summary>
	static void draw_moving_fading(const drawn_effect& d, effect_sprite::id sprite, int dark_frame, int rate, int full_frames)
	{
		int dvalue = (d.effect.m_frame - dark_frame) * (-rate);
		if (d.effect.m_frame < full_frames)
			d.sprites[sprite]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive_no_color_key());
		else d.sprites[sprite]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive_tinted(dvalue, dvalue, dvalue));
	}

	/// <summary>Draws at the destination tile, down pixels lower: full until frame full_frames, then tinted by the frames past 5 times rate.</summary>
	static void draw_target_fading(const drawn_effect& d, effect_sprite::id sprite, int rate, int full_frames, int down = 0)
	{
		int dvalue = (d.effect.m_frame - 5) * (-rate);
		if (d.effect.m_frame < full_frames)
			d.sprites[sprite]->draw(target_x(d), target_y(d) + down, d.effect.m_frame, DrawParams::additive_no_color_key());
		else d.sprites[sprite]->draw(target_x(d), target_y(d) + down, d.effect.m_frame, DrawParams::additive_tinted(dvalue, dvalue, dvalue));
	}

	static void draw_arrow(const drawn_effect& d)
	{
		char temp_frame = (d.effect.m_dir - 1) * 2;
		if (temp_frame < 0) return;
		d.sprites[effect_sprite::arrow_flying]->draw(move_x(d), move_y(d), temp_frame);
	}

	static void draw_gold(const drawn_effect& d)
	{
		d.sprites[effect_sprite::gold_drop]->draw(move_x(d), move_y(d) - 40, d.effect.m_frame);
	}

	static void draw_small_burst(const drawn_effect& d)
	{
		char temp_frame = d.effect.m_frame;
		temp_frame = 4 - temp_frame;
		if (temp_frame < 0) return;
		d.sprites[effect_sprite::particle_spark]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
	}

	static void draw_medium_burst(const drawn_effect& d)
	{
		char temp_frame = (rand() % 5);
		d.sprites[effect_sprite::particle_spark]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
	}

	static void draw_grenade_burst(const drawn_effect& d)
	{
		char temp_frame = (rand() % 5);
		d.sprites[effect_sprite::particle_grenade_spark]->draw(move_x(d), move_y(d), temp_frame, DrawParams::average());
	}

	static void draw_large_burst(const drawn_effect& d)
	{
		char temp_frame = (rand() % 6);
		d.sprites[effect_sprite::particle_fire_spark]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive(0.5f));
	}

	/// <summary>A bubble that grows over frames 0..12, then pops.</summary>
	static void draw_bubbles(const drawn_effect& d)
	{
		char temp_frame = d.effect.m_frame;
		if (temp_frame < 13)
		{
			d.sprites[effect_sprite::particle_bubble]->draw(move_x(d), move_y(d), temp_frame / 5, DrawParams::additive_no_color_key());
		}
		else
		{
			d.sprites[effect_sprite::particle_bubble_pop]->draw(move_x(d), move_y(d), temp_frame - 13, DrawParams::additive_no_color_key());
		}
	}

	/// <summary>An ice storm shard and, fainter, the same frame where it was a step ago.</summary>
	static void draw_ice_storm(const drawn_effect& d)
	{
		char temp_frame = (rand() % 3) * 3 + (rand() % 3);
		d.sprites[effect_sprite::ice_storm_shard]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
		d.sprites[effect_sprite::ice_storm_shard]->draw((d.effect.m_move_x2 - d.game->m_Camera.get_x()), (d.effect.m_move_y2 - d.game->m_Camera.get_y()), temp_frame, DrawParams::additive_no_color_key(0.5f));
	}

	static void draw_rain_footprint(const drawn_effect& d)
	{
		d.sprites[effect_sprite::particle_rain_splash]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive_no_color_key());
	}

	/// <summary>A falling piece of ice and its shadow: fades in, then turns.</summary>
	static void draw_ice_strike_piece(const drawn_effect& d)
	{
		const effect_sprite::id piece = effect_sprite::ice_strike_pieces[static_cast<size_t>(d.effect.m_type) - static_cast<size_t>(EffectType::ICE_STRIKE_VARIANT_1)];
		d.sprites[effect_sprite::ice_strike_shadow]->draw((d.effect.m_x - d.game->m_Camera.get_x()), (d.effect.m_y - d.game->m_Camera.get_y()), 0, DrawParams::fade());
		int dvalue;
		char temp_frame = d.effect.m_frame;
		if (temp_frame < 7)
		{
			dvalue = -8 * (6 - temp_frame);
			d.sprites[piece]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_tinted(dvalue, dvalue, dvalue)); // RGB2
		}
		else
		{
			if ((temp_frame - 5) >= 8) temp_frame = ((temp_frame - 5) - 8) + 5;
			d.sprites[piece]->draw(move_x(d), move_y(d), temp_frame - 5);
		}
	}

	/// <summary>A falling piece of a blizzard and its shadow: fades in, then turns.</summary>
	static void draw_blizzard_piece(const drawn_effect& d)
	{
		const size_t variant = static_cast<size_t>(d.effect.m_type) - static_cast<size_t>(EffectType::BLIZZARD_VARIANT_1);
		const effect_sprite::id piece = effect_sprite::blizzard_pieces[variant];
		d.sprites[effect_sprite::blizzard_piece_shadows[variant]]->draw((d.effect.m_x - d.game->m_Camera.get_x()), (d.effect.m_y - d.game->m_Camera.get_y()), 0, DrawParams::subtract());
		int dvalue;
		char temp_frame = d.effect.m_frame;
		if (temp_frame < 7) {
			dvalue = -8 * (6 - temp_frame);
			d.sprites[piece]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_tinted(dvalue, dvalue, dvalue));
		}
		else {
			if (temp_frame >= 8) temp_frame = temp_frame % 8;
			d.sprites[piece]->draw(move_x(d), move_y(d), temp_frame);
		}
	}

	/// <summary>Untinted up to last_frame, then holds last_frame and darkens by rate a frame.</summary>
	static void draw_held_fading(const drawn_effect& d, effect_sprite::id sprite, int last_frame, int rate)
	{
		int dvalue;
		char temp_frame = d.effect.m_frame;
		if (temp_frame <= last_frame) {
			dvalue = 0;
			d.sprites[sprite]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_tinted(dvalue, dvalue, dvalue)); // RGB2
		}
		else {
			dvalue = -rate * (temp_frame - last_frame);
			d.sprites[sprite]->draw(move_x(d), move_y(d), last_frame, DrawParams::additive_tinted(dvalue, dvalue, dvalue)); // RGB2
		}
	}

	static void draw_sparkle(const drawn_effect& d)
	{
		d.sprites[effect_sprite::frost_puff]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive(0.25f));
	}

	static void draw_in_view(const drawn_effect& d)
	{
		d.sprites[effect_sprite::star_twinkle]->draw(d.effect.m_move_x, d.effect.m_move_y, d.effect.m_frame, DrawParams::additive_no_color_key());
	}

	/// <summary>A falling meteor, from the sheet of the Meteor Strike spell or of the Crusade.</summary>
	static void draw_meteor(const drawn_effect& d, effect_sprite::id rock, effect_sprite::id flame)
	{
		char temp_frame = d.effect.m_frame;
		if (temp_frame > 4)
		{
			temp_frame = temp_frame / 4;
		}
		if (temp_frame >= 0)
		{
			d.sprites[rock]->draw(move_x(d), move_y(d), temp_frame);
			d.sprites[flame]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive(0.5f));
		}
	}

	static void draw_meteor_impact(const drawn_effect& d, effect_sprite::id smoke)
	{
		char temp_frame = d.effect.m_frame;
		if (temp_frame > 0)
		{
			temp_frame = temp_frame - 1;
			// The original draws the trail with PutRevTransSprite, which subtracts the smoke from the ground: dark smoke
			d.sprites[smoke]->draw(move_x(d), move_y(d), temp_frame, DrawParams::subtract());
		}
	}

	/// <summary>Rising smoke, subtracted from the ground like the meteor trail (PutRevTransSprite in the original): the
	/// Crusade's burning structures draw crusade/meteor_strike, building chimneys shared/smoke.</summary>
	static void draw_crusade_casting(const drawn_effect& d, effect_sprite::id smoke)
	{
		d.sprites[smoke]->draw(move_x(d), move_y(d), d.effect.m_frame / 6, DrawParams::subtract());
	}

	static void draw_crusade_explosion(const drawn_effect& d)
	{
		d.sprites[effect_sprite::meteor_structure_explosion]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::subtract());
		d.sprites[effect_sprite::meteor_structure_explosion]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive_no_color_key());
	}

	/// <summary>The smoke, over a ground light that flickers between three strengths.</summary>
	static void draw_fire_smoke(const drawn_effect& d)
	{
		switch (rand() % 3) {
		case 0: d.sprites[effect_sprite::ground_light]->draw(move_x(d), move_y(d) + 20, 0, DrawParams::additive_no_color_key(0.25f)); break;
		case 1: d.sprites[effect_sprite::ground_light]->draw(move_x(d), move_y(d) + 20, 0, DrawParams::additive_no_color_key()); break;
		case 2: d.sprites[effect_sprite::ground_light]->draw(move_x(d), move_y(d) + 20, 0, DrawParams::additive_no_color_key(0.7f)); break;
		}
		d.sprites[effect_sprite::burning_fire]->draw(move_x(d), move_y(d), d.effect.m_frame / 3, DrawParams::additive_no_color_key(0.7f));
	}

	/// <summary>The bite, which holds its frame 11 and fades out after it.</summary>
	static void draw_worm_bite(const drawn_effect& d)
	{
		if (d.effect.m_frame <= 11)
		{
			d.sprites[effect_sprite::earthworm_strike_jaws]->draw(move_x(d), move_y(d), d.effect.m_frame);
			d.sprites[effect_sprite::earthworm_strike_teeth]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive_no_color_key(0.5f));
			d.sprites[effect_sprite::earthworm_strike_dust]->draw(move_x(d) - 2, move_y(d) - 3, d.effect.m_frame, DrawParams::subtract());
			d.sprites[effect_sprite::earthworm_strike_dust]->draw(move_x(d) - 4, move_y(d) - 3, d.effect.m_frame, DrawParams::additive_no_color_key());
		}
		else
		{
			switch (d.effect.m_frame) {
			case 12:
			case 13:
			case 14: d.sprites[effect_sprite::earthworm_strike_jaws]->draw(move_x(d), move_y(d), 11); break;
			case 15: d.sprites[effect_sprite::earthworm_strike_jaws]->draw(move_x(d), move_y(d), 11, DrawParams::additive_no_color_key(0.7f)); break;
			case 16: d.sprites[effect_sprite::earthworm_strike_jaws]->draw(move_x(d), move_y(d), 11, DrawParams::additive_no_color_key(0.5f)); break;
			case 17: d.sprites[effect_sprite::earthworm_strike_jaws]->draw(move_x(d), move_y(d), 11, DrawParams::additive_no_color_key(0.25f)); break;
			}
		}
	}

	static void draw_earth_shock_wave(const drawn_effect& d)
	{
		d.sprites[effect_sprite::earth_shock_wave_rock]->draw(move_x(d), move_y(d), d.effect.m_frame); // The number of arguments differs in 3.51
		d.sprites[effect_sprite::earth_shock_wave_dust]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive(0.5f));
	}

	static void draw_apocalypse_gate(const drawn_effect& d)
	{
		d.sprites[effect_sprite::apocalypse_gate]->draw(LOGICAL_WIDTH() / 2, LOGICAL_HEIGHT(), d.effect.m_frame, DrawParams::additive_no_color_key());
	}

	static void draw_energy_bolt(const drawn_effect& d)
	{
		d.sprites[effect_sprite::energy_bolt_flying]->draw(move_x(d), move_y(d), rand() % 4, DrawParams::additive_no_color_key());
	}

	/// <summary>A fire ball, fire strike or salmon burst in flight: one of its direction's four frames, at random.</summary>
	static void draw_fire_ball(const drawn_effect& d, effect_sprite::id sprite)
	{
		char temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[sprite]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
	}

	/// <summary>The bolt and five copies of it back along its last step, each on a random frame.</summary>
	static void draw_lightning_arrow(const drawn_effect& d)
	{
		int dX, dY, tX, tY, rX, rY, x2, y2, x3, y3, x4, y4, x5, y5, err;
		char temp_frame;
		dX = move_x(d);
		dY = move_y(d);
		tX = d.effect.m_move_x2 - d.game->m_Camera.get_x();
		tY = d.effect.m_move_y2 - d.game->m_Camera.get_y();
		err = 0;
		CMisc::get_point(dX, dY, tX, tY, &rX, &rY, &err, 15);
		CMisc::get_point(dX, dY, tX, tY, &x2, &y2, &err, 30);
		CMisc::get_point(dX, dY, tX, tY, &x3, &y3, &err, 45);
		CMisc::get_point(dX, dY, tX, tY, &x4, &y4, &err, 60);
		CMisc::get_point(dX, dY, tX, tY, &x5, &y5, &err, 75);
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[effect_sprite::lightning_arrow_flying]->draw(x5, y5, temp_frame, DrawParams::additive_no_color_key(0.25f));
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[effect_sprite::lightning_arrow_flying]->draw(x4, y4, temp_frame, DrawParams::additive_no_color_key(0.25f));
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[effect_sprite::lightning_arrow_flying]->draw(x3, y3, temp_frame, DrawParams::additive_no_color_key());
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[effect_sprite::lightning_arrow_flying]->draw(x2, y2, temp_frame, DrawParams::additive_no_color_key());
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[effect_sprite::lightning_arrow_flying]->draw(rX, rY, temp_frame, DrawParams::additive_no_color_key(0.7f));
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[effect_sprite::lightning_arrow_flying]->draw(dX, dY, temp_frame, DrawParams::additive(0.5f));
	}

	/// <summary>A lightning effect's shape seed: its world destination tile, so the channel holds while the camera
	/// scrolls or a bolt travels toward it.</summary>
	static std::uint32_t strike_seed(const drawn_effect& d)
	{
		return (static_cast<std::uint32_t>(d.effect.m_dest_x) << 16) ^ static_cast<std::uint32_t>(d.effect.m_dest_y);
	}

	/// <summary>The lightning channel from the top of the view down to the destination tile.</summary>
	static void draw_lightning_strand(const drawn_effect& d)
	{
		weather_manager::get().draw_thunder_effect(d.effect.m_dest_x * 32 - d.game->m_Camera.get_x(), d.effect.m_dest_y * 32 - d.game->m_Camera.get_y() - LOGICAL_WIDTH(),
			d.effect.m_dest_x * 32 - d.game->m_Camera.get_x(), d.effect.m_dest_y * 32 - d.game->m_Camera.get_y(),
			d.effect.m_render_x, d.effect.m_render_y, 1, strike_seed(d), bolt_kind::lightning);
	}

	/// <summary>The lightning bolt channel from where the effect is to the destination tile.</summary>
	static void draw_bolt_strand(const drawn_effect& d)
	{
		weather_manager::get().draw_thunder_effect(d.effect.m_move_x - d.game->m_Camera.get_x(), d.effect.m_move_y - d.game->m_Camera.get_y(),
			d.effect.m_dest_x * 32 - d.game->m_Camera.get_x(), d.effect.m_dest_y * 32 - d.game->m_Camera.get_y(),
			d.effect.m_render_x, d.effect.m_render_y, 1, strike_seed(d), bolt_kind::lightning_bolt);
	}

	static void draw_lightning(const drawn_effect& d)
	{
		draw_lightning_strand(d);
	}

	static void draw_lightning_bolt(const drawn_effect& d)
	{
		draw_bolt_strand(d);
	}

	static void draw_armor_break(const drawn_effect& d)
	{
		d.sprites[effect_sprite::armor_break_shadow]->draw(target_x(d), target_y(d) + 35, d.effect.m_frame, DrawParams::subtract());
		d.sprites[effect_sprite::armor_break]->draw(target_x(d), target_y(d), d.effect.m_frame, DrawParams::additive(0.5f));
	}

	/// <summary>Draws one effect by its type; a type that is not listed, or only breaks, has no sprite.</summary>
	/// <tags>visual effects, effect type, dispatch</tags>
	static void draw_effect(const drawn_effect& d)
	{
		switch (d.effect.m_type) {
		case EffectType::NORMAL_HIT: draw_moving(d, effect_sprite::hit_burst, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // Normal hit
		case EffectType::ARROW_FLYING: draw_arrow(d); break; // Arrow flying
		case EffectType::GOLD_DROP: draw_gold(d); break; // gold
		case EffectType::FIREBALL_EXPLOSION: draw_moving_fading(d, effect_sprite::fire_ball_explosion, 8, 5, 7); break; // FireBall Fire Explosion
		case EffectType::ENERGY_BOLT_EXPLOSION: draw_moving_fading(d, effect_sprite::energy_bolt_explosion, 7, 6, 6); break; // Energy Bolt
		case EffectType::LIGHTNING_ARROW_EXPLOSION: draw_moving_fading(d, effect_sprite::lightning_arrow_explosion, 7, 6, 6); break; // Lightning Arrow
		case EffectType::MAGIC_MISSILE_EXPLOSION: draw_moving_fading(d, effect_sprite::magic_missile_explosion, 4, 3, 4); break; // Magic Missile Explosion
		case EffectType::BURST_SMALL: draw_small_burst(d); break; // Burst
		case EffectType::BURST_MEDIUM: draw_medium_burst(d); break; // Burst
		case EffectType::BURST_SMALL_GRENADE: draw_grenade_burst(d); break; // pt grenat
		case EffectType::BURST_LARGE: draw_large_burst(d); break; // Burst
		case EffectType::BUBBLES_DRUNK: draw_bubbles(d); break;
		case EffectType::FOOTPRINT: draw_moving(d, effect_sprite::particle_dust, d.effect.m_frame, DrawParams::additive_no_color_key(0.5f)); break; // Traces of pas (terrain sec)
		case EffectType::RED_CLOUD_PARTICLES: draw_moving(d, effect_sprite::particle_red_cloud, d.effect.m_frame, DrawParams::additive_no_color_key(0.5f)); break; // petits nuages rouges
		case EffectType::PROJECTILE_GENERIC: draw_moving(d, effect_sprite::energy_strike_flying, 0, DrawParams::additive_no_color_key()); break;
		case EffectType::ICE_STORM: draw_ice_storm(d); break; //test
		case EffectType::IMPACT_BURST: draw_moving(d, effect_sprite::energy_strike_explosion, d.effect.m_frame, DrawParams::additive_no_color_key(0.7f)); break;
		case EffectType::CRITICAL_STRIKE_1: // critical hit
		case EffectType::CRITICAL_STRIKE_2:
		case EffectType::CRITICAL_STRIKE_3:
		case EffectType::CRITICAL_STRIKE_4:
		case EffectType::CRITICAL_STRIKE_5:
		case EffectType::CRITICAL_STRIKE_6:
		case EffectType::CRITICAL_STRIKE_7:
		case EffectType::CRITICAL_STRIKE_8: draw_moving(d, effect_sprite::hit_burst, 1, DrawParams::additive_no_color_key()); break; // Critical strike with a weapon
		case EffectType::MASS_FIRE_STRIKE_CALLER1: draw_moving(d, effect_sprite::mass_fire_strike_explosion_center, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // Mass-Fire-Strike
		case EffectType::MASS_FIRE_STRIKE_CALLER3: draw_moving(d, effect_sprite::mass_fire_strike_explosion_outer, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // Mass-Fire-Strike
		case EffectType::FOOTPRINT_RAIN: draw_rain_footprint(d); break; // Trace of pas  (raining weather)
		case EffectType::IMPACT_EFFECT: draw_moving(d, effect_sprite::bloody_shock_wave, d.effect.m_frame, DrawParams::additive_no_color_key()); break;
		case EffectType::BLOODY_SHOCK_STRIKE: break; // absent (220 et 351)
		case EffectType::MASS_MAGIC_MISSILE_AURA1: draw_moving(d, effect_sprite::mass_magic_missile_burst_center, d.effect.m_frame, DrawParams::additive_no_color_key(), -30, -18); break; // Snoopy: Added
		case EffectType::MASS_MAGIC_MISSILE_AURA2: draw_moving(d, effect_sprite::mass_magic_missile_burst, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // Snoopy: Added
		case EffectType::CHILL_WIND_IMPACT: draw_moving(d, effect_sprite::chill_wind, d.effect.m_frame, DrawParams::additive_no_color_key(0.5f)); break;
		case EffectType::ICE_STRIKE_VARIANT_1: // Large Type 1, 2, 3, 4
		case EffectType::ICE_STRIKE_VARIANT_2:
		case EffectType::ICE_STRIKE_VARIANT_3:
		case EffectType::ICE_STRIKE_VARIANT_4:
		case EffectType::ICE_STRIKE_VARIANT_5: // Small Type 1, 2
		case EffectType::ICE_STRIKE_VARIANT_6: draw_ice_strike_piece(d); break;
		case EffectType::BLIZZARD_VARIANT_1:
		case EffectType::BLIZZARD_VARIANT_2:
		case EffectType::BLIZZARD_VARIANT_3: draw_blizzard_piece(d); break; // Blizzard
		case EffectType::SMOKE_DUST: draw_held_fading(d, effect_sprite::ice_strike_shatter, 6, 5); break;
		case EffectType::SPARKLE_SMALL: draw_sparkle(d); break;
		case EffectType::PROTECTION_RING: break; // Protection Ring - disabled (no visual effect)
		case EffectType::HOLD_TWIST: draw_moving(d, effect_sprite::hold_person, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // Hold Twist
		case EffectType::STAR_TWINKLE: draw_moving(d, effect_sprite::star_twinkle, d.effect.m_frame, DrawParams::additive(0.5f)); break; //  star twingkling (effect armes brillantes)
		case EffectType::UNUSED_55: draw_in_view(d); break;
		case EffectType::MASS_CHILL_WIND: draw_moving(d, effect_sprite::mass_chill_wind, d.effect.m_frame, DrawParams::additive_no_color_key(0.5f)); break; // Mass-Chill-Wind
		case EffectType::BUFF_EFFECT_LIGHT: break; // absent (220 et 351)
		case EffectType::METEOR_FLYING: draw_meteor(d, effect_sprite::meteor_rock, effect_sprite::meteor_flame); break;
		case EffectType::METEOR_STRIKE_DESCENDING: draw_meteor(d, effect_sprite::spell_meteor_rock, effect_sprite::spell_meteor_flame); break; // MS
		case EffectType::FIRE_AURA_GROUND: draw_moving(d, effect_sprite::meteor_ground_fire, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // Fire aura on ground (crueffect1, 1)
		case EffectType::METEOR_STRIKE_GROUND_FIRE: draw_moving(d, effect_sprite::spell_meteor_ground_fire, d.effect.m_frame, DrawParams::additive_no_color_key()); break;
		case EffectType::METEOR_IMPACT: draw_meteor_impact(d, effect_sprite::meteor_smoke); break; // MS strike
		case EffectType::METEOR_STRIKE_SMOKE: draw_meteor_impact(d, effect_sprite::spell_meteor_smoke); break;
		case EffectType::FIRE_EXPLOSION_CRUSADE: draw_moving(d, effect_sprite::meteor_explosion, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // Fire explosion (crueffect1, 2)
		case EffectType::METEOR_STRIKE_EXPLOSION: draw_moving(d, effect_sprite::spell_meteor_explosion, d.effect.m_frame, DrawParams::additive_no_color_key()); break;
		case EffectType::WHITE_HALO: draw_moving(d, effect_sprite::war_unit_halo, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // Whitish halo effect
		case EffectType::MS_CRUSADE_CASTING: draw_crusade_casting(d, effect_sprite::meteor_smoke); break; // MS from crusade striking
		case EffectType::CHIMNEY_SMOKE: draw_crusade_casting(d, effect_sprite::chimney_smoke); break;
		case EffectType::MS_CRUSADE_EXPLOSION: draw_crusade_explosion(d); break; // MS explodes on the ground
		case EffectType::MS_FIRE_SMOKE: draw_fire_smoke(d); break; // MS fire with smoke
		case EffectType::WORM_BITE: draw_worm_bite(d); break; // worm-bite
		case EffectType::LIGHT_EFFECT_1: draw_moving(d, effect_sprite::celebrating_light_orange, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // identique au cas 70
		case EffectType::LIGHT_EFFECT_2: draw_moving(d, effect_sprite::celebrating_light_white, d.effect.m_frame, DrawParams::additive_no_color_key()); break; // identique au cas 69
		case EffectType::BLIZZARD_PROJECTILE: break; // absent v220 et v351
		case EffectType::BLIZZARD_IMPACT: draw_held_fading(d, effect_sprite::blizzard_impact, 8, 1); break; // Blizzard
		case EffectType::AURA_EFFECT_1: // absent v220 et v351
		case EffectType::AURA_EFFECT_2: // absent v220 et v351
		case EffectType::ICE_GOLEM_EFFECT_1: // absent v220 et v351
		case EffectType::ICE_GOLEM_EFFECT_2: // absent v220 et v351
		case EffectType::ICE_GOLEM_EFFECT_3: break; // absent v220 et v351
		case EffectType::EARTH_SHOCK_WAVE_PARTICLE:
		case EffectType::EARTH_SHOCK_WAVE: draw_earth_shock_wave(d); break; // Earth-Shock-Wave
		case EffectType::STORM_BLADE: draw_moving(d, effect_sprite::storm_blade, d.effect.m_frame, DrawParams::additive_no_color_key(), 70, 70); break; // Snoopy: Added StormBlade
		case EffectType::GATE_APOCALYPSE: draw_apocalypse_gate(d); break; // Gate (apocalypse)
		case EffectType::MAGIC_MISSILE_FLYING: draw_moving(d, effect_sprite::magic_missile_flying, 0, DrawParams::additive_no_color_key()); break; // Magic Missile
		case EffectType::HEAL: draw_at_target(d, effect_sprite::heal, DrawParams::additive_no_color_key()); break; // Heal
		case EffectType::GREAT_HEAL: draw_at_target(d, effect_sprite::great_heal, DrawParams::additive_no_color_key()); break; // Great-Heal
		case EffectType::CREATE_FOOD: // Create Food
		case EffectType::PROTECT_FROM_NM: // Protection from N.M
		case EffectType::HOLD_PERSON: // Hold-Person
		case EffectType::POSSESSION: // Possession
		case EffectType::POISON: // Poison
		case EffectType::PROTECT_FROM_MAGIC: // Protect-From-Magic
		case EffectType::DETECT_INVISIBILITY: // Detect-Invisibility
		case EffectType::PARALYZE: // Paralyze
		case EffectType::CURE: // Cure
		case EffectType::CONFUSE_LANGUAGE: // Confuse Language
		case EffectType::POLYMORPH: // Polymorph
		case EffectType::MASS_POISON: // Mass-Poison
		case EffectType::CONFUSION: // Confusion
		case EffectType::MASS_CONFUSION: draw_target_fading(d, effect_sprite::cast_sparkle, 5, 5); break; // Mass-Confusion
		case EffectType::ENERGY_BOLT_FLYING: draw_energy_bolt(d); break; // Energy-Bolt
		case EffectType::STAMINA_DRAIN: draw_at_target(d, effect_sprite::stamina_drain, DrawParams::additive_no_color_key()); break; // Staminar Drain
		case EffectType::RECALL: draw_at_target(d, effect_sprite::recall, DrawParams::additive_no_color_key()); break; // Recall
		case EffectType::SUMMON_CREATURE: draw_at_target(d, effect_sprite::summon_creature, DrawParams::additive_no_color_key()); break; // Summon-Creature
		case EffectType::INVISIBILITY: draw_at_target(d, effect_sprite::invisibility, DrawParams::additive_no_color_key()); break; // Invisibility
		case EffectType::DEFENSE_SHIELD: draw_target_fading(d, effect_sprite::defense_shield, 5, 6); break; // Defense Shield
		case EffectType::FIRE_BALL_FLYING: draw_fire_ball(d, effect_sprite::fire_ball_flying); break; // Fire Ball
		case EffectType::FIRE_STRIKE_FLYING: draw_fire_ball(d, effect_sprite::fire_strike_flying); break; // Fire Strike
		case EffectType::MASS_FIRE_STRIKE_FLYING: draw_fire_ball(d, effect_sprite::mass_fire_strike_flying); break; // Mass-Fire-Strike
		case EffectType::SALMON_BURST: draw_fire_ball(d, effect_sprite::salmon_burst_flying); break;
		case EffectType::UNUSED_122: break; // Absent v220 et 351
		case EffectType::STAMINA_RECOVERY: draw_at_target(d, effect_sprite::stamina_recovery, DrawParams::additive_no_color_key()); break; // Staminar-Recovery
		case EffectType::GREAT_STAMINA_RECOVERY: draw_at_target(d, effect_sprite::great_stamina_recovery, DrawParams::additive_no_color_key()); break; // Great-Staminar-Recovery
		case EffectType::LIGHTNING_ARROW_FLYING: draw_lightning_arrow(d); break; // Lightning Arrow
		case EffectType::LIGHTNING: draw_lightning(d); break; // Lightning
		case EffectType::GREAT_DEFENSE_SHIELD: draw_target_fading(d, effect_sprite::great_defense_shield, 5, 9); break; // Great-Defense-Shield
		case EffectType::LIGHTNING_BOLT: draw_lightning_bolt(d); break; // Lightning Bolt
		case EffectType::ABSOLUTE_MAGIC_PROTECTION: draw_at_target(d, effect_sprite::absolute_magic_protection, DrawParams::additive_no_color_key()); break; // Absolute-Magic-Protect
		case EffectType::ARMOR_BREAK: draw_armor_break(d); break; // Armor-Break
		case EffectType::CANCELLATION: draw_at_target(d, effect_sprite::cancellation, DrawParams::additive_no_color_key(), 50, 85); break; // Cancellation
		case EffectType::ILLUSION_MOVEMENT: draw_target_fading(d, effect_sprite::illusion_movement_runes, 3, 9); break; // Illusion-Movement
		case EffectType::ILLUSION: draw_target_fading(d, effect_sprite::illusion_runes, 3, 9); break; // Illusion
		case EffectType::MASS_MAGIC_MISSILE_FLYING: draw_moving(d, effect_sprite::mass_magic_missile_flying, d.effect.m_frame, DrawParams::additive(0.5f)); break; //Mass-Magic-Missile
		case EffectType::INHIBITION_CASTING: draw_target_fading(d, effect_sprite::inhibition_casting, 3, 9, 40); break; // Inhibition-Casting
		case EffectType::MASS_MM_AURA_CASTER: draw_moving(d, effect_sprite::mass_magic_missile_cast, d.effect.m_frame, DrawParams::additive(0.5f)); break; // Snoopy: Moved for new spells: Caster aura for Mass MagicMissile
		case EffectType::MASS_ILLUSION: draw_target_fading(d, effect_sprite::mass_illusion_runes, 3, 9); break; // Mass-Illusion
		case EffectType::MASS_ILLUSION_MOVEMENT: draw_target_fading(d, effect_sprite::mass_illusion_movement_runes, 3, 9); break; // Mass-Illusion-Movement
		case EffectType::MAGE_HERO_SET: draw_at_target(d, effect_sprite::mage_hero_set, DrawParams::additive_no_color_key(), 50, 57); break;
		case EffectType::WAR_HERO_SET: draw_at_target(d, effect_sprite::warrior_hero_set, DrawParams::additive_no_color_key(), 65, 80); break;
		case EffectType::RESURRECTION: draw_at_target(d, effect_sprite::resurrection, DrawParams::additive(0.5f)); break; // Resurrection
		case EffectType::SHOTSTAR_FALL_1: draw_in_view_random(d, effect_sprite::falling_star_left, 15); break; // shotstar fall on ground
		case EffectType::SHOTSTAR_FALL_2: draw_in_view_random(d, effect_sprite::falling_star_right, 15); break; // shotstar fall on ground
		case EffectType::SHOTSTAR_FALL_3: draw_in_view_random(d, effect_sprite::falling_star_steep, 15); break; // shotstar fall on ground
		case EffectType::EXPLOSION_FIRE_APOCALYPSE: draw_in_view_random(d, effect_sprite::ground_crack_fire_explosion, 18); break; // explosion feu apoc
		case EffectType::CRACK_OBLIQUE: draw_in_view_random(d, effect_sprite::ground_crack_oblique, 12); break; // Faille oblique
		case EffectType::CRACK_HORIZONTAL: draw_in_view_random(d, effect_sprite::ground_crack_horizontal, 12); break; // Faille horizontale
		case EffectType::STEAMS_SMOKE: draw_in_view_random(d, effect_sprite::ground_crack_steam, 20); break; // steams
		case EffectType::GATE_ROUND: break; // Gate (round one): no art was ever loaded for it
		case EffectType::SALMON_BURST_IMPACT: draw_moving_random(d, effect_sprite::salmon_burst_explosion, 3); break; // burst (lisgt salmon color)
		}
	}
}

/// <summary>Draws every live effect with a non-negative frame, choosing the sprite, offset and blend by effect
/// type; explosions and auras fade with their frame.</summary>
/// <tags>visual effects, spells, particles, additive blend</tags>
void effect_manager::draw_effects_impl()
{
	for (int i = 0; i < game_limits::max_effects; i++)
		if ((m_effect_list[i] != 0) && (m_effect_list[i]->m_frame >= 0))
			hb::client::effect_draw::draw_effect({ *m_effect_list[i], m_game, *m_effect_sprites });
}
