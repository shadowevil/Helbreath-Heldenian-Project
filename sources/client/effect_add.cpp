// effect_add.cpp: add_effect implementation

#include "effect_manager.h"
#include "game_constants.h"
#include "game.h"
#include "sprite.h"
#include "effect.h"
#include "global_def.h"
#include "misc.h"
#include "config_manager.h"
#include "audio_manager.h"
#include <iterator>


namespace hb::client::effect_start
{
	/// <summary>An effect being started: its slot, its source and destination, and the distance its sound and shaking use.</summary>
	/// <tags>visual effects, spawn</tags>
	struct effect_spawn
	{
		effect_manager& manager;
		CGame* game;
		CEffect& effect;
		int sX, sY, dX, dY;
		int v1;
		short dist;
	};

	/// <summary>Sets dist to a tile's distance from the view's centre tile: the larger of the two axes.</summary>
	static void measure_tiles(CGame* game, int tile_x, int tile_y, short& dist)
	{
		short abs_x = abs(((game->m_Camera.get_x() / 32) + VIEW_CENTER_TILE_X()) - tile_x);
		short abs_y = abs(((game->m_Camera.get_y() / 32) + VIEW_CENTER_TILE_Y()) - tile_y);
		if (abs_x > abs_y) dist = abs_x;
		else dist = abs_y;
	}

	/// <summary>Sets dist to the source pixel's distance in tiles from the middle of the view.</summary>
	static void measure_pixels(effect_spawn& s)
	{
		short abs_x = abs(LOGICAL_WIDTH() / 2 - (s.sX - s.game->m_Camera.get_x()));
		short abs_y = abs(LOGICAL_HEIGHT() / 2 - (s.sY - s.game->m_Camera.get_y()));
		if (abs_x > abs_y) s.dist = abs_x;
		else s.dist = abs_y;
		s.dist = s.dist / 32;
	}

	/// <summary>Plays an effect sound panned by the source's distance in tiles from the view's centre tile.</summary>
	static void play_tile_panned(effect_spawn& s, int sound)
	{
		long lPan = -(((s.game->m_Camera.get_x() / 32) + VIEW_CENTER_TILE_X()) - s.sX) * LOGICAL_WIDTH();
		audio_manager::get().play_game_sound(sound_type::effect, sound, s.dist, lPan);
	}

	/// <summary>Plays an effect sound panned by the source pixel's distance from the middle of the view.</summary>
	static void play_pixel_panned(effect_spawn& s, int sound)
	{
		long lPan = ((s.sX - s.game->m_Camera.get_x()) - LOGICAL_WIDTH() / 2) * 30;
		audio_manager::get().play_game_sound(sound_type::effect, sound, s.dist, lPan);
	}

	static void shake(effect_spawn& s)
	{
		s.game->m_Camera.set_camera_shaking_effect(s.dist);
	}

	/// <summary>Sets the last frame and the time each frame shows.</summary>
	static void set_frames(effect_spawn& s, int max_frame, int frame_time)
	{
		s.effect.m_max_frame = max_frame;
		s.effect.m_frame_time = frame_time;
	}

	static void move_to_source(effect_spawn& s)
	{
		s.effect.m_move_x = s.sX;
		s.effect.m_move_y = s.sY;
	}

	/// <summary>The effect stands on the source pixel.</summary>
	static void place_on_pixel(effect_spawn& s, int max_frame, int frame_time)
	{
		move_to_source(s);
		set_frames(s, max_frame, frame_time);
	}

	/// <summary>The effect starts height pixels above the source tile and flies along a line.</summary>
	static void place_on_tile(effect_spawn& s, int height, int max_frame, int frame_time)
	{
		s.effect.m_move_x = s.sX * 32;
		s.effect.m_move_y = s.sY * 32 - height;
		s.effect.m_error = 0;
		set_frames(s, max_frame, frame_time);
	}

	static void face_destination(effect_spawn& s)
	{
		s.effect.m_dir = CMisc::calc_direction(s.sX, s.sY, s.dX, s.dY);
	}

	/// <summary>The body height of an owner type, or 0 for a type the height table has no row for.</summary>
	/// <tags>effect offset, attacker height</tags>
	static int body_height(int owner_type)
	{
		if (owner_type < 0 || owner_type >= static_cast<int>(std::size(entity_visual::attacker_height))) return 0;
		return entity_visual::attacker_height[owner_type];
	}

	/// <summary>An arrow: flies facing its destination, with the bow's sound.</summary>
	static void start_arrow(effect_spawn& s)
	{
		place_on_tile(s, body_height(s.v1), 0, 10);
		face_destination(s);
		audio_manager::get().play_game_sound(sound_type::character, 4, s.dist);
	}

	/// <summary>Gold landing: its sound comes from the source tile, not from the destination.</summary>
	static void start_gold_drop(effect_spawn& s)
	{
		s.effect.m_move_x = s.sX * 32;
		s.effect.m_move_y = s.sY * 32;
		set_frames(s, 3, 100);
		measure_tiles(s.game, s.sX, s.sY, s.dist);
		play_tile_panned(s, 12);
	}

	/// <summary>A critical strike: flies facing its destination without a sound.</summary>
	static void start_critical_strike(effect_spawn& s)
	{
		place_on_tile(s, 40, 0, 10);
		face_destination(s);
	}

	/// <summary>A silent projectile at shoulder height.</summary>
	static void start_projectile(effect_spawn& s)
	{
		place_on_tile(s, 40, 0, 20);
	}

	/// <summary>A spell's bolt, with the casting sound.</summary>
	static void start_bolt(effect_spawn& s)
	{
		start_projectile(s);
		play_tile_panned(s, 1);
	}

	/// <summary>A spell's bolt that is drawn facing its destination.</summary>
	static void start_facing_bolt(effect_spawn& s)
	{
		start_projectile(s);
		face_destination(s);
		play_tile_panned(s, 1);
	}

	/// <summary>A projectile that shakes the camera as it starts.</summary>
	static void start_shaking_projectile(effect_spawn& s, int height, int max_frame, int frame_time)
	{
		place_on_tile(s, height, max_frame, frame_time);
		shake(s);
	}

	/// <summary>A lightning bolt from 50 pixels above the caster, with a random bend.</summary>
	static void start_lightning(effect_spawn& s, int max_frame)
	{
		s.effect.m_move_x = s.sX * 32;
		s.effect.m_move_y = s.sY * 32 - 50;
		s.effect.m_error = 0;
		s.effect.m_render_x = 5 - (rand() % 10);
		s.effect.m_render_y = 5 - (rand() % 10);
		set_frames(s, max_frame, 10);
		play_tile_panned(s, 40);
	}

	/// <summary>A spell explosion: sound panned by tile, no shaking.</summary>
	static void start_explosion(effect_spawn& s, int max_frame, int frame_time, int sound)
	{
		place_on_pixel(s, max_frame, frame_time);
		measure_pixels(s);
		play_tile_panned(s, sound);
	}

	static void start_shaking_explosion(effect_spawn& s, int max_frame, int frame_time, int sound)
	{
		start_explosion(s, max_frame, frame_time, sound);
		shake(s);
	}

	/// <summary>An explosion that shakes as if it were twice as far.</summary>
	static void start_mass_explosion(effect_spawn& s, int max_frame, int frame_time)
	{
		start_explosion(s, max_frame, frame_time, 4);
		s.game->m_Camera.set_camera_shaking_effect(s.dist * 2);
	}

	/// <summary>An explosion with the doubled shaking multiplier.</summary>
	static void start_heavy_explosion(effect_spawn& s, int max_frame, int frame_time)
	{
		start_explosion(s, max_frame, frame_time, 4);
		s.game->m_Camera.set_camera_shaking_effect(s.dist, 2);
	}

	/// <summary>An impact without a sound that shakes the camera.</summary>
	static void start_impact_burst(effect_spawn& s)
	{
		place_on_pixel(s, 10, 50);
		measure_pixels(s);
		shake(s);
	}

	/// <summary>A spell's impact: sound panned by pixel.</summary>
	static void start_impact(effect_spawn& s, int max_frame, int frame_time, int sound)
	{
		place_on_pixel(s, max_frame, frame_time);
		measure_pixels(s);
		play_pixel_panned(s, sound);
	}

	/// <summary>An impact that shakes the camera one time in four, after the pan is taken and before the sound.</summary>
	static void start_smoke_impact(effect_spawn& s, int max_frame, int frame_time)
	{
		place_on_pixel(s, max_frame, frame_time);
		measure_pixels(s);
		long lPan = ((s.sX - s.game->m_Camera.get_x()) - LOGICAL_WIDTH() / 2) * 30;
		if ((rand() % 4) == 1) s.game->m_Camera.set_camera_shaking_effect(s.dist);
		audio_manager::get().play_game_sound(sound_type::effect, 47, s.dist, lPan);
	}

	/// <summary>Ice falling onto the source pixel from 220 pixels above it.</summary>
	static void start_falling_ice(effect_spawn& s, int max_frame)
	{
		s.effect.m_move_x = s.sX;
		s.effect.m_move_y = s.sY - 220;
		set_frames(s, max_frame, 20);
		s.effect.m_value1 = 20;
		measure_pixels(s);
		play_pixel_panned(s, 46);
	}

	/// <summary>A worm bite: keeps its distance in m_value1.</summary>
	static void start_worm_bite(effect_spawn& s)
	{
		start_explosion(s, 17, 30, 4);
		s.effect.m_value1 = s.dist;
	}

	static void start_shock_wave_particle(effect_spawn& s)
	{
		move_to_source(s);
		s.effect.m_value1 = 20;
		set_frames(s, 30, 25);
		measure_pixels(s);
		shake(s);
	}

	/// <summary>A burst particle with a random drift: x from right_x - (0 .. range_x - 1), y from down_y - (0 .. range_y - 1).</summary>
	static void start_drifting_burst(effect_spawn& s, int right_x, int range_x, int down_y, int range_y, int max_frame)
	{
		move_to_source(s);
		s.effect.m_render_x = right_x - (rand() % range_x);
		s.effect.m_render_y = down_y - (rand() % range_y);
		set_frames(s, max_frame, 30);
	}

	/// <summary>A footprint or a spot of dust; an arrow's hit (m_value1 above 0) marks a random place on the attacker's body.</summary>
	static void start_footprint(effect_spawn& s)
	{
		s.effect.m_move_x = s.sX;
		if (s.effect.m_value1 > 0) // Case if hit by an arrow
		{
			const int height = body_height(s.effect.m_value1);
			const int half = height / 2;
			s.effect.m_move_y = s.sY - (height / 4 + (half > 0 ? rand() % half : 0));
			s.effect.m_move_x = s.sX + (rand() % 5) - 2;
		}
		else s.effect.m_move_y = s.sY;
		set_frames(s, 4, 100);
		s.effect.m_value1 = s.v1;
	}

	static void start_rain_footprint(effect_spawn& s)
	{
		move_to_source(s);
		s.effect.m_error = 0;
		set_frames(s, 4, 100);
	}

	static void start_ice_storm(effect_spawn& s)
	{
		s.effect.m_move_x = s.sX + (rand() % 20) - 40;
		s.effect.m_move_y = s.sY + (rand() % 20) - 40;
		s.effect.m_render_x = 8 - (rand() % 16);
		s.effect.m_render_y = 4 - (rand() % 12);
		s.effect.m_move_x3 = s.sX;
		s.effect.m_move_y3 = s.sY;
		s.effect.m_value1 = 0;
		s.effect.m_frame_time = 20;
	}

	/// <summary>A meteor: starts 300 pixels right of and 460 above the point it falls on.</summary>
	static void start_meteor(effect_spawn& s, int target_x, int target_y, int frame_time)
	{
		s.effect.m_move_x = target_x + 300;
		s.effect.m_move_y = target_y - 460;
		set_frames(s, 10, frame_time);
	}

	static void start_ice_golem_shard(effect_spawn& s)
	{
		move_to_source(s);
		s.effect.m_dest_x = s.dX;
		s.effect.m_dest_y = s.dY;
		set_frames(s, 16, 40);
	}

	/// <summary>The caster's aura of the mass magic missile.</summary>
	static void start_caster_aura(effect_spawn& s)
	{
		set_frames(s, 29, 80);
		move_to_source(s);
	}

	/// <summary>A spell shown on its target, with the spell sound.</summary>
	static void start_target_spell(effect_spawn& s, int max_frame, int frame_time)
	{
		set_frames(s, max_frame, frame_time);
		play_tile_panned(s, 5);
	}

	static void start_cancellation(effect_spawn& s)
	{
		set_frames(s, 23, 60);
		s.dist = s.dist / 32;
		play_tile_panned(s, 5);
	}

	/// <summary>Starts 14 dust spots at random places round the destination tile.</summary>
	static void scatter_dust(effect_spawn& s)
	{
		for (int spot = 0; spot < 14; spot++)
			s.manager.add_effect(EffectType::FOOTPRINT, s.dX * 32 + (rand() % 120) - 60, s.dY * 32 + (rand() % 80) - 40, 0, 0, 0, 0);
	}

	static void start_tremor(effect_spawn& s)
	{
		play_tile_panned(s, 4);
		s.game->m_Camera.set_camera_shaking_effect(s.dist, 2);
		scatter_dust(s);
		set_frames(s, 2, 10);
	}

	static void start_mass_worm_bite(effect_spawn& s)
	{
		play_tile_panned(s, 4);
		scatter_dust(s);
		set_frames(s, 1, 10);
	}

	/// <summary>Five lights at random places round the destination, three frames apart.</summary>
	static void start_celebrating_light(effect_spawn& s)
	{
		for (int frame = -12; frame <= 0; frame += 3)
			s.manager.add_effect(static_cast<EffectType>(69 + (rand() % 2)), s.dX * 32 + 20 - (rand() % 40), s.dY * 32 + 20 - (rand() % 40), 0, 0, frame, 0);
	}

	/// <summary>Starts another effect on the destination tile in place of this one, which shows nothing.</summary>
	static void start_on_destination(effect_spawn& s, EffectType type)
	{
		s.manager.add_effect(type, s.dX * 32, s.dY * 32, 0, 0, 0, 0);
	}

	/// <summary>Sets up a new effect by its type: its place, frames, sound and shaking.</summary>
	/// <tags>visual effects, spawn, effect type, dispatch</tags>
	/// <remarks>A type that is not listed keeps the defaults: no place, no frames.</remarks>
	static void start_effect(effect_spawn& s, EffectType type)
	{
		switch (type) {
		case EffectType::NORMAL_HIT: place_on_tile(s, body_height(s.v1), 2, 10); break; // coup normal
		case EffectType::ARROW_FLYING: start_arrow(s); break; // Arrow Flying
		case EffectType::GOLD_DROP: start_gold_drop(s); break; // Gold
		case EffectType::FIREBALL_EXPLOSION: start_shaking_explosion(s, 11, 10, 4); break; // FireBall Fire Explosion
		case EffectType::ENERGY_BOLT_EXPLOSION: // Energy Bolt
		case EffectType::LIGHTNING_ARROW_EXPLOSION: start_shaking_explosion(s, 14, 10, 2); break; // Lightning Arrow
		case EffectType::MAGIC_MISSILE_EXPLOSION: start_explosion(s, 5, 50, 3); break; // Magic Missile Explosion
		case EffectType::BURST_SMALL: place_on_pixel(s, 4, 30); break; // Burst
		case EffectType::BURST_MEDIUM: start_drifting_burst(s, 6, 12, -8, 6, 14); break; // Burst
		case EffectType::BURST_SMALL_GRENADE: start_drifting_burst(s, 6, 12, -2, 4, 8); break;
		case EffectType::BURST_LARGE: start_drifting_burst(s, 8, 16, 4, 12, 10); break; // Burst
		case EffectType::BUBBLES_DRUNK: place_on_pixel(s, 18, 20); break; // Bulles druncncity
		case EffectType::FOOTPRINT: start_footprint(s); break; // Traces of pas ou Tremor (pas en low detail)
		case EffectType::RED_CLOUD_PARTICLES: place_on_pixel(s, 16, 80); break;
		case EffectType::PROJECTILE_GENERIC: start_projectile(s); break;
		case EffectType::ICE_STORM: start_ice_storm(s); break;
		case EffectType::IMPACT_BURST: start_impact_burst(s); break;
		case EffectType::CRITICAL_STRIKE_1:
		case EffectType::CRITICAL_STRIKE_2:
		case EffectType::CRITICAL_STRIKE_3:
		case EffectType::CRITICAL_STRIKE_4:
		case EffectType::CRITICAL_STRIKE_5:
		case EffectType::CRITICAL_STRIKE_6:
		case EffectType::CRITICAL_STRIKE_7:
		case EffectType::CRITICAL_STRIKE_8: start_critical_strike(s); break; // Critical strike with a weapon
		case EffectType::MASS_FIRE_STRIKE_CALLER1: start_mass_explosion(s, 9, 40); break; // Mass-Fire-Strike (called 1 time)
		case EffectType::MASS_FIRE_STRIKE_CALLER3: // Mass-Fire-Strike (called 3 times)
		case EffectType::SALMON_BURST_IMPACT: start_shaking_explosion(s, 8, 40, 4); break;
		case EffectType::FOOTPRINT_RAIN: start_rain_footprint(s); break;
		case EffectType::IMPACT_EFFECT: place_on_pixel(s, 16, 10); break;
		case EffectType::BLOODY_SHOCK_STRIKE: start_shaking_projectile(s, 40, 0, 20); break;
		case EffectType::MASS_MAGIC_MISSILE_AURA1: start_mass_explosion(s, 18, 40); break; // Snoopy: Added for Mass Magic-Missile
		case EffectType::MASS_MAGIC_MISSILE_AURA2: start_shaking_explosion(s, 15, 40, 4); break; // Snoopy: Added for Mass Magic-Missile
		case EffectType::CHILL_WIND_IMPACT: start_impact(s, 15, 30, 45); break;
		case EffectType::ICE_STRIKE_VARIANT_1: // Large Type 1, 2, 3, 4
		case EffectType::ICE_STRIKE_VARIANT_2:
		case EffectType::ICE_STRIKE_VARIANT_3:
		case EffectType::ICE_STRIKE_VARIANT_4:
		case EffectType::ICE_STRIKE_VARIANT_5: // Small Type 1, 2
		case EffectType::ICE_STRIKE_VARIANT_6: start_falling_ice(s, 14); break;
		case EffectType::BLIZZARD_VARIANT_1: // Blizzard
		case EffectType::BLIZZARD_VARIANT_2: // Blizzard
		case EffectType::BLIZZARD_VARIANT_3: start_falling_ice(s, 12); break; // Blizzard
		case EffectType::SMOKE_DUST: start_smoke_impact(s, 12, 50); break;
		case EffectType::SPARKLE_SMALL: place_on_pixel(s, 9, 80); break;
		case EffectType::PROTECTION_RING: start_impact(s, 15, 80, 5); break; // Protect ring
		case EffectType::HOLD_TWIST: start_impact(s, 15, 80, 5); break; // Hold twist
		case EffectType::STAR_TWINKLE: // star twingkling (effect armes brillantes)
		case EffectType::UNUSED_55: place_on_pixel(s, 10, 15); break; // Unused
		case EffectType::MASS_CHILL_WIND: start_impact(s, 14, 30, 45); break; //  Mass-Chill-Wind
		case EffectType::BUFF_EFFECT_LIGHT: place_on_pixel(s, 16, 80); break;
		case EffectType::METEOR_FLYING: start_meteor(s, s.sX, s.sY, 50); break;
		case EffectType::FIRE_AURA_GROUND: start_heavy_explosion(s, 16, 10); break;
		case EffectType::METEOR_IMPACT: place_on_pixel(s, 6, 100); break;
		case EffectType::FIRE_EXPLOSION_CRUSADE: place_on_pixel(s, 16, 20); break;
		case EffectType::WHITE_HALO: place_on_pixel(s, 15, 20); break;
		case EffectType::MS_CRUSADE_CASTING: place_on_pixel(s, 30, 80); break; // Crusade's MS
		case EffectType::MS_CRUSADE_EXPLOSION: start_heavy_explosion(s, 14, 30); break; // Crusade MS explosion
		case EffectType::MS_FIRE_SMOKE: place_on_pixel(s, 27, 10); break; // Crusade's MS fire + smoke ?
		case EffectType::WORM_BITE: start_worm_bite(s); break; // worm-bite
		case EffectType::LIGHT_EFFECT_1: start_explosion(s, 11, 30, 42); break; // identique au cas 70
		case EffectType::LIGHT_EFFECT_2: start_explosion(s, 11, 30, 42); break; // identtique au cas 69
		case EffectType::BLIZZARD_PROJECTILE: start_shaking_projectile(s, 0, 0, 20); break;
		case EffectType::BLIZZARD_IMPACT: start_smoke_impact(s, 15, 20); break; // Blizzard
		case EffectType::AURA_EFFECT_1: place_on_pixel(s, 15, 60); break;
		case EffectType::AURA_EFFECT_2: place_on_pixel(s, 19, 40); break;
		case EffectType::ICE_GOLEM_EFFECT_1: start_ice_golem_shard(s); break; //ice golem
		case EffectType::ICE_GOLEM_EFFECT_2: start_ice_golem_shard(s); break; //ice golem
		case EffectType::ICE_GOLEM_EFFECT_3: start_ice_golem_shard(s); break; //ice golem
		case EffectType::EARTH_SHOCK_WAVE_PARTICLE: start_shock_wave_particle(s); break; // Snoopy: Added, implemented last in v351
		case EffectType::STORM_BLADE: place_on_tile(s, 0, 27, 40); break; //  Snoopy: Added (StormBlade)
		case EffectType::GATE_APOCALYPSE: set_frames(s, 30, 40); break; //  Snoopy: Added (Gate Apocalypse)
		case EffectType::MAGIC_MISSILE_FLYING: start_bolt(s); break; // MagicMissile is Flying
		case EffectType::HEAL: // Heal
		case EffectType::STAMINA_DRAIN: // Staminar-Drain
		case EffectType::GREAT_HEAL: // Great Heal
		case EffectType::STAMINA_RECOVERY: // Staminar-Recovery
		case EffectType::GREAT_STAMINA_RECOVERY: start_target_spell(s, 14, 80); break; // Great-Staminar-Recovery
		case EffectType::CREATE_FOOD: // CreateFood
		case EffectType::UNUSED_122: // Recall
		case EffectType::POSSESSION: // Possession
		case EffectType::POISON: // Poison
		case EffectType::DETECT_INVISIBILITY: // DetectInvi
		case EffectType::CURE: // Cure
		case EffectType::CONFUSE_LANGUAGE: // Confuse language
		case EffectType::POLYMORPH: // Polymorph
		case EffectType::MASS_POISON: // Mass-Poison
		case EffectType::CONFUSION: // Confusion
		case EffectType::MASS_CONFUSION: start_target_spell(s, 13, 120); break; // Mass-Confusion
		case EffectType::ENERGY_BOLT_FLYING: start_bolt(s); break; // Energy-Bolt
		case EffectType::RECALL: // Recall
		case EffectType::SUMMON_CREATURE: // Summon
		case EffectType::INVISIBILITY: start_target_spell(s, 12, 80); break; // Invi
		case EffectType::DEFENSE_SHIELD: // Defense-Shield
		case EffectType::GREAT_DEFENSE_SHIELD: start_target_spell(s, 12, 120); break; // Great-Defense-Shield
		case EffectType::CELEBRATING_LIGHT: start_celebrating_light(s); break; // Celebrating Light
		case EffectType::FIRE_BALL_FLYING: start_facing_bolt(s); break; // Fire Ball
		case EffectType::PROTECT_FROM_NM: // Protect form N.M
		case EffectType::PROTECT_FROM_MAGIC: start_on_destination(s, EffectType::PROTECTION_RING); break; // Protection from Magic
		case EffectType::HOLD_PERSON: // Hold Person
		case EffectType::PARALYZE: start_on_destination(s, EffectType::HOLD_TWIST); break; // Paralyze
		case EffectType::FIRE_STRIKE_FLYING: // Fire Strike
		case EffectType::LIGHTNING_ARROW_FLYING: start_facing_bolt(s); break; // Lightning Arrow
		case EffectType::TREMOR: start_tremor(s); break; // Tremor.
		case EffectType::LIGHTNING: start_lightning(s, 7); break; // Lightning
		case EffectType::CHILL_WIND: set_frames(s, 2, 10); break; // ChillWind
		case EffectType::TRIPLE_ENERGY_BOLT: set_frames(s, 0, 20); break; // Triple-Energy-Bolt
		case EffectType::BERSERK: // Berserk : Cirlcle 6 magic
		case EffectType::ILLUSION_MOVEMENT: // Illusion-Movement
		case EffectType::ILLUSION: // Illusion
		case EffectType::INHIBITION_CASTING: // Inhibition-Casting
		case EffectType::MASS_ILLUSION: // Mass-Illusion
		case EffectType::MASS_ILLUSION_MOVEMENT: start_target_spell(s, 11, 100); break; // Mass-Illusion-Movement
		case EffectType::LIGHTNING_BOLT: start_lightning(s, 10); break; // LightningBolt
		case EffectType::MASS_LIGHTNING_ARROW: set_frames(s, 3, 130); break; // Mass-Ligtning-Arrow
		case EffectType::ICE_STRIKE: set_frames(s, 2, 10); break; // Ice-Strike
		case EffectType::ENERGY_STRIKE: set_frames(s, 7, 80); break; // Energy-Strike
		case EffectType::MASS_FIRE_STRIKE_FLYING: // Mass-Fire-Strike
		case EffectType::SALMON_BURST: start_facing_bolt(s); break;
		case EffectType::MASS_CHILL_WIND_SPELL: set_frames(s, 2, 10); break; // Mass-Chill-Wind
		case EffectType::WORM_BITE_MASS: start_mass_worm_bite(s); break; // worm-bite
		case EffectType::ABSOLUTE_MAGIC_PROTECTION: start_target_spell(s, 21, 70); break; // Absolute-Magic-Protection
		case EffectType::ARMOR_BREAK: start_target_spell(s, 13, 80); break; // Armor Break
		case EffectType::BLOODY_SHOCK_WAVE: set_frames(s, 7, 80); break; // Bloody-Shock-Wave
		case EffectType::MASS_ICE_STRIKE: set_frames(s, 2, 10); break; // Mass-Ice-Strike
		case EffectType::LIGHTNING_STRIKE: set_frames(s, 5, 120); break; // Lightning-Strike
		case EffectType::CANCELLATION: start_cancellation(s); break; // Snoopy: Added Cancellation
		case EffectType::METEOR_STRIKE_DESCENDING: start_meteor(s, s.dX * 32, s.dY * 32, 25); break; // MS
		case EffectType::MASS_MAGIC_MISSILE_FLYING: start_bolt(s); break; // Snoopy: Added Mass-Magic-Missile
		case EffectType::MASS_MM_AURA_CASTER: start_caster_aura(s); break; // Snoopy: Moved for new spells: Caster aura for Mass MagicMissile
		case EffectType::BLIZZARD: set_frames(s, 7, 80); break; // Blizzard
		case EffectType::MAGE_HERO_SET: set_frames(s, 30, 40); break; // Hero set Effect
		case EffectType::WAR_HERO_SET: set_frames(s, 19, 18); break; // Hero set Effect
		case EffectType::RESURRECTION: set_frames(s, 30, 40); break; // Resurrection
		case EffectType::EARTH_SHOCK_WAVE: start_shaking_projectile(s, 0, 30, 25); break; // Snoopy: Added Earth-Shock-Wave
		case EffectType::SHOTSTAR_FALL_1:
		case EffectType::SHOTSTAR_FALL_2:
		case EffectType::SHOTSTAR_FALL_3: place_on_pixel(s, 15, 25); break;
		case EffectType::EXPLOSION_FIRE_APOCALYPSE: place_on_pixel(s, 18, 70); break;
		case EffectType::CRACK_OBLIQUE:
		case EffectType::CRACK_HORIZONTAL: place_on_pixel(s, 12, 70); break;
		case EffectType::STEAMS_SMOKE: place_on_pixel(s, 3, 70); break;
		case EffectType::GATE_ROUND: place_on_tile(s, 40, 0, 10); break;
		default:
			break;
		}
	}
}

/// <summary>Spawns an effect in the first free slot: sets its frame count and frame time by type, positions it from
/// the source and destination, and plays the matching sound panned by its distance from the camera.</summary>
/// <tags>visual effects, spells, spawn, sound pan</tags>
/// <remarks>At detail level low the particle bursts, footprints and red cloud effects are not created.</remarks>
void effect_manager::add_effect_impl(EffectType type, int sX, int sY, int dX, int dY, char start_frame, int v1)
{
	int i;
	short dist;
	if (config_manager::get().get_detail_level() == 0) // Detail Level Low
	{
		switch (type) {
		case EffectType::BURST_SMALL:
		case EffectType::BURST_MEDIUM:
		case EffectType::BURST_SMALL_GRENADE:
		case EffectType::BURST_LARGE:
		case EffectType::FOOTPRINT:
		case EffectType::RED_CLOUD_PARTICLES:
			return;
		}
	}

	hb::client::effect_start::measure_tiles(m_game, dX, dY, dist);

	for (i = 0; i < game_limits::max_effects; i++)
		if (m_effect_list[i] == 0)
		{
			m_effect_list[i] = new class CEffect;
			m_effect_list[i]->m_type = type;
			m_effect_list[i]->m_x = sX;
			m_effect_list[i]->m_y = sY;
			m_effect_list[i]->m_dest_x = dX;
			m_effect_list[i]->m_dest_y = dY;
			m_effect_list[i]->m_value1 = v1;
			m_effect_list[i]->m_frame = start_frame;
			m_effect_list[i]->m_time = m_game->m_cur_time;

			hb::client::effect_start::effect_spawn spawn{ *this, m_game, *m_effect_list[i], sX, sY, dX, dY, v1, dist };
			hb::client::effect_start::start_effect(spawn, type);
			m_effect_list[i]->m_move_x2 = m_effect_list[i]->m_move_x;
			m_effect_list[i]->m_move_y2 = m_effect_list[i]->m_move_y;
			return;
		}
}
