// effect_update.cpp: UpdateEffects implementation

#include "effect_manager.h"
#include "game_constants.h"
#include "game.h"
#include "sprite.h"
#include "effect.h"
#include "global_def.h"
#include "misc.h"
#include "audio_manager.h"


namespace hb::client::effect_update
{
	/// <summary>One update step of an effect: its slot in the list and the distance measured for its sound.</summary>
	/// <tags>visual effects, animation</tags>
	struct effect_step
	{
		effect_manager& manager;
		CGame* game;
		CEffect*& slot;
		CEffect& effect;
		short dist = 0;
	};

	/// <summary>Deletes the effect and frees its slot. Nothing may touch step.effect after it.</summary>
	static void end_effect(effect_step& step)
	{
		delete step.slot;
		step.slot = nullptr;
	}

	static void end_after_last_frame(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			end_effect(step);
		}
	}

	static void end_at_last_frame(effect_step& step)
	{
		if (step.effect.m_frame >= step.effect.m_max_frame)
		{
			end_effect(step);
		}
	}

	/// <summary>Flies towards a pixel by up to speed pixels.</summary>
	static void fly(effect_step& step, int x, int y, int speed)
	{
		CMisc::get_point(step.effect.m_move_x, step.effect.m_move_y,
			x, y,
			&step.effect.m_move_x, &step.effect.m_move_y,
			&step.effect.m_error, speed);
	}

	/// <summary>Whether the effect is within 2 pixels of a pixel on both axes.</summary>
	static bool reached(const effect_step& step, int x, int y)
	{
		return (abs(step.effect.m_move_x - x) <= 2) && (abs(step.effect.m_move_y - y) <= 2);
	}

	/// <summary>Starts count effects at most spread pixels from this one, 0 or 1 frames before their first.</summary>
	static void burst(effect_step& step, EffectType type, int count, int spread)
	{
		for (int n = 0; n < count; n++)
			step.manager.add_effect(type, step.effect.m_move_x + spread - (rand() % (spread * 2)), step.effect.m_move_y + spread - (rand() % (spread * 2)), 0, 0, -1 * (rand() % 2), 0);
	}

	/// <summary>Starts count effects at most spread pixels from this one, all on their first frame.</summary>
	static void scatter(effect_step& step, EffectType type, int count, int spread)
	{
		for (int n = 0; n < count; n++)
			step.manager.add_effect(type, step.effect.m_move_x + spread - (rand() % (spread * 2)), step.effect.m_move_y + spread - (rand() % (spread * 2)), 0, 0, 0, 0);
	}

	/// <summary>Starts count effects in a box of width by height pixels round this one.</summary>
	static void scatter_box(effect_step& step, EffectType type, int count, int width, int height, int v1)
	{
		for (int n = 0; n < count; n++)
			step.manager.add_effect(type, step.effect.m_move_x + (rand() % width) - width / 2, step.effect.m_move_y + (rand() % height) - height / 2, 0, 0, 0, v1);
	}

	/// <summary>Leaves count effects in a box of size pixels round this one, 0 to 3 frames before their first.</summary>
	static void leave_trail(effect_step& step, EffectType type, int count, int size)
	{
		for (int n = 0; n < count; n++)
			step.manager.add_effect(type, step.effect.m_move_x + (rand() % size) - size / 2, step.effect.m_move_y + (rand() % size) - size / 2, 0, 0, -1 * (rand() % 4), 0);
	}

	/// <summary>Starts an effect at the destination tile's origin moved by x and y pixels.</summary>
	static void start_at_target(effect_step& step, EffectType type, int x, int y, char start_frame, int v1)
	{
		step.manager.add_effect(type, step.effect.m_dest_x * 32 + x, step.effect.m_dest_y * 32 + y, 0, 0, start_frame, v1);
	}

	/// <summary>Four effects at the destination: one on it and three round it, each starting on its own frame.</summary>
	static void strike_around_target(effect_step& step, EffectType centre, EffectType others, int second, int third, int fourth)
	{
		start_at_target(step, centre, 0, 0, 0, 0);
		start_at_target(step, others, -30, -15, second, 0);
		start_at_target(step, others, 35, -30, third, 0);
		start_at_target(step, others, 20, 30, fourth, 0);
	}

	/// <summary>Sets dist to the destination tile's distance from the view's centre tile: the larger of the two axes.</summary>
	static void measure_target(effect_step& step)
	{
		short abs_x = abs(((step.game->m_Camera.get_x() / 32) + VIEW_CENTER_TILE_X()) - step.effect.m_dest_x);
		short abs_y = abs(((step.game->m_Camera.get_y() / 32) + VIEW_CENTER_TILE_Y()) - step.effect.m_dest_y);
		if (abs_x > abs_y) step.dist = abs_x;
		else step.dist = abs_y;
	}

	/// <summary>Plays the launch sound panned by the destination's distance in tiles, unscaled.</summary>
	static void play_target_sound(effect_step& step)
	{
		long lPan = -(((step.game->m_Camera.get_x() / 32) + VIEW_CENTER_TILE_X()) - step.effect.m_dest_x);
		audio_manager::get().play_game_sound(sound_type::effect, 1, step.dist, lPan);
	}

	/// <summary>Plays the launch sound panned by the destination's distance in tiles times the view width.</summary>
	static void play_target_sound_wide(effect_step& step)
	{
		long lPan = -(((step.game->m_Camera.get_x() / 32) + VIEW_CENTER_TILE_X()) - step.effect.m_dest_x) * LOGICAL_WIDTH();
		audio_manager::get().play_game_sound(sound_type::effect, 1, step.dist, lPan);
	}

	static void update_normal_hit(effect_step& step)
	{
		if (step.effect.m_frame == 1)
		{
			burst(step, EffectType::BURST_SMALL_GRENADE, step.effect.m_value1, 15);
		}
		end_at_last_frame(step);
	}

	/// <summary>Flies to a point 40 pixels above the destination tile and ends there.</summary>
	static void fly_above_target(effect_step& step, int speed)
	{
		fly(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32 - 40, speed);
		if (reached(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32 - 40))
		{
			end_effect(step);
		}
	}

	static void update_fire_explosion(effect_step& step)
	{
		if (step.effect.m_frame == 1)
		{
			burst(step, EffectType::BURST_LARGE, 5, 5);
		}
		if (step.effect.m_frame == 7)
		{
			scatter(step, EffectType::RED_CLOUD_PARTICLES, 3, 5);
		}
		end_after_last_frame(step);
	}

	/// <summary>An explosion that throws count medium bursts on its frame 1.</summary>
	static void update_burst_explosion(effect_step& step, int count, int spread)
	{
		if (step.effect.m_frame == 1)
		{
			burst(step, EffectType::BURST_MEDIUM, count, spread);
		}
		end_at_last_frame(step);
	}

	static void update_falling_burst(effect_step& step)
	{
		step.effect.m_move_x += step.effect.m_render_x;
		step.effect.m_move_y += step.effect.m_render_y;
		step.effect.m_render_y++;
		end_after_last_frame(step);
	}

	static void update_large_burst(effect_step& step)
	{
		step.effect.m_move_x += step.effect.m_render_x;
		step.effect.m_move_y += step.effect.m_render_y;
		end_after_last_frame(step);
	}

	static void update_bubbles(effect_step& step)
	{
		if (step.effect.m_frame < 15)
		{
			if ((rand() % 2) == 0)
				step.effect.m_move_x++;
			else step.effect.m_move_x--;
			step.effect.m_move_y--;
		}
		end_after_last_frame(step);
	}

	static void update_generic_projectile(effect_step& step)
	{
		fly(step, step.effect.m_dest_x, step.effect.m_dest_y, 40);
		leave_trail(step, EffectType::BURST_SMALL, 1, 20);
		if (reached(step, step.effect.m_dest_x, step.effect.m_dest_y))
		{
			step.manager.add_effect(EffectType::IMPACT_BURST, step.effect.m_dest_x, step.effect.m_dest_y, 0, 0, 0, 0); // testcode 0111 18
			burst(step, EffectType::BURST_MEDIUM, 5, 20);
			end_effect(step);
		}
	}

	/// <summary>Turns an ice storm shard towards the point it circles.</summary>
	static void steer_ice_storm(effect_step& step)
	{
		direction dir = CMisc::get_next_move_dir(step.effect.m_move_x, step.effect.m_move_y, step.effect.m_move_x3, step.effect.m_move_y3);
		switch (dir) {
		case direction::north:
			step.effect.m_render_y -= 2;
			break;
		case direction::northeast:
			step.effect.m_render_y -= 2;
			step.effect.m_render_x += 2;
			break;
		case direction::east:
			step.effect.m_render_x += 2;
			break;
		case direction::southeast:
			step.effect.m_render_x += 2;
			step.effect.m_render_y += 2;
			break;
		case direction::south:
			step.effect.m_render_y += 2;
			break;
		case direction::southwest:
			step.effect.m_render_x -= 2;
			step.effect.m_render_y += 2;
			break;
		case direction::west:
			step.effect.m_render_x -= 2;
			break;
		case direction::northwest:
			step.effect.m_render_x -= 2;
			step.effect.m_render_y -= 2;
			break;
		}
	}

	static void update_ice_storm(effect_step& step)
	{
		steer_ice_storm(step);
		if (step.effect.m_render_x < -10) step.effect.m_render_x = -10;
		if (step.effect.m_render_x > 10) step.effect.m_render_x = 10;
		if (step.effect.m_render_y < -10) step.effect.m_render_y = -10;
		if (step.effect.m_render_y > 10) step.effect.m_render_y = 10;
		step.effect.m_move_x += step.effect.m_render_x;
		step.effect.m_move_y += step.effect.m_render_y;
		step.effect.m_move_y3--;
		if (step.effect.m_frame > 10)
		{
			step.effect.m_frame = 0;
			if (abs(step.effect.m_y - step.effect.m_move_y3) > 100)
			{
				end_effect(step);
			}
		}
	}

	static void update_critical_strike(effect_step& step)
	{
		fly(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32 - 40, 50);
		scatter(step, EffectType::BURST_SMALL, 5, 10);
		if (reached(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32 - 40))
		{
			end_effect(step);
		}
	}

	static void update_bloody_shock_strike(effect_step& step)
	{
		fly(step, step.effect.m_dest_x, step.effect.m_dest_y, 50);
		leave_trail(step, EffectType::IMPACT_EFFECT, 1, 30);
		if (reached(step, step.effect.m_dest_x, step.effect.m_dest_y))
		{
			step.manager.add_effect(EffectType::IMPACT_EFFECT, step.effect.m_dest_x, step.effect.m_dest_y, 0, 0, 0, 0); //7
			end_effect(step);
		}
	}

	static void update_chill_wind_impact(effect_step& step)
	{
		if (step.effect.m_frame == 9)
		{
			scatter_box(step, EffectType::SPARKLE_SMALL, 5, 100, 70, 0);
		}
		end_after_last_frame(step);
	}

	/// <summary>A falling piece of ice; the large ones break into dust, footprints and sparkles.</summary>
	static void update_ice_strike_piece(effect_step& step)
	{
		if (step.effect.m_frame >= 7)
		{
			step.effect.m_move_x--;
			step.effect.m_move_y += step.effect.m_value1;
			step.effect.m_value1++;
		}

		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			if ((step.effect.m_type != EffectType::ICE_STRIKE_VARIANT_5) && (step.effect.m_type != EffectType::ICE_STRIKE_VARIANT_6))
			{
				step.manager.add_effect(EffectType::SMOKE_DUST, step.effect.m_move_x, step.effect.m_move_y, 0, 0, 0, 0);
				scatter_box(step, EffectType::FOOTPRINT, 3, 20, 20, 0);
				scatter_box(step, EffectType::SPARKLE_SMALL, 2, 20, 20, 0);
			}
			end_effect(step);
		}
	}

	static void update_blizzard_piece(effect_step& step)
	{
		if (step.effect.m_frame >= 7)
		{
			step.effect.m_move_x--;
			step.effect.m_move_y += step.effect.m_value1;
			step.effect.m_value1 += 4;
		}
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			if (step.effect.m_type == EffectType::BLIZZARD_VARIANT_3)
				step.manager.add_effect(EffectType::BLIZZARD_IMPACT, step.effect.m_move_x, step.effect.m_move_y, 0, 0, 0, 0);
			else step.manager.add_effect(EffectType::SMOKE_DUST, step.effect.m_move_x, step.effect.m_move_y, 0, 0, 0, 0);
			scatter_box(step, EffectType::FOOTPRINT, 3, 20, 20, 0);
			scatter_box(step, EffectType::SPARKLE_SMALL, 2, 20, 20, 0);
			end_effect(step);
		}
	}

	/// <summary>A falling meteor. The Meteor Strike spell's meteor spawns its own ground fire, smoke and explosion
	/// so they draw from the spell sheet; the Crusade meteor spawns the Crusade ones.</summary>
	static void update_meteor(effect_step& step)
	{
		const bool is_spell = step.effect.m_type == EffectType::METEOR_STRIKE_DESCENDING;
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			step.manager.add_effect(is_spell ? EffectType::METEOR_STRIKE_GROUND_FIRE : EffectType::FIRE_AURA_GROUND, step.effect.m_move_x, step.effect.m_move_y, 0, 0, 0, 0);
			step.manager.add_effect(is_spell ? EffectType::METEOR_STRIKE_EXPLOSION : EffectType::FIRE_EXPLOSION_CRUSADE, step.effect.m_move_x, step.effect.m_move_y, 0, 0, 0, 0);
			burst(step, EffectType::BURST_LARGE, 5, 5);
			end_effect(step);
		}
		else if (step.effect.m_frame >= 0)
		{
			step.effect.m_move_x -= 30;
			step.effect.m_move_y += 46;
			step.manager.add_effect(is_spell ? EffectType::METEOR_STRIKE_SMOKE : EffectType::METEOR_IMPACT, step.effect.m_move_x, step.effect.m_move_y, 0, 0, 0, 0);
		}
	}

	static void update_meteor_impact(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else if (step.effect.m_frame >= 0)
		{
			step.effect.m_move_x += (rand() % 3) - 1;
			step.effect.m_move_y += (rand() % 3) - 1;
		}
	}

	static void update_rising_fire(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else if (step.effect.m_frame >= 0)
		{
			step.effect.m_move_x += (rand() % 3) - 1;
			step.effect.m_move_y -= 4 + (rand() % 2);
		}
	}

	static void update_worm_bite(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else if (step.effect.m_frame == 11)
		{
			step.game->m_Camera.set_camera_shaking_effect(step.effect.m_value1, 2);
		}
	}

	static void update_blizzard_projectile(effect_step& step)
	{
		fly(step, step.effect.m_dest_x, step.effect.m_dest_y, 50);
		scatter_box(step, EffectType::BLIZZARD_VARIANT_2, 1, 30, 30, 0);
		scatter_box(step, EffectType::SPARKLE_SMALL, 1, 20, 20, 0);
		if (reached(step, step.effect.m_dest_x, step.effect.m_dest_y))
		{
			step.manager.add_effect(EffectType::BLIZZARD_VARIANT_3, step.effect.m_move_x/* + (rand() % 30) - 15*/, step.effect.m_move_y/* + (rand() % 30) - 15*/, 0, 0, 0, 0);
			end_effect(step);
		}
	}

	static void update_storm_blade(effect_step& step)
	{
		fly(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32, 10);
		end_after_last_frame(step);
	}

	/// <summary>A bolt that leaves trail small bursts a step and explodes at its destination.</summary>
	static void update_bolt(effect_step& step, int trail, EffectType explosion)
	{
		fly(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32, 50);
		leave_trail(step, EffectType::BURST_SMALL, trail, 20);
		if (reached(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32))
		{
			start_at_target(step, explosion, 0, 0, 0, 0);
			end_effect(step);
		}
	}

	/// <summary>A fire strike that bursts into four explosions at its destination.</summary>
	static void update_fire_strike(effect_step& step, EffectType centre, EffectType others)
	{
		fly(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32, 50);
		if (reached(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32))
		{
			strike_around_target(step, centre, others, -7, -5, -3);
			end_effect(step);
		}
	}

	static void update_lightning(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			start_at_target(step, EffectType::LIGHTNING_ARROW_EXPLOSION, 0, 0, 0, 0);
			end_effect(step);
		}
		else
		{
			step.effect.m_render_x = 5 - (rand() % 10);
			step.effect.m_render_y = 5 - (rand() % 10);
		}
	}

	static void update_chill_wind(effect_step& step)
	{
		strike_around_target(step, EffectType::CHILL_WIND_IMPACT, EffectType::CHILL_WIND_IMPACT, -10, -6, -3);
		end_effect(step);
	}

	static void update_triple_energy_bolt(effect_step& step)
	{
		step.manager.add_effect(EffectType::ENERGY_BOLT_FLYING, step.effect.m_x, step.effect.m_y,
			step.effect.m_dest_x - 1, step.effect.m_dest_y - 1, 0, 0);
		step.manager.add_effect(EffectType::ENERGY_BOLT_FLYING, step.effect.m_x, step.effect.m_y,
			step.effect.m_dest_x + 1, step.effect.m_dest_y - 1, 0, 0);
		step.manager.add_effect(EffectType::ENERGY_BOLT_FLYING, step.effect.m_x, step.effect.m_y,
			step.effect.m_dest_x + 1, step.effect.m_dest_y + 1, 0, 0);
		leave_trail(step, EffectType::BURST_SMALL, 1, 20);
		measure_target(step);
		play_target_sound_wide(step);
		start_at_target(step, EffectType::MAGIC_MISSILE_EXPLOSION, 0, 0, 0, 0);
		end_effect(step);
	}

	static void update_mass_lightning_arrow(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else
		{
			step.manager.add_effect(EffectType::LIGHTNING_ARROW_FLYING, step.effect.m_x, step.effect.m_y,
				step.effect.m_dest_x, step.effect.m_dest_y, 0, 0);
			measure_target(step);
			play_target_sound_wide(step);
		}
	}

	/// <summary>Drops count small pieces of ice round the destination, each starting one frame after the one before.</summary>
	static void drop_small_ice(effect_step& step, int count)
	{
		for (int x = 0; x < count; x++)
			step.manager.add_effect(static_cast<EffectType>(45 + (rand() % 2)), step.effect.m_dest_x * 32 + (rand() % 100) - 50 + 10, step.effect.m_dest_y * 32 + (rand() % 90) - 45, 0, 0, -1 * x - 1 - 10, 0);
	}

	static void update_ice_strike(effect_step& step)
	{
		start_at_target(step, EffectType::ICE_STRIKE_VARIANT_1, 0, 0, 0, 0);
		for (int x = 0; x < 14; x++)
		{
			constexpr EffectType ice_variants[] = { EffectType::ICE_STRIKE_VARIANT_1, EffectType::ICE_STRIKE_VARIANT_2, EffectType::ICE_STRIKE_VARIANT_3 };
			step.manager.add_effect(ice_variants[rand() % 3], step.effect.m_dest_x * 32 + (rand() % 100) - 50 + 10, step.effect.m_dest_y * 32 + (rand() % 90) - 45, 0, 0, -1 * x - 1, 0);
		}
		drop_small_ice(step, 6);
		end_effect(step);
	}

	static void update_energy_strike(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else
		{
			step.manager.add_effect(EffectType::PROJECTILE_GENERIC, step.effect.m_x, step.effect.m_y,
				step.effect.m_dest_x * 32 + 50 - (rand() % 100), step.effect.m_dest_y * 32 + 50 - (rand() % 100), 0, 0);
			measure_target(step);
			play_target_sound(step);
		}
	}

	static void update_mass_chill_wind(effect_step& step)
	{
		strike_around_target(step, EffectType::MASS_CHILL_WIND, EffectType::MASS_CHILL_WIND, -10, -6, -3);
		for (int n = 0; n < 4; n++)
			step.manager.add_effect(EffectType::MASS_CHILL_WIND, step.effect.m_dest_x * 32 + (rand() % 100) - 50, step.effect.m_dest_y * 32 + (rand() % 70) - 35, 0, 0, -1 * (rand() % 10), 0);
		end_effect(step);
	}

	static void update_mass_worm_bite(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			start_at_target(step, EffectType::WORM_BITE, 0, 0, 0, 0); // testcode 0111 18
			end_effect(step);
		}
	}

	static void update_bloody_shock_wave(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else if ((step.effect.m_frame % 2) == 0)
		{
			step.manager.add_effect(EffectType::BLOODY_SHOCK_STRIKE, step.effect.m_x, step.effect.m_y,
				step.effect.m_dest_x * 32 + 30 - (rand() % 60), step.effect.m_dest_y * 32 + 30 - (rand() % 60), 0, 0);
			measure_target(step);
			play_target_sound(step);
		}
	}

	static void update_mass_ice_strike(effect_step& step)
	{
		start_at_target(step, EffectType::ICE_STRIKE_VARIANT_4, 0, 0, 0, 0);
		for (int n = 0; n < 8; n++)
			step.manager.add_effect(EffectType::ICE_STRIKE_VARIANT_4, step.effect.m_dest_x * 32 + (rand() % 110) - 55 + 10, step.effect.m_dest_y * 32 + (rand() % 100) - 50, 0, 0, -1 * (rand() % 3), 0);
		for (int x = 0; x < 16; x++)
			step.manager.add_effect(EffectType::ICE_STRIKE_VARIANT_4, step.effect.m_dest_x * 32 + (rand() % 110) - 55 + 10, step.effect.m_dest_y * 32 + (rand() % 100) - 50, 0, 0, -1 * x - 1, 0);
		drop_small_ice(step, 8);
		end_effect(step);
	}

	static void update_lightning_strike(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else
		{
			step.manager.add_effect(EffectType::LIGHTNING_BOLT, step.effect.m_x, step.effect.m_y,
				step.effect.m_dest_x + (rand() % 3) - 1, step.effect.m_dest_y + (rand() % 3) - 1, 0, 0);
			measure_target(step);
			play_target_sound(step);
		}
	}

	/// <summary>Leaves auras round the destination every step of its flight; none when it arrives.</summary>
	static void update_mass_magic_missile(effect_step& step)
	{
		fly(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32, 50);
		leave_trail(step, EffectType::BURST_SMALL, 1, 20);
		if (reached(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32))
		{
			end_effect(step);
		}
		else
		{
			start_at_target(step, EffectType::MASS_MAGIC_MISSILE_AURA1, 22, -15, -7, 1);
			start_at_target(step, EffectType::MASS_MAGIC_MISSILE_AURA2, -22, -7, -7, 1);
			start_at_target(step, EffectType::MASS_MAGIC_MISSILE_AURA2, 30, -22, -5, 1);
			start_at_target(step, EffectType::MASS_MAGIC_MISSILE_AURA2, 12, 22, -3, 1);
		}
	}

	static void update_blizzard(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else
		{
			step.manager.add_effect(EffectType::BLIZZARD_PROJECTILE, step.effect.m_x, step.effect.m_y,
				step.effect.m_dest_x * 32 + (rand() % 120) - 60, step.effect.m_dest_y * 32 + (rand() % 120) - 60, 0, 0);
			measure_target(step);
			play_target_sound(step);
		}
	}

	/// <summary>The wave's sound plays as if 10 tiles nearer than its destination.</summary>
	static void update_earth_shock_wave(effect_step& step)
	{
		fly(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32, 40);
		scatter_box(step, EffectType::EARTH_SHOCK_WAVE_PARTICLE, 1, 30, 30, 1);
		scatter_box(step, EffectType::EARTH_SHOCK_WAVE_PARTICLE, 1, 20, 20, 0);
		if (step.effect.m_frame >= step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else
		{
			short abs_x = abs(((step.game->m_Camera.get_x() / 32) + VIEW_CENTER_TILE_X()) - step.effect.m_dest_x);
			short abs_y = abs(((step.game->m_Camera.get_y() / 32) + VIEW_CENTER_TILE_Y()) - step.effect.m_dest_y);
			if (abs_x > abs_y) step.dist = abs_x - 10;
			else step.dist = abs_y - 10;
			play_target_sound(step);
		}
	}

	/// <summary>Starts an effect x, y pixels from where this one started.</summary>
	static void start_near_source(effect_step& step, EffectType type, int x, int y)
	{
		step.manager.add_effect(type, step.effect.m_x + x, step.effect.m_y + y, 0, 0, 0, 0);
	}

	/// <summary>Starts the next falling star at a random place in the view.</summary>
	static void start_next_star(effect_step& step, EffectType type)
	{
		step.manager.add_effect(type, (rand() % (LOGICAL_WIDTH() / 4)) + LOGICAL_WIDTH() / 2, (rand() % (LOGICAL_HEIGHT() / 4)) + LOGICAL_HEIGHT() / 2, 0, 0, 0, 1);
	}

	/// <summary>A fallen star's fire and cracks.</summary>
	static void crack_ground(effect_step& step, int fire_x)
	{
		start_near_source(step, EffectType::EXPLOSION_FIRE_APOCALYPSE, fire_x, 120);
		start_near_source(step, EffectType::CRACK_OBLIQUE, -10, 70);
		start_near_source(step, EffectType::CRACK_HORIZONTAL, -10, 75);
	}

	static void update_first_star(effect_step& step)
	{
		if (step.effect.m_frame >= step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else
		{
			crack_ground(step, 40);
			start_near_source(step, EffectType::STEAMS_SMOKE, -7, 27);
			start_next_star(step, EffectType::SHOTSTAR_FALL_2);
			start_next_star(step, EffectType::SHOTSTAR_FALL_3);
			end_effect(step);
		}
	}

	static void update_second_star(effect_step& step)
	{
		if (step.effect.m_frame >= step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else
		{
			crack_ground(step, 110);
			start_next_star(step, EffectType::SHOTSTAR_FALL_3);
			end_effect(step);
		}
	}

	static void update_third_star(effect_step& step)
	{
		if (step.effect.m_frame >= step.effect.m_max_frame)
		{
			end_effect(step);
		}
		else
		{
			crack_ground(step, 65);
			start_near_source(step, EffectType::STEAMS_SMOKE, -7, 27);
			end_effect(step);
		}
	}

	/// <summary>Flies to the destination tile but arrives 40 pixels above it, and bursts on its first other step.</summary>
	static void update_salmon_burst(effect_step& step)
	{
		fly(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32, 50);
		if (reached(step, step.effect.m_dest_x * 32, step.effect.m_dest_y * 32 - 40))
		{
			end_effect(step);
		}
		else
		{
			start_at_target(step, EffectType::SALMON_BURST_IMPACT, 0, 0, 0, 1);
			start_at_target(step, EffectType::SALMON_BURST_IMPACT, -30, -15, -7, 1);
			start_at_target(step, EffectType::SALMON_BURST_IMPACT, -35, -30, -5, 1);
			start_at_target(step, EffectType::SALMON_BURST_IMPACT, 20, 30, -3, 1);
			end_effect(step);
		}
	}

	/// <summary>Advances one effect by a step, by type.</summary>
	/// <tags>visual effects, animation</tags>
	static void update_effect(effect_step& step)
	{
		switch (step.effect.m_type) {
		case EffectType::NORMAL_HIT: update_normal_hit(step); break; // coup normal
		case EffectType::ARROW_FLYING: fly_above_target(step, 70); break; // (Arrow missing target ?)
		case EffectType::GOLD_DROP: // Gold Drop ,33,69,70
		case EffectType::IMPACT_EFFECT:
		case EffectType::LIGHT_EFFECT_1:
		case EffectType::LIGHT_EFFECT_2: end_after_last_frame(step); break;
		case EffectType::FIREBALL_EXPLOSION:
		case EffectType::MASS_FIRE_STRIKE_CALLER1:
		case EffectType::MASS_FIRE_STRIKE_CALLER3: // Fire Explosion
		case EffectType::SALMON_BURST_IMPACT: update_fire_explosion(step); break;
		case EffectType::ENERGY_BOLT_EXPLOSION: update_burst_explosion(step, 5, 5); break; // Lightning Bolt Burst
		case EffectType::MAGIC_MISSILE_EXPLOSION: update_burst_explosion(step, 3, 5); break; // Magic Missile Burst
		case EffectType::BURST_MEDIUM: // Burst Type 2
		case EffectType::BURST_SMALL_GRENADE: update_falling_burst(step); break; // Burst Type 3
		case EffectType::LIGHTNING_ARROW_EXPLOSION: update_burst_explosion(step, 11, 20); break; // Lightning Arrow Burst
		case EffectType::BURST_LARGE: update_large_burst(step); break; // Burst Type 4
		case EffectType::BUBBLES_DRUNK: update_bubbles(step); break; // Bulles druncncity
		case EffectType::PROJECTILE_GENERIC: update_generic_projectile(step); break;
		case EffectType::ICE_STORM: update_ice_storm(step); break; // Ice-Storm
		case EffectType::CRITICAL_STRIKE_1: // Critical strike with a weapon
		case EffectType::CRITICAL_STRIKE_2:
		case EffectType::CRITICAL_STRIKE_3:
		case EffectType::CRITICAL_STRIKE_4:
		case EffectType::CRITICAL_STRIKE_5:
		case EffectType::CRITICAL_STRIKE_6:
		case EffectType::CRITICAL_STRIKE_7:
		case EffectType::CRITICAL_STRIKE_8: update_critical_strike(step); break; // Critical strike with a weapon
		case EffectType::BLOODY_SHOCK_STRIKE: update_bloody_shock_strike(step); break;
		case EffectType::CHILL_WIND_IMPACT:
		case EffectType::MASS_CHILL_WIND: update_chill_wind_impact(step); break;
		case EffectType::ICE_STRIKE_VARIANT_1: //Large Type 1, 2, 3, 4
		case EffectType::ICE_STRIKE_VARIANT_2:
		case EffectType::ICE_STRIKE_VARIANT_3:
		case EffectType::ICE_STRIKE_VARIANT_4:
		case EffectType::ICE_STRIKE_VARIANT_5: // Small Type 1, 2
		case EffectType::ICE_STRIKE_VARIANT_6: update_ice_strike_piece(step); break;
		case EffectType::BLIZZARD_VARIANT_1: // Blizzard
		case EffectType::BLIZZARD_VARIANT_2:
		case EffectType::BLIZZARD_VARIANT_3: update_blizzard_piece(step); break;
		case EffectType::METEOR_FLYING:
		case EffectType::METEOR_STRIKE_DESCENDING: update_meteor(step); break; // Meteor-Strike
		case EffectType::METEOR_IMPACT:
		case EffectType::METEOR_STRIKE_SMOKE: update_meteor_impact(step); break;
		case EffectType::MS_CRUSADE_CASTING: // Building fire after MS (crusade) 65 & 67
		case EffectType::CHIMNEY_SMOKE: update_rising_fire(step); break;
		case EffectType::MS_CRUSADE_EXPLOSION:
		case EffectType::EXPLOSION_FIRE_APOCALYPSE:
		case EffectType::CRACK_OBLIQUE:
		case EffectType::CRACK_HORIZONTAL:
		case EffectType::STEAMS_SMOKE: end_after_last_frame(step); break;
		case EffectType::WORM_BITE: update_worm_bite(step); break;
		case EffectType::BLIZZARD_PROJECTILE: update_blizzard_projectile(step); break;
		case EffectType::STORM_BLADE: update_storm_blade(step); break; // Snoopy: Added StromBlade
		case EffectType::MAGIC_MISSILE_FLYING: update_bolt(step, 1, EffectType::MAGIC_MISSILE_EXPLOSION); break; // Magic Missile
		case EffectType::ENERGY_BOLT_FLYING: update_bolt(step, 2, EffectType::ENERGY_BOLT_EXPLOSION); break; // Enegy-Bolt
		case EffectType::FIRE_BALL_FLYING: update_bolt(step, 0, EffectType::FIREBALL_EXPLOSION); break; // Fire Ball
		case EffectType::FIRE_STRIKE_FLYING: update_fire_strike(step, EffectType::FIREBALL_EXPLOSION, EffectType::FIREBALL_EXPLOSION); break; // Fire Strike
		case EffectType::LIGHTNING_ARROW_FLYING: update_bolt(step, 3, EffectType::LIGHTNING_ARROW_EXPLOSION); break; // Lightning Arrow
		case EffectType::LIGHTNING: // Lightning
		case EffectType::LIGHTNING_BOLT: update_lightning(step); break; // Lightning-Bolt
		case EffectType::CHILL_WIND: update_chill_wind(step); break; // Chill-Wind
		case EffectType::TRIPLE_ENERGY_BOLT: update_triple_energy_bolt(step); break; // Triple-Energy-Bolt
		case EffectType::MASS_LIGHTNING_ARROW: update_mass_lightning_arrow(step); break; // Mass-Lightning-Arrow
		case EffectType::ICE_STRIKE: update_ice_strike(step); break; // Ice-Strike
		case EffectType::ENERGY_STRIKE: update_energy_strike(step); break; // Energy-Strike
		case EffectType::MASS_FIRE_STRIKE_FLYING: update_fire_strike(step, EffectType::MASS_FIRE_STRIKE_CALLER1, EffectType::MASS_FIRE_STRIKE_CALLER3); break; // Mass-Fire-Strike
		case EffectType::MASS_CHILL_WIND_SPELL: update_mass_chill_wind(step); break; // Mass-Chill-Wind Chill-Wind
		case EffectType::WORM_BITE_MASS: update_mass_worm_bite(step); break; // worm-bite
		case EffectType::BLOODY_SHOCK_WAVE: update_bloody_shock_wave(step); break; // Bloody-Shock-Wave
		case EffectType::MASS_ICE_STRIKE: update_mass_ice_strike(step); break; // Mass-Ice-Strike
		case EffectType::LIGHTNING_STRIKE: update_lightning_strike(step); break; // Lightning-Strike
		case EffectType::MASS_MAGIC_MISSILE_FLYING: update_mass_magic_missile(step); break; // Mass-Magic-Missile
		case EffectType::BLIZZARD: update_blizzard(step); break; // Blizzard
		case EffectType::EARTH_SHOCK_WAVE: update_earth_shock_wave(step); break; // Earth-Shock-Wave
		case EffectType::SHOTSTAR_FALL_1: update_first_star(step); break;
		case EffectType::SHOTSTAR_FALL_2: update_second_star(step); break;
		case EffectType::SHOTSTAR_FALL_3: update_third_star(step); break;
		case EffectType::GATE_ROUND: fly_above_target(step, 10); break; // Gate round
		case EffectType::SALMON_BURST: update_salmon_burst(step); break; // Salmon burst (effect11s)
		case EffectType::BURST_SMALL:
		case EffectType::FOOTPRINT:
		case EffectType::RED_CLOUD_PARTICLES:
		case EffectType::IMPACT_BURST:
		case EffectType::FOOTPRINT_RAIN:
		case EffectType::MASS_MAGIC_MISSILE_AURA1:
		case EffectType::MASS_MAGIC_MISSILE_AURA2:
		case EffectType::SMOKE_DUST:
		case EffectType::SPARKLE_SMALL:
		case EffectType::PROTECTION_RING:
		case EffectType::HOLD_TWIST:
		case EffectType::STAR_TWINKLE:
		case EffectType::UNUSED_55:
		case EffectType::BUFF_EFFECT_LIGHT:
		case EffectType::FIRE_AURA_GROUND:
		case EffectType::FIRE_EXPLOSION_CRUSADE:
		case EffectType::METEOR_STRIKE_GROUND_FIRE:
		case EffectType::METEOR_STRIKE_EXPLOSION:
		case EffectType::WHITE_HALO:
		case EffectType::MS_FIRE_SMOKE:
		case EffectType::BLIZZARD_IMPACT:
		case EffectType::AURA_EFFECT_1:
		case EffectType::AURA_EFFECT_2:
		case EffectType::ICE_GOLEM_EFFECT_1:
		case EffectType::ICE_GOLEM_EFFECT_2:
		case EffectType::ICE_GOLEM_EFFECT_3:
		case EffectType::EARTH_SHOCK_WAVE_PARTICLE:
		case EffectType::GATE_APOCALYPSE:
		case EffectType::HEAL:
		case EffectType::CREATE_FOOD:
		case EffectType::STAMINA_DRAIN:
		case EffectType::RECALL:
		case EffectType::DEFENSE_SHIELD:
		case EffectType::GREAT_HEAL:
		case EffectType::UNUSED_122:
		case EffectType::STAMINA_RECOVERY: // Stamina Rec
		case EffectType::PROTECT_FROM_NM:
		case EffectType::HOLD_PERSON:
		case EffectType::POSSESSION:
		case EffectType::POISON:
		case EffectType::GREAT_STAMINA_RECOVERY: // Gr Stamina Rec
		case EffectType::SUMMON_CREATURE:
		case EffectType::INVISIBILITY:
		case EffectType::PROTECT_FROM_MAGIC:
		case EffectType::DETECT_INVISIBILITY:
		case EffectType::PARALYZE:
		case EffectType::CURE:
		case EffectType::CONFUSE_LANGUAGE:
		case EffectType::GREAT_DEFENSE_SHIELD:
		case EffectType::BERSERK: // Berserk : Cirlcle 6 magic
		case EffectType::POLYMORPH: // Polymorph
		case EffectType::MASS_POISON:
		case EffectType::CONFUSION:
		case EffectType::ABSOLUTE_MAGIC_PROTECTION:
		case EffectType::ARMOR_BREAK:
		case EffectType::MASS_CONFUSION:
		case EffectType::CANCELLATION:
		case EffectType::ILLUSION_MOVEMENT:
		case EffectType::ILLUSION:
		case EffectType::INHIBITION_CASTING:
		case EffectType::MAGIC_DRAIN: // EP's Magic Drain
		case EffectType::MASS_ILLUSION:
		case EffectType::ICE_RAIN_VARIANT_1:
		case EffectType::ICE_RAIN_VARIANT_2:
		case EffectType::RESURRECTION:
		case EffectType::MASS_ILLUSION_MOVEMENT:
		case EffectType::MAGE_HERO_SET: // Mage hero effect
		case EffectType::WAR_HERO_SET: // War hero effect
		case EffectType::MASS_MM_AURA_CASTER: end_after_last_frame(step); break; // Snoopy: Moved for new spells: Caster aura for Mass MagicMissile
		}
	}
}

void effect_manager::update_effects_impl()
{
	int i;
	uint32_t time;

	time = m_game->m_cur_time;
	time += m_game->m_map_data->m_frame_adjust_time;
	for (i = 0; i < game_limits::max_effects; i++)
		if (m_effect_list[i] != 0) {
			if ((time - m_effect_list[i]->m_time) > m_effect_list[i]->m_frame_time)
			{
				m_effect_list[i]->m_time = time;
				m_effect_list[i]->m_frame++;

				m_effect_list[i]->m_move_x2 = m_effect_list[i]->m_move_x;
				m_effect_list[i]->m_move_y2 = m_effect_list[i]->m_move_y;
				hb::client::effect_update::effect_step step{ *this, m_game, m_effect_list[i], *m_effect_list[i] };
				hb::client::effect_update::update_effect(step);
			}
		}

}
