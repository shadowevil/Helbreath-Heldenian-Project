// animation_data.h: animation clips per entity kind, one schema for players and NPCs (HH-0140, d-042).
//
// The clips are presentation data, loaded from data/general/config/animations.json (source: staged/client/), so they can
// be tuned without a code change. Gameplay timing stays in the shared action table (game/action/action_def.h); the
// player clips start out equal to it.
//
// A kind names the owner types it covers and lists its actions. An owner type no kind lists uses the kind named
// "default"; players without a player kind keep the built-in clips of the shared action table. An action a kind does
// not list has no frames and no frame time: for an NPC it never advances, as the unset cells of the old NPC table did;
// for a player it plays stop, as PlayerAnim::from_action did. An action a kind lists with frames or frame_ms out of
// range, or a player action with more than one frame at 0 ms (it would never finish), keeps the built-in clip of each
// owner type the kind covers, with a warning.

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "../action_id_client.h"

namespace hb::client::animation
{

// What a frame event does; the data names them, CMapData::fire_frame_event carries them out. The names and what each
// does replace the per-frame switches of object_frame_counter (HH-0140 round 2).
namespace frame_event_kind
{
	enum type : uint8_t
	{
		none,
		sound_character,          // character sound value, panned
		sound_character_unpanned, // character sound value, centred
		sound_monster,            // monster sound value, panned
		sound_effect,             // effect sound value, panned
		glare_stars,              // value twinkles for a weapon/shield glare or GM mode, visible owners
		angel_stars,              // the angel twinkle, by angel percent
		glare_trail,              // two glare twinkles at the frame's slide offset
		footprint_trail,          // a footprint (rain variant) at the frame's slide offset
		dash_dust,                // five footprints (rain variant) around the tile
		swing_blade,              // the swing sound of a dagger, sword or fencing weapon, in war mode
		swing_heavy,              // the swing sound of an axe, hammer or wand, in war mode
		swing_bow,                // the swing sound of a bow, in war mode
		dash_swing,               // the swing sound of the weapon class, any mode
		critical_hit,             // a critical (v3 >= 20): warrior hero set effect and character sound value
		attack_release,           // a ranged or magic attack's effect from v1..v3 in war mode, StormBringer blade
		mage_hero_set,            // the mage hero set effect
		mass_mm_aura,             // the caster aura of Mass Magic Missile (v1 82)
		hit,                      // the hit sound by v2 and a NORMAL_HIT of value
		hit_npc,                  // the hit sound by v2, an arrow mark for an arrow, else a NORMAL_HIT
		ice_golem_mist,           // two ICE_GOLEM_EFFECT_<value> around the tile
		ice_golem_aura,           // AURA_EFFECT_<value>
		turret_bolt,              // the crossbow turret's bolt to its target
		turret_arrow,             // the arrow turret's arrow to its target
		npc_arrow,                // an NPC's arrow to its target (v3 2)
		crusade_explosion,        // a structure's explosion, value is added to y (negative is up)
		count,
	};

	/// <summary>Returns the frame event kind a name stands for, or none for a name that is not a kind.</summary>
	[[nodiscard]] type from_name(std::string_view name);
}

// Something a clip does when it crosses a frame (footstep, swing sound, effect spawn). The frame may be one past the
// last, which fires as the clip finishes.
struct frame_event
{
	int16_t frame = 0;
	frame_event_kind::type kind = frame_event_kind::none;
	int32_t value = 0;

	bool operator==(const frame_event&) const = default;
};

// One action of one kind.
struct clip
{
	int16_t max_frame = 0; // last frame index: the clip plays max_frame + 1 frames
	int16_t frame_ms = 0;  // base ms per frame before status modifiers; 0 never advances
	bool loop = false;     // wraps to frame 0 instead of finishing (no 3.82 action loops)
	std::vector<frame_event> events;
};

class library
{
public:
	static library& get();

	/// <summary>Reads the file and replaces every clip. On a missing or malformed file it logs an error,
	/// keeps the clips it had (before the first load: the built-in clips, players from the shared
	/// action table and NPCs from the old NPC table) and returns false.</summary>
	/// <tags>animations.json, clip library</tags>
	/// <remarks>May be called again to reload.</remarks>
	bool load(const std::string& path);

	/// <summary>The action whose clip plays for an owner type's action: the action itself, or stop for a
	/// player action with no clip (an empty cell or an id out of range); -1 for an owner type or
	/// action out of range.</summary>
	/// <tags>animation clip, stop fallback</tags>
	[[nodiscard]] int resolve(int owner_type, int action) const;

	/// <summary>The clip resolve() picks; an empty clip for -1.</summary>
	[[nodiscard]] const clip& find(int owner_type, int action) const;

	using clip_table = std::array<std::array<clip, hb::client::config::TotalAction>, hb::client::config::TotalCharacters>;

private:
	library();

	clip_table m_clips{};
};

// The old NPC table (legacy_frame_table.cpp): the built-in NPC clips before a load or when animations.json cannot be
// read, and the Debug compare at load.
struct legacy_frame_cell
{
	short max_frame = 0;
	short frame_time = 0;
};
using legacy_frame_table = std::array<std::array<legacy_frame_cell, hb::client::config::TotalAction>,
	hb::client::config::TotalCharacters>;
void fill_legacy_frame_table(legacy_frame_table& frames);

// The frame events of the built-in clips, players and NPCs (the old per-frame switches), in frame order per clip.
struct legacy_frame_event
{
	short owner_type = 0;
	short action = 0;
	short frame = 0;
	std::string_view name;
	int value = 0;
};
std::span<const legacy_frame_event> legacy_frame_events();

} // namespace hb::client::animation
