#pragma once

#include <array>

namespace hb::shared::sprite
{
class SpriteCollection;
}

/// <summary>The effect sprites by name (HH-0609): the keys of CGame::m_effect_sprites, each cut from one sheet of the
/// effects archive as general/config/effects.json describes it.</summary>
/// <tags>visual effects, sprite names, effects.json, sprite loading</tags>
/// <remarks>
/// Every name is one sprite cut from one set of one effects sheet (heal is spells/heal:heal, particle_snow is
/// shared/particles:snow; effect_sprite::sources in effect_sprites.cpp gives each name's sheet and set), its frames
/// numbered 0.. from the set's first frame.
/// A "_flying" or "_death" name joins a sheet's eight direction sets in the order N, NE, E, SE, S, SW, W, NW, so
/// direction d (1..8) starts at frame (d - 1) * K for K frames a direction.
/// The frame ranges live only in effects.json; load_effect_sprites reads them, and effect_sprites.cpp names the sheet
/// and sets of each id. No numbered effect slots remain (d-049, d-141).
/// </remarks>
namespace hb::client::effect_sprite
{

enum id : int
{
	ground_light,
	gold_drop,
	cast_sparkle,
	casting_circle,
	star_twinkle,
	frost_puff,
	hit_burst,
	arrow_flying,

	particle_spark,
	particle_grenade_spark,
	particle_fire_spark,
	particle_rain_drop,
	particle_rain_splash,
	particle_bubble,
	particle_bubble_pop,
	particle_dust,
	particle_red_cloud,
	particle_snow,

	magic_missile_flying,
	magic_missile_explosion,
	energy_bolt_flying,
	energy_bolt_explosion,
	energy_strike_flying,
	energy_strike_explosion,
	fire_ball_flying,
	fire_ball_explosion,
	fire_strike_flying,
	mass_fire_strike_flying,
	mass_fire_strike_explosion_center,
	mass_fire_strike_explosion_outer,
	salmon_burst_flying,
	salmon_burst_explosion,
	lightning_arrow_flying,
	lightning_arrow_explosion,
	lightning_strand,
	mass_magic_missile_flying,
	mass_magic_missile_cast,
	mass_magic_missile_burst_center,
	mass_magic_missile_burst,

	ice_storm_whirl,
	ice_storm_shard,
	ice_strike_large_piece_1,
	ice_strike_large_piece_2,
	ice_strike_large_piece_3,
	ice_strike_small_piece_1,
	ice_strike_small_piece_2,
	ice_strike_shadow,
	ice_strike_shatter,
	mass_ice_strike_large_piece,
	blizzard_piece_1,
	blizzard_piece_2,
	blizzard_piece_3,
	blizzard_piece_1_shadow,
	blizzard_piece_2_shadow,
	blizzard_piece_3_shadow,
	blizzard_impact,
	chill_wind,
	mass_chill_wind,

	fire_field,
	spike_field,
	bloody_shock_wave,
	poison_cloud_begin,
	poison_cloud_loop,
	poison_cloud_end,
	earthworm_strike_jaws,
	earthworm_strike_teeth,
	earthworm_strike_dust,
	earth_shock_wave_rock,
	earth_shock_wave_dust,
	celebrating_light_orange,
	celebrating_light_white,

	heal,
	great_heal,
	stamina_drain,
	stamina_recovery,
	great_stamina_recovery,
	recall,
	summon_creature,
	invisibility,
	defense_shield,
	great_defense_shield,
	absolute_magic_protection,
	protection_from_arrow_ring,
	hold_person,
	berserk,
	armor_break,
	armor_break_shadow,
	cancellation,
	inhibition_casting,
	inhibition_casting_light,
	resurrection,
	illusion_runes,
	illusion_circle,
	illusion_movement_runes,
	illusion_movement_circle,
	mass_illusion_runes,
	mass_illusion_circle,
	mass_illusion_movement_runes,
	mass_illusion_movement_circle,
	spell_meteor_flame,
	spell_meteor_rock,
	spell_meteor_smoke,
	spell_meteor_ground_fire,
	spell_meteor_explosion,
	chimney_smoke,

	storm_blade,
	mage_hero_set,
	warrior_hero_set,

	aura_defense_shield,
	aura_magic_protection,
	aura_protection_from_arrow,
	aura_illusion,
	aura_illusion_movement,
	aura_poison,
	aura_slate_experience,
	aura_slate_health,
	aura_slate_mana,
	aura_hero_flag,
	aura_ring_gold,
	aura_ring_green,

	status_away,
	status_game_master,

	meteor_flame,
	meteor_rock,
	meteor_smoke,
	meteor_ground_fire,
	meteor_explosion,
	meteor_structure_explosion,
	war_unit_halo,
	foe_circle,

	apocalypse_gate,
	falling_star_left,
	falling_star_right,
	falling_star_steep,
	ground_crack_fire_explosion,
	ground_crack_oblique,
	ground_crack_horizontal,
	ground_crack_steam,

	abaddon_ground_petals,
	abaddon_ground_flames,
	abaddon_spirit_1,
	abaddon_spirit_2,
	abaddon_spirit_3,
	abaddon_spirit_4,
	abaddon_spirit_5,
	abaddon_spirit_6,
	abaddon_death,
	abaddon_death_mist,
	abaddon_death_spirit_1,
	abaddon_death_spirit_2,
	abaddon_death_spirit_3,
	abaddon_death_spirit_4,
	fire_wyvern_death,
	fire_wyvern_corpse_fire,
	ice_golem_mist_1,
	ice_golem_mist_2,
	ice_golem_mist_3,
	ice_golem_ring,
	ice_golem_ground_ring,

	burning_fire,
	infernia_flame,
	infernia_smoking_flame,
	crop_glow_sprout,
	crop_glow_growing,
	crop_glow_ripe,
	christmas_bulb_orange,
	christmas_bulb_yellow,
	christmas_bulb_green,
	christmas_bulb_cyan,
	christmas_bulb_blue,
	christmas_bulb_purple,

	count
};

/// <summary>The six falling ice pieces of an ice strike, by EffectType::ICE_STRIKE_VARIANT_1..6 in order.</summary>
inline constexpr std::array<id, 6> ice_strike_pieces{ ice_strike_large_piece_1, ice_strike_large_piece_2,
	ice_strike_large_piece_3, mass_ice_strike_large_piece, ice_strike_small_piece_1, ice_strike_small_piece_2 };

/// <summary>The three falling pieces of a blizzard, by EffectType::BLIZZARD_VARIANT_1..3 in order.</summary>
inline constexpr std::array<id, 3> blizzard_pieces{ blizzard_piece_1, blizzard_piece_2, blizzard_piece_3 };

/// <summary>The shadow under each falling blizzard piece, in the order of blizzard_pieces.</summary>
inline constexpr std::array<id, 3> blizzard_piece_shadows{ blizzard_piece_1_shadow, blizzard_piece_2_shadow,
	blizzard_piece_3_shadow };

/// <summary>The six colours of the Christmas tree bulbs, in the order the tree cycles them.</summary>
inline constexpr std::array<id, 6> christmas_bulbs{ christmas_bulb_orange, christmas_bulb_yellow, christmas_bulb_green,
	christmas_bulb_cyan, christmas_bulb_blue, christmas_bulb_purple };

}

namespace hb::client
{

/// <summary>Fills sprites with every effect_sprite::id, cut from the effects archive by the frame ranges of
/// general/config/effects.json. Called once from the loading screen; the textures load at first draw.</summary>
/// <remarks>Throws std::runtime_error when effects.json is missing or malformed. A sheet or set it does not name gives
/// that id an empty sprite, with one warning, and loading goes on.</remarks>
void load_effect_sprites(hb::shared::sprite::SpriteCollection& sprites);

}
