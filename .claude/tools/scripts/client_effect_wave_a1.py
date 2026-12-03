"""HH-0405, first part: effect_add, effect_lights and weather_manager become a switch of short calls to named functions.

client_effect_wave_a1.py <base> --dry-run | --verify | --apply
Pure moves: the new text of each function is held here, the rest of each file is taken from the base commit.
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

# effect_add.cpp
old = head('effect_add.cpp')
doc = old.index('/// <summary>Spawns an effect in the first free slot')
fn = old.index('void effect_manager::add_effect_impl(')
first = old.index('\t\t\tswitch (type) {\n\t\t\tcase EffectType::NORMAL_HIT:')
rest = old.index('\t\t\tm_effect_list[i]->m_move_x2 = ')
labels, cases = [], {}
for l in old[first:rest].split('\n')[1:]:
    t = l.strip()
    m = re.match(r'(case EffectType::(\w+):)(.*)', t)
    if m:
        labels.append((m.group(2), t))

STEPS = '''namespace hb::client::effect_start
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

	/// <summary>An arrow: flies facing its destination, with the bow's sound.</summary>
	static void start_arrow(effect_spawn& s)
	{
		place_on_tile(s, entity_visual::attacker_height[s.v1], 0, 10);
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
			s.effect.m_move_y = s.sY - (entity_visual::attacker_height[s.effect.m_value1] / 4 + rand() % (entity_visual::attacker_height[s.effect.m_value1] / 2));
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
@CASES@		default:
			break;
		}
	}
}

'''
CALLS = '''NORMAL_HIT=place_on_tile(s, entity_visual::attacker_height[s.v1], 2, 10)
ARROW_FLYING=start_arrow(s)
GOLD_DROP=start_gold_drop(s)
FIREBALL_EXPLOSION=start_shaking_explosion(s, 11, 10, 4)
LIGHTNING_ARROW_EXPLOSION=start_shaking_explosion(s, 14, 10, 2)
MAGIC_MISSILE_EXPLOSION=start_explosion(s, 5, 50, 3)
BURST_SMALL=place_on_pixel(s, 4, 30)
BURST_MEDIUM=start_drifting_burst(s, 6, 12, -8, 6, 14)
BURST_SMALL_GRENADE=start_drifting_burst(s, 6, 12, -2, 4, 8)
BURST_LARGE=start_drifting_burst(s, 8, 16, 4, 12, 10)
BUBBLES_DRUNK=place_on_pixel(s, 18, 20)
FOOTPRINT=start_footprint(s)
RED_CLOUD_PARTICLES=place_on_pixel(s, 16, 80)
PROJECTILE_GENERIC=start_projectile(s)
ICE_STORM=start_ice_storm(s)
IMPACT_BURST=start_impact_burst(s)
CRITICAL_STRIKE_8=start_critical_strike(s)
MASS_FIRE_STRIKE_CALLER1=start_mass_explosion(s, 9, 40)
SALMON_BURST_IMPACT=start_shaking_explosion(s, 8, 40, 4)
FOOTPRINT_RAIN=start_rain_footprint(s)
IMPACT_EFFECT=place_on_pixel(s, 16, 10)
BLOODY_SHOCK_STRIKE=start_shaking_projectile(s, 40, 0, 20)
MASS_MAGIC_MISSILE_AURA1=start_mass_explosion(s, 18, 40)
MASS_MAGIC_MISSILE_AURA2=start_shaking_explosion(s, 15, 40, 4)
CHILL_WIND_IMPACT=start_impact(s, 15, 30, 45)
ICE_STRIKE_VARIANT_6=start_falling_ice(s, 14)
BLIZZARD_VARIANT_3=start_falling_ice(s, 12)
SMOKE_DUST=start_smoke_impact(s, 12, 50)
SPARKLE_SMALL=place_on_pixel(s, 9, 80)
PROTECTION_RING=start_impact(s, 15, 80, 5)
HOLD_TWIST=start_impact(s, 15, 80, 5)
UNUSED_55=place_on_pixel(s, 10, 15)
MASS_CHILL_WIND=start_impact(s, 14, 30, 45)
BUFF_EFFECT_LIGHT=place_on_pixel(s, 16, 80)
METEOR_FLYING=start_meteor(s, s.sX, s.sY, 50)
FIRE_AURA_GROUND=start_heavy_explosion(s, 16, 10)
METEOR_IMPACT=place_on_pixel(s, 6, 100)
FIRE_EXPLOSION_CRUSADE=place_on_pixel(s, 16, 20)
WHITE_HALO=place_on_pixel(s, 15, 20)
MS_CRUSADE_CASTING=place_on_pixel(s, 30, 80)
MS_CRUSADE_EXPLOSION=start_heavy_explosion(s, 14, 30)
MS_FIRE_SMOKE=place_on_pixel(s, 27, 10)
WORM_BITE=start_worm_bite(s)
LIGHT_EFFECT_1=start_explosion(s, 11, 30, 42)
LIGHT_EFFECT_2=start_explosion(s, 11, 30, 42)
BLIZZARD_PROJECTILE=start_shaking_projectile(s, 0, 0, 20)
BLIZZARD_IMPACT=start_smoke_impact(s, 15, 20)
AURA_EFFECT_1=place_on_pixel(s, 15, 60)
AURA_EFFECT_2=place_on_pixel(s, 19, 40)
ICE_GOLEM_EFFECT_1=start_ice_golem_shard(s)
ICE_GOLEM_EFFECT_2=start_ice_golem_shard(s)
ICE_GOLEM_EFFECT_3=start_ice_golem_shard(s)
EARTH_SHOCK_WAVE_PARTICLE=start_shock_wave_particle(s)
STORM_BLADE=place_on_tile(s, 0, 27, 40)
GATE_APOCALYPSE=set_frames(s, 30, 40)
MAGIC_MISSILE_FLYING=start_bolt(s)
GREAT_STAMINA_RECOVERY=start_target_spell(s, 14, 80)
MASS_CONFUSION=start_target_spell(s, 13, 120)
ENERGY_BOLT_FLYING=start_bolt(s)
INVISIBILITY=start_target_spell(s, 12, 80)
GREAT_DEFENSE_SHIELD=start_target_spell(s, 12, 120)
CELEBRATING_LIGHT=start_celebrating_light(s)
FIRE_BALL_FLYING=start_facing_bolt(s)
PROTECT_FROM_MAGIC=start_on_destination(s, EffectType::PROTECTION_RING)
PARALYZE=start_on_destination(s, EffectType::HOLD_TWIST)
LIGHTNING_ARROW_FLYING=start_facing_bolt(s)
TREMOR=start_tremor(s)
LIGHTNING=start_lightning(s, 7)
CHILL_WIND=set_frames(s, 2, 10)
TRIPLE_ENERGY_BOLT=set_frames(s, 0, 20)
MASS_ILLUSION_MOVEMENT=start_target_spell(s, 11, 100)
LIGHTNING_BOLT=start_lightning(s, 10)
MASS_LIGHTNING_ARROW=set_frames(s, 3, 130)
ICE_STRIKE=set_frames(s, 2, 10)
ENERGY_STRIKE=set_frames(s, 7, 80)
SALMON_BURST=start_facing_bolt(s)
MASS_CHILL_WIND_SPELL=set_frames(s, 2, 10)
WORM_BITE_MASS=start_mass_worm_bite(s)
ABSOLUTE_MAGIC_PROTECTION=start_target_spell(s, 21, 70)
ARMOR_BREAK=start_target_spell(s, 13, 80)
BLOODY_SHOCK_WAVE=set_frames(s, 7, 80)
MASS_ICE_STRIKE=set_frames(s, 2, 10)
LIGHTNING_STRIKE=set_frames(s, 5, 120)
CANCELLATION=start_cancellation(s)
METEOR_STRIKE_DESCENDING=start_meteor(s, s.dX * 32, s.dY * 32, 25)
MASS_MAGIC_MISSILE_FLYING=start_bolt(s)
MASS_MM_AURA_CASTER=start_caster_aura(s)
BLIZZARD=set_frames(s, 7, 80)
MAGE_HERO_SET=set_frames(s, 30, 40)
WAR_HERO_SET=set_frames(s, 19, 18)
RESURRECTION=set_frames(s, 30, 40)
EARTH_SHOCK_WAVE=start_shaking_projectile(s, 0, 30, 25)
SHOTSTAR_FALL_3=place_on_pixel(s, 15, 25)
EXPLOSION_FIRE_APOCALYPSE=place_on_pixel(s, 18, 70)
CRACK_HORIZONTAL=place_on_pixel(s, 12, 70)
STEAMS_SMOKE=place_on_pixel(s, 3, 70)
GATE_ROUND=place_on_tile(s, 40, 0, 10)'''
CALLS = dict(l.split('=', 1) for l in CALLS.split('\n'))
text, used = '', set()
for n, line in labels:
    m = re.match(r'case EffectType::\w+:', line)
    note = line[m.end():].strip()
    if n in CALLS:
        text += '\t\t%s %s; break;%s\n' % (m.group(), CALLS[n], (' ' + note) if note.strip('/ ') else '')
        used.add(n)
    else:
        text += '\t\t%s%s\n' % (m.group(), (' ' + note) if note.strip('/ ') else '')
assert used == set(CALLS), set(CALLS) ^ used
body = old[fn:first]
for a, b in (('	short abs_x, abs_y, dist;\n	long lPan;\n', '	short dist;\n'),
             (body[body.index('	int x = LOGICAL_WIDTH() / 2;'):body.index('	for (i = 0; i < game_limits::max_effects')], '	hb::client::effect_start::measure_tiles(m_game, dX, dY, dist);\n\n')):
    assert body.count(a) == 1, a
    body = body.replace(a, b)
body += '''			hb::client::effect_start::effect_spawn spawn{ *this, m_game, *m_effect_list[i], sX, sY, dX, dY, v1, dist };
			hb::client::effect_start::start_effect(spawn, type);
'''
NEW['effect_add.cpp'] = old[:doc] + STEPS.replace('@CASES@', text) + old[doc:fn] + body + old[rest:]

# effect_lights.cpp
old = head('effect_lights.cpp')
doc = old.index('/// <summary>Draws the additive light sprites')
fn = old.index('void effect_manager::draw_effect_lights_impl()')
LIGHTS = '''namespace hb::client::effect_lights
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
				l.sprites[0]->draw(dX, dY + 30, 1, hb::shared::sprite::DrawParams::additive_no_color_key());
			else l.sprites[0]->draw(dX, dY + 30, 1, hb::shared::sprite::DrawParams::additive_tinted(dvalue, dvalue, dvalue));
		}
	}

	/// <summary>The dim ground light under a flying spell.</summary>
	static void draw_projectile_light(const effect_light& l)
	{
		int dX, dY, dvalue;
		dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
		dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
		dvalue = -5;
		l.sprites[0]->draw(dX, dY + 30, 1, hb::shared::sprite::DrawParams::additive_tinted(dvalue, dvalue, dvalue));
	}

	static void draw_faint_ground_light(const effect_light& l)
	{
		int dX, dY;
		dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
		dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
		l.sprites[0]->draw(dX, dY + 30, 1, hb::shared::sprite::DrawParams::additive(0.25f));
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
				l.sprites[0]->draw(dX, dY, 1, hb::shared::sprite::DrawParams::additive());
			else l.sprites[0]->draw(dX, dY, 1, hb::shared::sprite::DrawParams::additive_tinted(dvalue, dvalue, dvalue));
		}
	}

	/// <summary>An animated light where the effect is, once its first frame is reached.</summary>
	static void draw_started_light(const effect_light& l, int sprite)
	{
		int dX, dY;
		if (l.effect.m_frame >= 0)
		{
			dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
			dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
			l.sprites[sprite]->draw(dX, dY, l.effect.m_frame, hb::shared::sprite::DrawParams::additive_no_color_key());
		}
	}

	static void draw_aura_light(const effect_light& l, int sprite, int down)
	{
		int dX, dY;
		dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
		dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
		l.sprites[sprite]->draw(dX, dY + down, l.effect.m_frame, hb::shared::sprite::DrawParams::additive());
	}

	/// <summary>An ice golem's shard light, moved by its destination step every frame.</summary>
	static void draw_ice_golem_light(const effect_light& l, int sprite)
	{
		int dX, dY;
		dX = (l.effect.m_move_x) - l.game->m_Camera.get_x();
		dY = (l.effect.m_move_y) - l.game->m_Camera.get_y();
		l.sprites[sprite]->draw(dX + l.effect.m_dest_x * l.effect.m_frame, dY + l.effect.m_dest_y * l.effect.m_frame, l.effect.m_frame, hb::shared::sprite::DrawParams::additive(0.25f));
	}

	/// <summary>An animated light on the effect's destination tile, down pixels below its corner.</summary>
	static void draw_target_light(const effect_light& l, int sprite, int down)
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
@CASES@		}
	}
}

'''
CALLS = dict(l.split('=', 1) for l in '''NORMAL_HIT=
ARROW_FLYING=
GOLD_DROP=
FIREBALL_EXPLOSION=draw_explosion_light(l, 7, 6)
LIGHTNING_ARROW_EXPLOSION=draw_explosion_light(l, 9, 8)
MAGIC_MISSILE_EXPLOSION=draw_explosion_light(l, 2, 2)
LIGHTNING_ARROW_FLYING=draw_projectile_light(l)
LIGHT_EFFECT_2=draw_faint_ground_light(l)
IMPACT_EFFECT=
MASS_CHILL_WIND=draw_chill_wind_light(l)
PROTECTION_RING=draw_started_light(l, 24)
BUFF_EFFECT_LIGHT=draw_started_light(l, 30)
AURA_EFFECT_1=draw_aura_light(l, 74, -34)
AURA_EFFECT_2=draw_aura_light(l, 75, 35)
ICE_GOLEM_EFFECT_1=draw_ice_golem_light(l, 76)
ICE_GOLEM_EFFECT_2=draw_ice_golem_light(l, 77)
ICE_GOLEM_EFFECT_3=draw_ice_golem_light(l, 78)
BERSERK=draw_target_light(l, 58, 0)
MASS_ILLUSION=draw_target_light(l, 59, 0)
MASS_ILLUSION_MOVEMENT=draw_target_light(l, 102, 30)
INHIBITION_CASTING=draw_target_light(l, 95, 40)'''.split('\n'))
text, used = '', set()
for l in old[fn:].split('\n'):
    m = re.match(r'\s*(case EffectType::(\w+):)(.*)', l)
    if not m:
        continue
    note = m.group(3).strip()
    note = (' ' + note) if note else ''
    if m.group(2) in CALLS:
        used.add(m.group(2))
        call = CALLS[m.group(2)]
        text += '\t\t%s %sbreak;%s\n' % (m.group(1), (call + '; ') if call else '', note)
    else:
        text += '\t\t%s%s\n' % (m.group(1), note)
assert used == set(CALLS)
NEW['effect_lights.cpp'] = old[:doc] + LIGHTS.replace('@CASES@', text) + old[doc:fn] + '''void effect_manager::draw_effect_lights_impl()
{
	for (int i = 0; i < game_limits::max_effects; i++)
		if (m_effect_list[i] != 0)
			hb::client::effect_lights::draw_light({ *m_effect_list[i], m_game, *m_effect_sprites });
}
'''

# weather_manager.cpp
old = head('weather_manager.cpp')


def cut(a, b, start=0):
    i = old.index(a, start)
    return old[i:old.index(b, i)]


d = old.index('void weather_manager::draw()\n')
u = old.index('void weather_manager::update(uint32_t current_time)\n')
e = old.index('void weather_manager::set_ambient_light(')
dt = lambda s: '\n'.join(l[1:] if l.startswith('\t\t') else l for l in s.rstrip('\n').split('\n')) + '\n'
loop = '\t\tfor (i = 0; i < cnt; i++)\n'
D, U = old[d:u], old[u:e]
part = lambda s, k, end: s[[m.start() for m in re.finditer(re.escape(loop), s)][k]:end]
brk = lambda s: [m.start() for m in re.finditer('\n\t\tbreak;\n', s)]
rain_d, snow_d = (dt(D[[m.start() for m in re.finditer(re.escape(loop), D)][k]:brk(D)[k] + 1]) for k in (0, 1))
rain_u, snow_u = (dt(U[[m.start() for m in re.finditer(re.escape(loop), U)][k]:brk(U)[k] + 1]) for k in (0, 1))
statics = cut('\tconstexpr int MaxSnowAccum', '\tint i;\n', d)
NEW['weather_manager.cpp'] = old[:d] + '''/// <summary>The particles in use: a fifth for light rain or snow, half for medium, all for heavy.</summary>
short weather_manager::active_particle_count() const
{
	switch (m_effect_type) {
	case 1:
	case 4: return game_limits::max_weather_objects / 5;
	case 2:
	case 5: return game_limits::max_weather_objects / 2;
	default: return game_limits::max_weather_objects;
	}
}

void weather_manager::draw_rain()
{
	int i;
	short dX, dY, cnt = active_particle_count();
	char temp_frame;

''' + rain_d + '''}

void weather_manager::draw_snow()
{
''' + statics + '''	int i;
	short dX, dY, cnt = active_particle_count();
	char temp_frame;

''' + snow_d + '''}

void weather_manager::draw()
{
	if (!m_effect_sprites || !m_camera) return;

	switch (m_effect_type) {
	case 1:
	case 2:
	case 3: draw_rain(); break;
	case 4:
	case 5:
	case 6: draw_snow(); break;
	}
}

void weather_manager::update_rain()
{
	int i;
	short cnt = active_particle_count();
	char  add;

''' + rain_u + '''}

void weather_manager::update_snow()
{
	int i;
	short cnt = active_particle_count();
	char  add;

''' + snow_u + '''}

void weather_manager::update(uint32_t current_time)
{
	if (!m_map_data || !m_camera) return;

	if ((current_time - m_last_update_time) < 30) return;
	m_last_update_time = current_time;

	switch (m_effect_type) {
	case 1:
	case 2:
	case 3: update_rain(); break;
	case 4:
	case 5:
	case 6: update_snow(); break;
	}
}

''' + old[e:]
old = head('weather_manager.h')
a = '\t// Particle state\n'
assert old.count(a) == 1
NEW['weather_manager.h'] = old.replace(a, '''	short active_particle_count() const;
	void draw_rain();
	void draw_snow();
	void update_rain();
	void update_snow();

''' + a)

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
