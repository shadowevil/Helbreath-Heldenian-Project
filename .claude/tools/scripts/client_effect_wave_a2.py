"""HH-0405, second part: effect_update and spell_aoe become a switch of short calls to named functions.

client_effect_wave_a2.py <base> --dry-run | --verify | --apply
Pure moves: the new text of each function is held here, the labels and the rest of each file are taken from the base commit.
--apply guards the files with bak.py first.
"""
import difflib
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
C = ROOT / 'sources' / 'client'
base, mode = sys.argv[1], sys.argv[2]
assert len(sys.argv) == 3 and mode in ('--dry-run', '--verify', '--apply')


def head(f):
    return subprocess.run(['git', '-C', str(ROOT), 'cat-file', 'blob', base + ':sources/client/' + f], capture_output=True, check=True).stdout.replace(b'\r\n', b'\n').decode('utf-8')


NEW = {}

# effect_update.cpp
HELPERS = r'''namespace hb::client::effect_update
{
	/// <summary>One update step of an effect: its slot in the list and the distance the effect sounds share.</summary>
	/// <tags>visual effects, animation</tags>
	/// <remarks>dist outlives a step: TRIPLE_ENERGY_BOLT plays at the distance the last measured effect left in it.</remarks>
	struct effect_step
	{
		effect_manager& manager;
		CGame* game;
		CEffect*& slot;
		CEffect& effect;
		short& dist;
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

	static void update_meteor(effect_step& step)
	{
		if (step.effect.m_frame > step.effect.m_max_frame)
		{
			step.manager.add_effect(EffectType::FIRE_AURA_GROUND, step.effect.m_move_x, step.effect.m_move_y, 0, 0, 0, 0);
			step.manager.add_effect(EffectType::FIRE_EXPLOSION_CRUSADE, step.effect.m_move_x, step.effect.m_move_y, 0, 0, 0, 0);
			burst(step, EffectType::BURST_LARGE, 5, 5);
			end_effect(step);
		}
		else if (step.effect.m_frame >= 0)
		{
			step.effect.m_move_x -= 30;
			step.effect.m_move_y += 46;
			step.manager.add_effect(EffectType::METEOR_IMPACT, step.effect.m_move_x, step.effect.m_move_y, 0, 0, 0, 0);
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
@CASES@		}
	}
}

'''
E = 'EffectType::'
CALLS = {
    'NORMAL_HIT': 'update_normal_hit(step)', 'ARROW_FLYING': 'fly_above_target(step, 70)', 'GOLD_DROP': 'end_after_last_frame(step)',
    'FIREBALL_EXPLOSION': 'update_fire_explosion(step)', 'ENERGY_BOLT_EXPLOSION': 'update_burst_explosion(step, 5, 5)',
    'MAGIC_MISSILE_EXPLOSION': 'update_burst_explosion(step, 3, 5)', 'BURST_MEDIUM': 'update_falling_burst(step)',
    'LIGHTNING_ARROW_EXPLOSION': 'update_burst_explosion(step, 11, 20)', 'BURST_LARGE': 'update_large_burst(step)', 'BUBBLES_DRUNK': 'update_bubbles(step)',
    'PROJECTILE_GENERIC': 'update_generic_projectile(step)', 'ICE_STORM': 'update_ice_storm(step)', 'CRITICAL_STRIKE_1': 'update_critical_strike(step)',
    'BLOODY_SHOCK_STRIKE': 'update_bloody_shock_strike(step)', 'CHILL_WIND_IMPACT': 'update_chill_wind_impact(step)',
    'ICE_STRIKE_VARIANT_1': 'update_ice_strike_piece(step)', 'BLIZZARD_VARIANT_1': 'update_blizzard_piece(step)', 'METEOR_FLYING': 'update_meteor(step)',
    'METEOR_IMPACT': 'update_meteor_impact(step)', 'MS_CRUSADE_CASTING': 'update_rising_fire(step)', 'MS_CRUSADE_EXPLOSION': 'end_after_last_frame(step)',
    'WORM_BITE': 'update_worm_bite(step)', 'BLIZZARD_PROJECTILE': 'update_blizzard_projectile(step)', 'STORM_BLADE': 'update_storm_blade(step)',
    'MAGIC_MISSILE_FLYING': 'update_bolt(step, 1, %sMAGIC_MISSILE_EXPLOSION)' % E, 'ENERGY_BOLT_FLYING': 'update_bolt(step, 2, %sENERGY_BOLT_EXPLOSION)' % E,
    'FIRE_BALL_FLYING': 'update_bolt(step, 0, %sFIREBALL_EXPLOSION)' % E, 'FIRE_STRIKE_FLYING': 'update_fire_strike(step, %sFIREBALL_EXPLOSION, %sFIREBALL_EXPLOSION)' % (E, E),
    'LIGHTNING_ARROW_FLYING': 'update_bolt(step, 3, %sLIGHTNING_ARROW_EXPLOSION)' % E, 'LIGHTNING': 'update_lightning(step)', 'CHILL_WIND': 'update_chill_wind(step)',
    'TRIPLE_ENERGY_BOLT': 'update_triple_energy_bolt(step)', 'MASS_LIGHTNING_ARROW': 'update_mass_lightning_arrow(step)', 'ICE_STRIKE': 'update_ice_strike(step)',
    'ENERGY_STRIKE': 'update_energy_strike(step)', 'MASS_FIRE_STRIKE_FLYING': 'update_fire_strike(step, %sMASS_FIRE_STRIKE_CALLER1, %sMASS_FIRE_STRIKE_CALLER3)' % (E, E),
    'MASS_CHILL_WIND_SPELL': 'update_mass_chill_wind(step)', 'WORM_BITE_MASS': 'update_mass_worm_bite(step)', 'BLOODY_SHOCK_WAVE': 'update_bloody_shock_wave(step)',
    'MASS_ICE_STRIKE': 'update_mass_ice_strike(step)', 'LIGHTNING_STRIKE': 'update_lightning_strike(step)', 'MASS_MAGIC_MISSILE_FLYING': 'update_mass_magic_missile(step)',
    'BLIZZARD': 'update_blizzard(step)', 'EARTH_SHOCK_WAVE': 'update_earth_shock_wave(step)', 'SHOTSTAR_FALL_1': 'update_first_star(step)',
    'SHOTSTAR_FALL_2': 'update_second_star(step)', 'SHOTSTAR_FALL_3': 'update_third_star(step)', 'GATE_ROUND': 'fly_above_target(step, 10)',
    'SALMON_BURST': 'update_salmon_burst(step)', 'BURST_SMALL': 'end_after_last_frame(step)',
}
old = head('effect_update.cpp')
sw = old.index('\t\t\t\tswitch (m_effect_list[i]->m_type) {\n')
fn = old.index('void effect_manager::update_effects_impl()\n')
out, group, prev = [], None, 'break;'
seen = set()
for l in old[sw:].split('\n')[1:]:
    m = re.match(r'\t\t\t\tcase EffectType::(\w+):\s*(//.*)?$', l)
    if m:
        if prev == 'break;':
            if group:
                out.append(group)
            group = []
        group.append((m.group(1), (m.group(2) or '').strip()))
    if l.strip():
        prev = l.strip()
out.append(group)
text = ''
for g in out:
    first = g[0][0]
    seen.add(first)
    for k, (label, note) in enumerate(g):
        last = k == len(g) - 1
        text += '\t\tcase EffectType::%s:%s%s\n' % (label, ' %s; break;' % CALLS[first] if last else '', ' ' + note if len(note) > 2 else '')
assert seen == set(CALLS), seen ^ set(CALLS)
NEW['effect_update.cpp'] = old[:fn] + HELPERS.replace('@CASES@', text) + '''void effect_manager::update_effects_impl()
{
	int i;
	uint32_t time;

	short dist;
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
				hb::client::effect_update::effect_step step{ *this, m_game, m_effect_list[i], *m_effect_list[i], dist };
				hb::client::effect_update::update_effect(step);
			}
		}

}
'''

# spell_aoe.cpp
old = head('spell_aoe.cpp')
i = old.index('int SpellAoE::calculate_tiles(')
NEW['spell_aoe.cpp'] = old[:i] + '''/// <summary>One spell cast and the list its tiles go to.</summary>
/// <tags>spell area, targeting overlay</tags>
struct spell_cast
{
	const spell_aoe_params& params;
	int casterX, casterY;
	int targetX, targetY;
	int radiusX, radiusY;
	spell_aoe_tile* outTiles;
	int outMax;
};

/// <summary>Linear spells: Bresenham line (steps 2-9) with cross pattern, plus a rectangular area at the destination point.</summary>
static int linear_tiles(const spell_cast& cast)
{
	int count = 0;
	for (int i = 2; i < 10; i++) {
		int err = 0;
		int tX, tY;
		hb::shared::geometry::GetPoint2(cast.casterX, cast.casterY, cast.targetX, cast.targetY, &tX, &tY, &err, i);

		count = add_unique(cast.outTiles, count, cast.outMax, tX, tY);
		count = add_unique(cast.outTiles, count, cast.outMax, tX - 1, tY);
		count = add_unique(cast.outTiles, count, cast.outMax, tX + 1, tY);
		count = add_unique(cast.outTiles, count, cast.outMax, tX, tY - 1);
		count = add_unique(cast.outTiles, count, cast.outMax, tX, tY + 1);

		if ((std::abs(tX - cast.targetX) <= 1) && (std::abs(tY - cast.targetY) <= 1)) break;
	}

	// Area at destination (server uses m_value_2 for X, m_value_3 for Y)
	if (cast.radiusX > 0 || cast.radiusY > 0) {
		count = add_area(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY, cast.radiusX, cast.radiusY);
	}

	count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY);
	return count;
}

/// <summary>Area spells with center damage: rectangular AoE + center hit.</summary>
/// <remarks>Server: center tile gets m_value_4/5/6, area gets m_sValue7/8/9.</remarks>
static int centered_area_tiles(const spell_cast& cast)
{
	int count = 0;
	count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY);
	if (cast.radiusX > 0 || cast.radiusY > 0) {
		count = add_area(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY, cast.radiusX, cast.radiusY);
	}
	return count;
}

/// <summary>Area spells without center damage (no-spot) and area confusion: the area, or the target tile when it has none.</summary>
static int area_tiles(const spell_cast& cast)
{
	int count = 0;
	if (cast.radiusX > 0 || cast.radiusY > 0) {
		count = add_area(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY, cast.radiusX, cast.radiusY);
	} else {
		// Fallback: at least show the target tile
		count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY);
	}
	return count;
}

/// <summary>The target tile alone.</summary>
static int target_tile(const spell_cast& cast)
{
	return add_unique(cast.outTiles, 0, cast.outMax, cast.targetX, cast.targetY);
}

/// <summary>Wall type: perpendicular to the caster to target direction.</summary>
static int wall_tiles(const spell_cast& cast, int dynRadius)
{
	int count = 0;
	int dir = get_move_dir(cast.casterX, cast.casterY, cast.targetX, cast.targetY);
	int rx, ry;
	get_wall_offset(dir, rx, ry);

	count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX, cast.targetY);

	for (int i = 1; i <= dynRadius; i++) {
		count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX + i * rx, cast.targetY + i * ry);
		count = add_unique(cast.outTiles, count, cast.outMax, cast.targetX - i * rx, cast.targetY - i * ry);
	}
	return count;
}

/// <summary>CREATE_DYNAMIC (Firewall, Firefield, Spikefield, Poison Cloud): the pattern depends on m_sValue11, 1=wall, 2=field.</summary>
static int dynamic_tiles(const spell_cast& cast)
{
	int dynRadius = cast.params.m_dynamic_radius;
	if (dynRadius <= 0) dynRadius = 1;

	switch (cast.params.m_dynamic_pattern)
	{
	case 1: return wall_tiles(cast, dynRadius);
	case 2: return add_area(cast.outTiles, 0, cast.outMax, cast.targetX, cast.targetY, dynRadius, dynRadius);
	default: return target_tile(cast); // Single tile (e.g., Ice Storm)
	}
}

int SpellAoE::calculate_tiles(const spell_aoe_params& params,
	int casterX, int casterY,
	int targetX, int targetY,
	spell_aoe_tile* outTiles, int outMax)
{
	const spell_cast cast{ params, casterX, casterY, targetX, targetY, params.m_aoe_radius_x, params.m_aoe_radius_y, outTiles, outMax };

	switch (params.m_magic_type)
	{
	case hb::shared::magic::DamageLinear:
	case hb::shared::magic::IceLinear:
	case hb::shared::magic::DamageLinearSpDown:
		return linear_tiles(cast);

	case hb::shared::magic::DamageArea:
	case hb::shared::magic::SpDownArea:
	case hb::shared::magic::SpUpArea:
	case hb::shared::magic::Tremor:
	case hb::shared::magic::Ice:
		return centered_area_tiles(cast);

	case hb::shared::magic::DamageAreaNoSpot:
	case hb::shared::magic::DamageAreaNoSpotSpDown:
	case hb::shared::magic::DamageAreaArmorBreak:
	case hb::shared::magic::Confuse: // Mass Illusion etc.: uses AoE radius, affects area
		return area_tiles(cast);

	case hb::shared::magic::CreateDynamic:
		return dynamic_tiles(cast);

	// Single target spells, and self/utility spells with the target tile as a simple indicator
	case hb::shared::magic::DamageSpot:
	case hb::shared::magic::HpUpSpot:
	case hb::shared::magic::SpDownSpot:
	case hb::shared::magic::SpUpSpot:
	case hb::shared::magic::HoldObject:
	case hb::shared::magic::Possession:
	case hb::shared::magic::Poison:
	case hb::shared::magic::Inhibition:
	case hb::shared::magic::Cancellation:
	case hb::shared::magic::Berserk:
	case hb::shared::magic::Protect:
	case hb::shared::magic::Polymorph:
	case hb::shared::magic::Resurrection:
	case hb::shared::magic::Scan:
	case hb::shared::magic::Invisibility:
	case hb::shared::magic::Teleport:
	case hb::shared::magic::Summon:
	case hb::shared::magic::Create:
		return target_tile(cast);

	default:
		return 0;
	}
}
'''

OUT, state = {}, []
for f, s in NEW.items():
    raw = (C / f).read_bytes()
    crlf = b'\r\n' in raw
    b = s.encode('utf-8')
    OUT[f] = b.replace(b'\n', b'\r\n') if crlf else b
    if mode == '--verify':
        state.append((f, 'same' if raw == OUT[f] else 'DIFFERS'))
    else:
        assert raw.replace(b'\r\n', b'\n') == head(f).encode('utf-8'), 'not at base: ' + f
if mode == '--verify':
    print(state)
    sys.exit(any(x != 'same' for _, x in state))
if mode == '--apply':
    subprocess.run([sys.executable, str(ROOT / '.claude' / 'tools' / 'bak.py'), 'guard', '--force'] + [str(C / f) for f in OUT], check=True)
for f in OUT:
    n = list(difflib.unified_diff(head(f).split('\n'), NEW[f].split('\n'), lineterm='', n=0))
    print('%s: +%d -%d, %d lines' % (f, sum(l.startswith('+') for l in n) - 1, sum(l.startswith('-') for l in n) - 1, NEW[f].count('\n')))
    if mode == '--apply':
        (C / f).write_bytes(OUT[f])
        assert (C / f).read_bytes() == OUT[f]
