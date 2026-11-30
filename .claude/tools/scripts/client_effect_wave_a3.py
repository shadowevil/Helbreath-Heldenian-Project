"""HH-0405, third part: effect_draw becomes a switch of short calls to named functions.

client_effect_wave_a3.py <base> --dry-run | --verify | --apply
Pure moves: the new text of each function is held here, the labels and the rest of the file are taken from the base commit.
--apply guards the file with bak.py first.
"""
import difflib
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
F = 'effect_draw.cpp'
PATH = ROOT / 'sources' / 'client' / F
base, mode = sys.argv[1], sys.argv[2]
assert len(sys.argv) == 3 and mode in ('--dry-run', '--verify', '--apply')
old = subprocess.run(['git', '-C', str(ROOT), 'cat-file', 'blob', base + ':sources/client/' + F], capture_output=True, check=True).stdout.replace(b'\r\n', b'\n').decode('utf-8')

HELPERS = r'''namespace hb::client::effect_draw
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
	static void draw_moving(const drawn_effect& d, int sprite, int frame, const DrawParams& params, int x = 0, int y = 0)
	{
		d.sprites[sprite]->draw(move_x(d) + x, move_y(d) + y, frame, params);
	}

	/// <summary>Draws the effect's frame at its destination tile, moved by x and y pixels.</summary>
	static void draw_at_target(const drawn_effect& d, int sprite, const DrawParams& params, int x = 0, int y = 0)
	{
		d.sprites[sprite]->draw(target_x(d) + x, target_y(d) + y, d.effect.m_frame, params);
	}

	/// <summary>Draws a random frame of the first count where the effect is.</summary>
	static void draw_moving_random(const drawn_effect& d, int sprite, int count)
	{
		d.sprites[sprite]->draw(move_x(d), move_y(d), (rand() % count), DrawParams::additive_no_color_key());
	}

	/// <summary>Draws a random frame of the first count at a position in the view, not in the world.</summary>
	static void draw_in_view_random(const drawn_effect& d, int sprite, int count)
	{
		d.sprites[sprite]->draw(d.effect.m_move_x, d.effect.m_move_y, (rand() % count), DrawParams::additive_no_color_key());
	}

	/// <summary>Draws where the effect is: full until frame full_frames, then tinted by the frames past dark_frame times rate.</summary>
	static void draw_moving_fading(const drawn_effect& d, int sprite, int dark_frame, int rate, int full_frames)
	{
		int dvalue = (d.effect.m_frame - dark_frame) * (-rate);
		if (d.effect.m_frame < full_frames)
			d.sprites[sprite]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive_no_color_key());
		else d.sprites[sprite]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive_tinted(dvalue, dvalue, dvalue));
	}

	/// <summary>Draws at the destination tile, down pixels lower: full until frame full_frames, then tinted by the frames past 5 times rate.</summary>
	static void draw_target_fading(const drawn_effect& d, int sprite, int rate, int full_frames, int down = 0)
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
		d.sprites[7]->draw(move_x(d), move_y(d), temp_frame);
	}

	static void draw_gold(const drawn_effect& d)
	{
		d.sprites[1]->draw(move_x(d), move_y(d) - 40, d.effect.m_frame);
	}

	static void draw_small_burst(const drawn_effect& d)
	{
		char temp_frame = d.effect.m_frame;
		temp_frame = 4 - temp_frame;
		if (temp_frame < 0) return;
		d.sprites[11]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
	}

	static void draw_medium_burst(const drawn_effect& d)
	{
		char temp_frame = (rand() % 5);
		d.sprites[11]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
	}

	static void draw_grenade_burst(const drawn_effect& d)
	{
		char temp_frame = (rand() % 5) + 5;
		d.sprites[11]->draw(move_x(d), move_y(d), temp_frame, DrawParams::average());
	}

	static void draw_large_burst(const drawn_effect& d)
	{
		char temp_frame = (rand() % 6) + 10;
		if (temp_frame < 4)
			d.sprites[11]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
		else
			d.sprites[11]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive(0.5f));
	}

	static void draw_bubbles(const drawn_effect& d)
	{
		char temp_frame = d.effect.m_frame;
		if (temp_frame < 13)
		{
			d.sprites[11]->draw(move_x(d), move_y(d), 25 + (temp_frame / 5), DrawParams::additive_no_color_key());
		}
		else
		{
			d.sprites[11]->draw(move_x(d), move_y(d), (8 + temp_frame), DrawParams::additive_no_color_key());
		}
	}

	/// <summary>An ice storm shard and, fainter, the same frame where it was a step ago.</summary>
	static void draw_ice_storm(const drawn_effect& d)
	{
		char temp_frame = 39 + (rand() % 3) * 3 + (rand() % 3);
		d.sprites[11]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
		d.sprites[11]->draw((d.effect.m_move_x2 - d.game->m_Camera.get_x()), (d.effect.m_move_y2 - d.game->m_Camera.get_y()), temp_frame, DrawParams::additive_no_color_key(0.5f));
	}

	static void draw_rain_footprint(const drawn_effect& d)
	{
		char temp_frame = d.effect.m_frame + 20;
		if (temp_frame < 0) return;
		d.sprites[11]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
	}

	/// <summary>A falling piece of ice and its shadow: fades in, then turns.</summary>
	static void draw_ice_strike_piece(const drawn_effect& d)
	{
		d.sprites[21]->draw((d.effect.m_x - d.game->m_Camera.get_x()), (d.effect.m_y - d.game->m_Camera.get_y()), 48, DrawParams::fade());
		int dvalue;
		char temp_frame = d.effect.m_frame;
		if ((8 * (static_cast<int>(d.effect.m_type) - 41) + temp_frame) < (8 * (static_cast<int>(d.effect.m_type) - 41) + 7))
		{
			dvalue = -8 * (6 - temp_frame);
			d.sprites[21]->draw(move_x(d), move_y(d), 8 * (static_cast<size_t>(d.effect.m_type) - 41) + temp_frame, DrawParams::additive_tinted(dvalue, dvalue, dvalue)); // RGB2
		}
		else
		{
			if ((temp_frame - 5) >= 8) temp_frame = ((temp_frame - 5) - 8) + 5;
			d.sprites[21]->draw(move_x(d), move_y(d), 8 * (static_cast<size_t>(d.effect.m_type) - 41) + (temp_frame - 5));
		}
	}

	/// <summary>A falling piece of a blizzard and its shadow: fades in, then turns.</summary>
	static void draw_blizzard_piece(const drawn_effect& d)
	{
		d.sprites[static_cast<size_t>(d.effect.m_type) - 1]->draw((d.effect.m_x - d.game->m_Camera.get_x()), (d.effect.m_y - d.game->m_Camera.get_y()), 0, DrawParams::alpha_blend(0.7f));
		int dvalue;
		char temp_frame = d.effect.m_frame;
		if (temp_frame < 7) {
			dvalue = -8 * (6 - temp_frame);
			d.sprites[static_cast<size_t>(d.effect.m_type) - 1]->draw(move_x(d), move_y(d), temp_frame + 1, DrawParams::additive_tinted(dvalue, dvalue, dvalue));
		}
		else {
			if (temp_frame >= 8) temp_frame = temp_frame % 8;
			d.sprites[static_cast<size_t>(d.effect.m_type) - 1]->draw(move_x(d), move_y(d), temp_frame + 1);
		}
	}

	/// <summary>Untinted up to last_frame, then holds last_frame and darkens by rate a frame.</summary>
	static void draw_held_fading(const drawn_effect& d, int sprite, int last_frame, int rate)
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
		char temp_frame = d.effect.m_frame + 11; //15
		if (temp_frame < 0) return;
		d.sprites[28]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive(0.25f)); //20
	}

	static void draw_in_view(const drawn_effect& d)
	{
		d.sprites[28]->draw(d.effect.m_move_x, d.effect.m_move_y, d.effect.m_frame, DrawParams::additive_no_color_key());
	}

	static void draw_meteor(const drawn_effect& d)
	{
		char temp_frame = d.effect.m_frame;
		if (temp_frame > 4)
		{
			temp_frame = temp_frame / 4;
		}
		if (temp_frame >= 0)
		{
			d.sprites[31]->draw(move_x(d), move_y(d), 15 + temp_frame);
			d.sprites[31]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive(0.5f));
		}
	}

	static void draw_meteor_impact(const drawn_effect& d)
	{
		char temp_frame = d.effect.m_frame;
		if (temp_frame > 0)
		{
			temp_frame = temp_frame - 1;
			d.sprites[31]->draw(move_x(d), move_y(d), 20 + temp_frame, DrawParams::alpha_blend(0.7f));
		}
	}

	static void draw_crusade_casting(const drawn_effect& d)
	{
		d.sprites[31]->draw(move_x(d), move_y(d), 20 + (d.effect.m_frame / 6), DrawParams::alpha_blend(0.7f));
	}

	static void draw_crusade_explosion(const drawn_effect& d)
	{
		d.sprites[39]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::alpha_blend(0.7f));
		d.sprites[39]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive_no_color_key());
	}

	/// <summary>The smoke, over a ground light that flickers between three strengths.</summary>
	static void draw_fire_smoke(const drawn_effect& d)
	{
		switch (rand() % 3) {
		case 0: d.sprites[0]->draw(move_x(d), move_y(d) + 20, 1, DrawParams::additive_no_color_key(0.25f)); break;
		case 1: d.sprites[0]->draw(move_x(d), move_y(d) + 20, 1, DrawParams::additive_no_color_key()); break;
		case 2: d.sprites[0]->draw(move_x(d), move_y(d) + 20, 1, DrawParams::additive_no_color_key(0.7f)); break;
		}
		d.sprites[35]->draw(move_x(d), move_y(d), d.effect.m_frame / 3, DrawParams::additive_no_color_key(0.7f));
	}

	/// <summary>The bite, which holds its frame 11 and fades out after it.</summary>
	static void draw_worm_bite(const drawn_effect& d)
	{
		if (d.effect.m_frame <= 11)
		{
			d.sprites[40]->draw(move_x(d), move_y(d), d.effect.m_frame);
			d.sprites[41]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive_no_color_key(0.5f));
			d.sprites[44]->draw(move_x(d) - 2, move_y(d) - 3, d.effect.m_frame, DrawParams::alpha_blend(0.7f));
			d.sprites[44]->draw(move_x(d) - 4, move_y(d) - 3, d.effect.m_frame, DrawParams::additive_no_color_key());
		}
		else
		{
			switch (d.effect.m_frame) {
			case 12:
			case 13:
			case 14: d.sprites[40]->draw(move_x(d), move_y(d), 11); break;
			case 15: d.sprites[40]->draw(move_x(d), move_y(d), 11, DrawParams::additive_no_color_key(0.7f)); break;
			case 16: d.sprites[40]->draw(move_x(d), move_y(d), 11, DrawParams::additive_no_color_key(0.5f)); break;
			case 17: d.sprites[40]->draw(move_x(d), move_y(d), 11, DrawParams::additive_no_color_key(0.25f)); break;
			}
		}
	}

	static void draw_earth_shock_wave(const drawn_effect& d)
	{
		d.sprites[91]->draw(move_x(d), move_y(d), d.effect.m_frame); // The number of arguments differs in 3.51
		d.sprites[92]->draw(move_x(d), move_y(d), d.effect.m_frame, DrawParams::additive(0.5f));
	}

	static void draw_apocalypse_gate(const drawn_effect& d)
	{
		d.sprites[101]->draw(LOGICAL_WIDTH() / 2, LOGICAL_HEIGHT(), d.effect.m_frame, DrawParams::additive_no_color_key());
	}

	static void draw_energy_bolt(const drawn_effect& d)
	{
		d.sprites[0]->draw(move_x(d), move_y(d), 2 + (rand() % 4), DrawParams::additive_no_color_key());
	}

	/// <summary>A fire ball: one of its direction's four frames, at random.</summary>
	static void draw_fire_ball(const drawn_effect& d)
	{
		char temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[5]->draw(move_x(d), move_y(d), temp_frame, DrawParams::additive_no_color_key());
	}

	/// <summary>The bolt and five fainter copies of it back along its last step, each on a random frame.</summary>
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
		d.sprites[10]->draw(x5, y5, temp_frame, DrawParams::additive_no_color_key(0.25f));
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[10]->draw(x4, y4, temp_frame, DrawParams::additive_no_color_key(0.25f));
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[10]->draw(x3, y3, temp_frame, DrawParams::additive_no_color_key());
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[10]->draw(x2, y2, temp_frame, DrawParams::additive_no_color_key());
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[10]->draw(rX, rY, temp_frame, DrawParams::additive_no_color_key(0.7f));
		temp_frame = (d.effect.m_dir - 1) * 4 + (rand() % 4);
		if (temp_frame < 0) return;
		d.sprites[10]->draw(dX, dY, temp_frame, DrawParams::additive(0.5f));
	}

	/// <summary>A strand of lightning from the top of the view down to the destination tile, its bend moved by x and y pixels.</summary>
	static void draw_lightning_strand(const drawn_effect& d, int x, int y, char type)
	{
		weather_manager::get().draw_thunder_effect(d.effect.m_dest_x * 32 - d.game->m_Camera.get_x(), d.effect.m_dest_y * 32 - d.game->m_Camera.get_y() - LOGICAL_WIDTH(),
			d.effect.m_dest_x * 32 - d.game->m_Camera.get_x(), d.effect.m_dest_y * 32 - d.game->m_Camera.get_y(),
			d.effect.m_render_x + x, d.effect.m_render_y + y, type);
	}

	/// <summary>A strand of a lightning bolt from where the effect is to the destination tile, its bend moved by x and y pixels.</summary>
	static void draw_bolt_strand(const drawn_effect& d, int x, int y, char type)
	{
		weather_manager::get().draw_thunder_effect(d.effect.m_move_x - d.game->m_Camera.get_x(), d.effect.m_move_y - d.game->m_Camera.get_y(),
			d.effect.m_dest_x * 32 - d.game->m_Camera.get_x(), d.effect.m_dest_y * 32 - d.game->m_Camera.get_y(),
			d.effect.m_render_x + x, d.effect.m_render_y + y, type);
	}

	static void draw_lightning(const drawn_effect& d)
	{
		draw_lightning_strand(d, 0, 0, 1);
		draw_lightning_strand(d, 4, 2, 2);
		draw_lightning_strand(d, -2, -2, 2);
	}

	static void draw_lightning_bolt(const drawn_effect& d)
	{
		draw_bolt_strand(d, 0, 0, 1);
		draw_bolt_strand(d, 2, -2, 2);
		draw_bolt_strand(d, -2, -2, 2);
	}

	static void draw_armor_break(const drawn_effect& d)
	{
		d.sprites[55]->draw(target_x(d), target_y(d) + 35, d.effect.m_frame, DrawParams::tinted_alpha(0, 0, 0, 0.7f));
		d.sprites[54]->draw(target_x(d), target_y(d), d.effect.m_frame, DrawParams::additive(0.5f));
	}

	/// <summary>Draws one effect by its type; a type that is not listed, or only breaks, has no sprite.</summary>
	/// <tags>visual effects, effect type, dispatch</tags>
	static void draw_effect(const drawn_effect& d)
	{
		switch (d.effect.m_type) {
@CASES@		}
	}
}

'''
P = 'DrawParams::'
NCK, FR = P + 'additive_no_color_key(%s)', 'd.effect.m_frame'
mv = lambda sprite, frame=FR, params=NCK % '', *xy: 'draw_moving(%s)' % ', '.join(['d', str(sprite), frame, params] + [str(v) for v in xy])
tg = lambda sprite, params=NCK % '', *xy: 'draw_at_target(%s)' % ', '.join(['d', str(sprite), params] + [str(v) for v in xy])
CALLS = {
    'NORMAL_HIT': mv(8), 'ARROW_FLYING': 'draw_arrow(d)', 'GOLD_DROP': 'draw_gold(d)',
    'FIREBALL_EXPLOSION': 'draw_moving_fading(d, 3, 8, 5, 7)', 'ENERGY_BOLT_EXPLOSION': 'draw_moving_fading(d, 6, 7, 6, 6)',
    'MAGIC_MISSILE_EXPLOSION': 'draw_moving_fading(d, 6, 4, 3, 4)', 'BURST_SMALL': 'draw_small_burst(d)', 'BURST_MEDIUM': 'draw_medium_burst(d)',
    'BURST_SMALL_GRENADE': 'draw_grenade_burst(d)', 'BURST_LARGE': 'draw_large_burst(d)', 'BUBBLES_DRUNK': 'draw_bubbles(d)',
    'FOOTPRINT': mv(11, '28 + ' + FR, NCK % '0.5f'), 'RED_CLOUD_PARTICLES': mv(11, '33 + ' + FR, NCK % '0.5f'), 'PROJECTILE_GENERIC': mv(0, '0'),
    'ICE_STORM': 'draw_ice_storm(d)', 'IMPACT_BURST': mv(18, FR, NCK % '0.7f'), 'CRITICAL_STRIKE_1': mv(8, '1'),
    'MASS_FIRE_STRIKE_CALLER1': mv(14), 'MASS_FIRE_STRIKE_CALLER3': mv(15), 'FOOTPRINT_RAIN': 'draw_rain_footprint(d)', 'IMPACT_EFFECT': mv(19),
    'BLOODY_SHOCK_STRIKE': '', 'MASS_MAGIC_MISSILE_AURA1': mv(6, FR, NCK % '', -30, -18), 'MASS_MAGIC_MISSILE_AURA2': mv(97),
    'CHILL_WIND_IMPACT': mv(20, FR, NCK % '0.5f'), 'ICE_STRIKE_VARIANT_1': 'draw_ice_strike_piece(d)', 'BLIZZARD_VARIANT_1': 'draw_blizzard_piece(d)',
    'SMOKE_DUST': 'draw_held_fading(d, 22, 6, 5)', 'SPARKLE_SMALL': 'draw_sparkle(d)', 'PROTECTION_RING': '', 'HOLD_TWIST': mv(25),
    'STAR_TWINKLE': mv(28, FR, P + 'additive(0.5f)'), 'UNUSED_55': 'draw_in_view(d)', 'MASS_CHILL_WIND': mv(29, FR, NCK % '0.5f'), 'BUFF_EFFECT_LIGHT': '',
    'METEOR_FLYING': 'draw_meteor(d)', 'FIRE_AURA_GROUND': mv(32), 'METEOR_IMPACT': 'draw_meteor_impact(d)', 'FIRE_EXPLOSION_CRUSADE': mv(33), 'WHITE_HALO': mv(34),
    'MS_CRUSADE_CASTING': 'draw_crusade_casting(d)', 'MS_CRUSADE_EXPLOSION': 'draw_crusade_explosion(d)', 'MS_FIRE_SMOKE': 'draw_fire_smoke(d)',
    'WORM_BITE': 'draw_worm_bite(d)', 'LIGHT_EFFECT_1': mv(42), 'LIGHT_EFFECT_2': mv(43), 'BLIZZARD_PROJECTILE': '', 'BLIZZARD_IMPACT': 'draw_held_fading(d, 51, 8, 1)',
    'AURA_EFFECT_1': '', 'EARTH_SHOCK_WAVE_PARTICLE': 'draw_earth_shock_wave(d)', 'STORM_BLADE': mv(100, FR, NCK % '', 70, 70), 'GATE_APOCALYPSE': 'draw_apocalypse_gate(d)',
    'MAGIC_MISSILE_FLYING': mv(0, '0'), 'HEAL': tg(50), 'CREATE_FOOD': 'draw_target_fading(d, 4, 5, 5)', 'ENERGY_BOLT_FLYING': 'draw_energy_bolt(d)', 'STAMINA_DRAIN': tg(49),
    'RECALL': tg(52), 'DEFENSE_SHIELD': 'draw_target_fading(d, 62, 5, 6)', 'FIRE_BALL_FLYING': 'draw_fire_ball(d)', 'UNUSED_122': '', 'STAMINA_RECOVERY': tg(56),
    'LIGHTNING_ARROW_FLYING': 'draw_lightning_arrow(d)', 'LIGHTNING': 'draw_lightning(d)', 'GREAT_DEFENSE_SHIELD': 'draw_target_fading(d, 63, 5, 9)',
    'LIGHTNING_BOLT': 'draw_lightning_bolt(d)', 'ABSOLUTE_MAGIC_PROTECTION': tg(53), 'ARMOR_BREAK': 'draw_armor_break(d)', 'CANCELLATION': tg(90, NCK % '', 50, 85),
    'ILLUSION_MOVEMENT': 'draw_target_fading(d, 60, 3, 9)', 'MASS_MAGIC_MISSILE_FLYING': mv(98, FR, P + 'additive(0.5f)'),
    'INHIBITION_CASTING': 'draw_target_fading(d, 94, 3, 9, 40)', 'MASS_MM_AURA_CASTER': mv(96, FR, P + 'additive(0.5f)'), 'MASS_ILLUSION': 'draw_target_fading(d, 61, 3, 9)',
    'MAGE_HERO_SET': tg(87, NCK % '', 50, 57), 'WAR_HERO_SET': tg(88, NCK % '', 65, 80), 'RESURRECTION': tg(99, P + 'additive(0.5f)'),
    'SHOTSTAR_FALL_1': 'draw_in_view_random(d, 133, 15)', 'SHOTSTAR_FALL_2': 'draw_in_view_random(d, 134, 15)', 'SHOTSTAR_FALL_3': 'draw_in_view_random(d, 135, 15)',
    'EXPLOSION_FIRE_APOCALYPSE': 'draw_in_view_random(d, 136, 18)', 'CRACK_OBLIQUE': 'draw_in_view_random(d, 137, 12)', 'CRACK_HORIZONTAL': 'draw_in_view_random(d, 138, 12)',
    'STEAMS_SMOKE': 'draw_in_view_random(d, 139, 20)', 'GATE_ROUND': 'draw_moving_random(d, 103, 3)', 'SALMON_BURST_IMPACT': 'draw_moving_random(d, 104, 3)',
}
sw = old.index('\t\t\tswitch (m_effect_list[i]->m_type) {\n')
doc = old.index('/// <summary>Draws every live effect')
fn = old.index('void effect_manager::draw_effects_impl()\n')
groups, prev = [], 'break;'
for l in old[sw:].split('\n')[1:]:
    m = re.match(r'\t\t\tcase EffectType::(\w+):\s*(//.*)?$', l)
    if m:
        if prev == 'break;':
            groups.append([])
        groups[-1].append((m.group(1), (m.group(2) or '').strip()))
    if l.strip():
        prev = l.strip()
assert {g[0][0] for g in groups} == set(CALLS), {g[0][0] for g in groups} ^ set(CALLS)
text = ''
for g in groups:
    call = CALLS[g[0][0]]
    for k, (label, note) in enumerate(g):
        # A frame test the base had commented out with the label is dropped with the note that held it
        note = note.replace(' if (m_effect_list[i]->m_frame < 0) break;', '')
        text += '\t\tcase EffectType::%s:%s%s\n' % (label, (' %s; break;' % call if call else ' break;') if k == len(g) - 1 else '', ' ' + note if len(note) > 2 else '')
new = old[:doc] + HELPERS.replace('@CASES@', text) + old[doc:fn] + '''void effect_manager::draw_effects_impl()
{
	for (int i = 0; i < game_limits::max_effects; i++)
		if ((m_effect_list[i] != 0) && (m_effect_list[i]->m_frame >= 0))
			hb::client::effect_draw::draw_effect({ *m_effect_list[i], m_game, *m_effect_sprites });
}
'''
raw = PATH.read_bytes()
out = new.encode('utf-8')
if b'\r\n' in raw:
    out = out.replace(b'\n', b'\r\n')
if mode == '--verify':
    print(F, 'same' if raw == out else 'DIFFERS')
    sys.exit(raw != out)
assert raw.replace(b'\r\n', b'\n') == old.encode('utf-8'), 'not at base'
n = list(difflib.unified_diff(old.split('\n'), new.split('\n'), lineterm='', n=0))
print('%s: +%d -%d, %d lines, %d labels in %d groups' % (F, sum(l.startswith('+') for l in n) - 1, sum(l.startswith('-') for l in n) - 1, new.count('\n'), sum(map(len, groups)), len(groups)))
if mode == '--apply':
    subprocess.run([sys.executable, str(ROOT / '.claude' / 'tools' / 'bak.py'), 'guard', '--force', str(PATH)], check=True)
    PATH.write_bytes(out)
    assert PATH.read_bytes() == out
