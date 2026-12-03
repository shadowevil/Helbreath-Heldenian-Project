#include "effect_sprites.h"

#include "asset_library.h"
#include "json.hpp"
#include "log.h"
#include "sprite_builder.h"
#include "sprite_collection.h"

#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace hb::client::effect_sprite
{

/// <summary>Where one effect sprite comes from: a sheet of the effects archive and a set of it in effects.json, or,
/// with eight_directions, the eight sets "<set>_north" .. "<set>_northwest" joined in direction order.</summary>
struct sheet_set
{
	id sprite;
	std::string_view sheet;
	std::string_view set;
	bool eight_directions = false;
};

/// <summary>The sheet and set of every id, in id order. Where effects.json holds the same picture in several sheets
/// (heal and great_heal; the spell and Crusade meteor strikes) the id names the sheet of the effect that draws it:
/// spells draw spells/ sheets, the Crusade draws crusade/ (HH-0631).</summary>
static constexpr std::array<sheet_set, count> sources{ {
	{ ground_light, "shared/ground_light", "light" },
	{ gold_drop, "world/gold_drop", "coins" },
	{ cast_sparkle, "shared/cast_sparkle", "sparkle" },
	{ casting_circle, "shared/casting_circle", "circle" },
	{ star_twinkle, "shared/star_twinkle", "twinkle" },
	{ frost_puff, "shared/frost_puff", "puff" },
	{ hit_burst, "combat/hit_burst", "burst" },
	{ arrow_flying, "combat/arrow", "flying", true },

	{ particle_spark, "shared/particles", "spark" },
	{ particle_grenade_spark, "shared/particles", "grenade_spark" },
	{ particle_fire_spark, "shared/particles", "fire_spark" },
	{ particle_rain_drop, "shared/particles", "rain_drop" },
	{ particle_rain_splash, "shared/particles", "rain_splash" },
	{ particle_bubble, "shared/particles", "bubble" },
	{ particle_bubble_pop, "shared/particles", "bubble_pop" },
	{ particle_dust, "shared/particles", "dust" },
	{ particle_red_cloud, "shared/particles", "red_cloud" },
	{ particle_snow, "shared/particles", "snow" },

	{ magic_missile_flying, "spells/magic_missile", "flying" },
	{ magic_missile_explosion, "spells/magic_missile", "explosion" },
	{ energy_bolt_flying, "spells/energy_bolt", "flying" },
	{ energy_bolt_explosion, "spells/energy_bolt", "explosion" },
	{ energy_strike_flying, "spells/energy_strike", "flying" },
	{ energy_strike_explosion, "spells/energy_strike", "explosion" },
	{ fire_ball_flying, "spells/fire_ball", "flying", true },
	{ fire_ball_explosion, "spells/fire_ball", "explosion" },
	{ fire_strike_flying, "spells/fire_strike", "flying", true },
	{ mass_fire_strike_flying, "spells/mass_fire_strike", "flying", true },
	{ mass_fire_strike_explosion_center, "spells/mass_fire_strike", "explosion_center" },
	{ mass_fire_strike_explosion_outer, "spells/mass_fire_strike", "explosion_outer" },
	{ salmon_burst_flying, "spells/salmon_burst", "flying", true },
	{ salmon_burst_explosion, "spells/salmon_burst", "explosion" },
	{ lightning_arrow_flying, "spells/lightning_arrow", "flying", true },
	{ lightning_arrow_explosion, "spells/lightning_arrow", "explosion" },
	{ lightning_strand, "spells/lightning", "strand" },
	{ mass_magic_missile_flying, "spells/mass_magic_missile", "flying", true },
	{ mass_magic_missile_cast, "spells/mass_magic_missile", "cast" },
	{ mass_magic_missile_burst_center, "spells/mass_magic_missile", "burst_center" },
	{ mass_magic_missile_burst, "spells/mass_magic_missile", "burst" },

	{ ice_storm_whirl, "spells/ice_storm", "whirl" },
	{ ice_storm_shard, "spells/ice_storm", "shard" },
	{ ice_strike_large_piece_1, "spells/ice_strike", "large_piece_1" },
	{ ice_strike_large_piece_2, "spells/ice_strike", "large_piece_2" },
	{ ice_strike_large_piece_3, "spells/ice_strike", "large_piece_3" },
	{ ice_strike_small_piece_1, "spells/ice_strike", "small_piece_1" },
	{ ice_strike_small_piece_2, "spells/ice_strike", "small_piece_2" },
	{ ice_strike_shadow, "spells/ice_strike", "shadow" },
	{ ice_strike_shatter, "spells/ice_strike", "shatter" },
	{ mass_ice_strike_large_piece, "spells/mass_ice_strike", "large_piece" },
	{ blizzard_piece_1, "spells/blizzard", "piece_1" },
	{ blizzard_piece_2, "spells/blizzard", "piece_2" },
	{ blizzard_piece_3, "spells/blizzard", "piece_3" },
	{ blizzard_piece_1_shadow, "spells/blizzard", "piece_1_shadow" },
	{ blizzard_piece_2_shadow, "spells/blizzard", "piece_2_shadow" },
	{ blizzard_piece_3_shadow, "spells/blizzard", "piece_3_shadow" },
	{ blizzard_impact, "spells/blizzard", "impact" },
	{ chill_wind, "spells/chill_wind", "wind" },
	{ mass_chill_wind, "spells/mass_chill_wind", "wind" },

	{ fire_field, "spells/fire_field", "burning" },
	{ spike_field, "spells/spike_field", "spikes" },
	{ bloody_shock_wave, "spells/bloody_shock_wave", "wave" },
	{ poison_cloud_begin, "spells/poison_cloud", "begin" },
	{ poison_cloud_loop, "spells/poison_cloud", "loop" },
	{ poison_cloud_end, "spells/poison_cloud", "end" },
	{ earthworm_strike_jaws, "spells/earthworm_strike", "jaws" },
	{ earthworm_strike_teeth, "spells/earthworm_strike", "teeth" },
	{ earthworm_strike_dust, "spells/earthworm_strike", "dust" },
	{ earth_shock_wave_rock, "spells/earth_shock_wave", "rock" },
	{ earth_shock_wave_dust, "spells/earth_shock_wave", "dust" },
	{ celebrating_light_orange, "spells/celebrating_light", "firework_orange" },
	{ celebrating_light_white, "spells/celebrating_light", "firework_white" },

	{ heal, "spells/heal", "heal" },
	{ great_heal, "spells/great_heal", "heal" },
	{ stamina_drain, "spells/stamina_drain", "drain" },
	{ stamina_recovery, "spells/stamina_recovery", "recovery" },
	{ great_stamina_recovery, "spells/great_stamina_recovery", "recovery" },
	{ recall, "spells/recall", "sparkle" },
	{ summon_creature, "spells/summon_creature", "sparkle" },
	{ invisibility, "spells/invisibility", "sparkle" },
	{ defense_shield, "spells/defense_shield", "shield" },
	{ great_defense_shield, "spells/great_defense_shield", "shield" },
	{ absolute_magic_protection, "spells/absolute_magic_protection", "sphere" },
	{ protection_from_arrow_ring, "spells/protection_from_arrow", "ring" },
	{ hold_person, "spells/hold_person", "twist" },
	{ berserk, "spells/berserk", "circle" },
	{ armor_break, "spells/armor_break", "break" },
	{ armor_break_shadow, "spells/armor_break", "shadow" },
	{ cancellation, "spells/cancellation", "cancel" },
	{ inhibition_casting, "spells/inhibition_casting", "inhibit" },
	{ inhibition_casting_light, "spells/inhibition_casting", "light" },
	{ resurrection, "spells/resurrection", "rise" },
	{ illusion_runes, "spells/illusion", "runes" },
	{ illusion_circle, "spells/illusion", "circle" },
	{ illusion_movement_runes, "spells/illusion_movement", "runes" },
	{ illusion_movement_circle, "spells/illusion_movement", "circle" },
	{ mass_illusion_runes, "spells/mass_illusion", "runes" },
	{ mass_illusion_circle, "spells/mass_illusion", "circle" },
	{ mass_illusion_movement_runes, "spells/mass_illusion_movement", "runes" },
	{ mass_illusion_movement_circle, "spells/mass_illusion_movement", "circle" },
	{ spell_meteor_flame, "spells/meteor_strike", "flame" },
	{ spell_meteor_rock, "spells/meteor_strike", "rock" },
	{ spell_meteor_smoke, "spells/meteor_strike", "smoke" },
	{ spell_meteor_ground_fire, "spells/meteor_strike", "ground_fire" },
	{ spell_meteor_explosion, "spells/meteor_strike", "explosion" },
	{ chimney_smoke, "shared/smoke", "smoke" },

	{ storm_blade, "combat/storm_blade", "blade" },
	{ mage_hero_set, "combat/mage_hero_set", "burst" },
	{ warrior_hero_set, "combat/warrior_hero_set", "burst" },

	{ aura_defense_shield, "auras/defense_shield", "aura" },
	{ aura_magic_protection, "auras/magic_protection", "aura" },
	{ aura_protection_from_arrow, "auras/protection_from_arrow", "aura" },
	{ aura_illusion, "auras/illusion", "aura" },
	{ aura_illusion_movement, "auras/illusion_movement", "aura" },
	{ aura_poison, "auras/poison", "aura" },
	{ aura_slate_experience, "auras/slate_experience", "aura" },
	{ aura_slate_health, "auras/slate_health", "aura" },
	{ aura_slate_mana, "auras/slate_mana", "aura" },
	{ aura_hero_flag, "auras/hero_flag", "aura" },
	{ aura_ring_gold, "auras/ring_gold", "aura" },
	{ aura_ring_green, "auras/ring_green", "aura" },

	{ status_away, "status/away", "zzz" },
	{ status_game_master, "status/game_master", "tag" },

	{ meteor_flame, "crusade/meteor_strike", "flame" },
	{ meteor_rock, "crusade/meteor_strike", "rock" },
	{ meteor_smoke, "crusade/meteor_strike", "smoke" },
	{ meteor_ground_fire, "crusade/meteor_strike", "ground_fire" },
	{ meteor_explosion, "crusade/meteor_strike", "explosion" },
	{ meteor_structure_explosion, "crusade/meteor_strike", "structure_explosion" },
	{ war_unit_halo, "crusade/war_unit_halo", "halo" },
	{ foe_circle, "crusade/foe_circle", "circle" },

	{ apocalypse_gate, "apocalypse/gate", "gate" },
	{ falling_star_left, "apocalypse/falling_star", "left" },
	{ falling_star_right, "apocalypse/falling_star", "right" },
	{ falling_star_steep, "apocalypse/falling_star", "steep" },
	{ ground_crack_fire_explosion, "apocalypse/ground_crack", "fire_explosion" },
	{ ground_crack_oblique, "apocalypse/ground_crack", "oblique" },
	{ ground_crack_horizontal, "apocalypse/ground_crack", "horizontal" },
	{ ground_crack_steam, "apocalypse/ground_crack", "steam" },

	{ abaddon_ground_petals, "creatures/abaddon", "ground_petals" },
	{ abaddon_ground_flames, "creatures/abaddon", "ground_flames" },
	{ abaddon_spirit_1, "creatures/abaddon", "spirit_1" },
	{ abaddon_spirit_2, "creatures/abaddon", "spirit_2" },
	{ abaddon_spirit_3, "creatures/abaddon", "spirit_3" },
	{ abaddon_spirit_4, "creatures/abaddon", "spirit_4" },
	{ abaddon_spirit_5, "creatures/abaddon", "spirit_5" },
	{ abaddon_spirit_6, "creatures/abaddon", "spirit_6" },
	{ abaddon_death, "creatures/abaddon_death", "death", true },
	{ abaddon_death_mist, "creatures/abaddon_death_spirits", "mist" },
	{ abaddon_death_spirit_1, "creatures/abaddon_death_spirits", "spirit_1" },
	{ abaddon_death_spirit_2, "creatures/abaddon_death_spirits", "spirit_2" },
	{ abaddon_death_spirit_3, "creatures/abaddon_death_spirits", "spirit_3" },
	{ abaddon_death_spirit_4, "creatures/abaddon_death_spirits", "spirit_4" },
	{ fire_wyvern_death, "creatures/fire_wyvern", "death", true },
	{ fire_wyvern_corpse_fire, "creatures/fire_wyvern", "corpse_fire" },
	{ ice_golem_mist_1, "creatures/ice_golem", "mist_1" },
	{ ice_golem_mist_2, "creatures/ice_golem", "mist_2" },
	{ ice_golem_mist_3, "creatures/ice_golem", "mist_3" },
	{ ice_golem_ring, "creatures/ice_golem", "ring" },
	{ ice_golem_ground_ring, "creatures/ice_golem", "ground_ring" },

	{ burning_fire, "world/burning_fire", "fire" },
	{ infernia_flame, "world/infernia_fire", "flame" },
	{ infernia_smoking_flame, "world/infernia_fire", "smoking_flame" },
	{ crop_glow_sprout, "world/crop_glow", "sprout" },
	{ crop_glow_growing, "world/crop_glow", "growing" },
	{ crop_glow_ripe, "world/crop_glow", "ripe" },
	{ christmas_bulb_orange, "world/christmas_bulbs", "orange" },
	{ christmas_bulb_yellow, "world/christmas_bulbs", "yellow" },
	{ christmas_bulb_green, "world/christmas_bulbs", "green" },
	{ christmas_bulb_cyan, "world/christmas_bulbs", "cyan" },
	{ christmas_bulb_blue, "world/christmas_bulbs", "blue" },
	{ christmas_bulb_purple, "world/christmas_bulbs", "purple" },
} };

/// <summary>True when every row of sources sits at the index of its id, so sources[i] describes id i.</summary>
static constexpr bool sources_in_id_order()
{
	for (std::size_t i = 0; i < sources.size(); ++i)
	{
		if (static_cast<std::size_t>(sources[i].sprite) != i)
		{
			return false;
		}
	}
	return true;
}

static_assert(sources_in_id_order(), "effect_sprite::sources must list every id once, in id order");

/// <summary>The direction suffixes of an eight-direction set group, in direction order 1..8.</summary>
static constexpr std::array<std::string_view, 8> direction_suffixes{ "north", "northeast", "east", "southeast", "south",
	"southwest", "west", "northwest" };

/// <summary>Appends the sheet frames of one set ([first, count] in effects.json) to frames; false when the sheet has no
/// such set or the range is malformed.</summary>
static bool append_set_frames(const nlohmann::json& sets, std::string_view set_name, std::vector<std::size_t>& frames)
{
	const auto found = sets.find(set_name);
	if (found == sets.end() || !found->is_array() || found->size() != 2 || !(*found)[0].is_number_unsigned()
		|| !(*found)[1].is_number_unsigned())
	{
		return false;
	}
	const auto first = (*found)[0].get<std::size_t>();
	const auto frame_count = (*found)[1].get<std::size_t>();
	for (std::size_t frame = first; frame < first + frame_count; ++frame)
	{
		frames.push_back(frame);
	}
	return true;
}

/// <summary>The sheet frames of a source in its sprite's frame order, or nullopt (with a warning) when effects.json
/// lacks its sheet or one of its sets.</summary>
static std::optional<std::vector<std::size_t>> source_frames(const nlohmann::json& sheets, const sheet_set& source)
{
	const auto sheet = sheets.find(source.sheet);
	const nlohmann::json* sets = nullptr;
	if (sheet != sheets.end() && sheet->is_object())
	{
		const auto found = sheet->find("sets");
		if (found != sheet->end() && found->is_object())
		{
			sets = &*found;
		}
	}

	std::vector<std::size_t> frames;
	bool complete = sets != nullptr;
	if (complete && source.eight_directions)
	{
		for (const std::string_view suffix : direction_suffixes)
		{
			complete = complete && append_set_frames(*sets, std::format("{}_{}", source.set, suffix), frames);
		}
	}
	else if (complete)
	{
		complete = append_set_frames(*sets, source.set, frames);
	}

	if (!complete)
	{
		hb::logger::warn("effects.json has no set {}{} in sheet {}; effect sprite {} draws nothing", source.set,
			source.eight_directions ? "_<direction>" : "", source.sheet, static_cast<int>(source.sprite));
		return std::nullopt;
	}
	return frames;
}

}

namespace hb::client
{

void load_effect_sprites(hb::shared::sprite::SpriteCollection& sprites)
{
	constexpr std::string_view config_path = "general/config/effects.json";

	nlohmann::json config;
	try
	{
		config = nlohmann::json::parse(asset_library::get().read_text(config_path));
	}
	catch (const nlohmann::json::exception& e)
	{
		throw std::runtime_error(std::format("malformed {}: {}", config_path, e.what()));
	}
	const auto sheets = config.find("sheets");
	if (sheets == config.end() || !sheets->is_object())
	{
		throw std::runtime_error(std::format("malformed {}: no \"sheets\" object", config_path));
	}

	for (const effect_sprite::sheet_set& source : effect_sprite::sources)
	{
		const auto frames = effect_sprite::source_frames(*sheets, source);
		if (!frames)
		{
			sprites.remove(source.sprite);
			continue;
		}
		sprites.set(source.sprite, make_sheet_sprite(std::format("effects/{}.png", source.sheet), *frames, false));
	}
}

}
