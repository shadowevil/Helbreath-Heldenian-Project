// bot_pit.h: the pit tactic (HH-0748 step 5, d-195: "The tactic for mages is to enter a pit and round up mobs, then AoE cast on the lot").
// A mage pulls a group of prey, walks back so the group bunches behind it, holds a precast, re-aims it at the tile that covers the most of
// them and releases, then walks back again. The decisions are pure (--brain-check runs them on made-up states); hunt_task::update_pit
// drives them on the session. Every behaviour number is a bots.json magic pit_* key (d-167).

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_magic.h"
#include "bot_map.h"
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

class game_data;
struct bot_character;
struct npc_info;

/// <summary>A group of prey: the tile at its middle and how many stand within pit_group_radius_tiles of it.</summary>
struct pit_group
{
	tile_pos centre;
	int count = 0;
};

/// <summary>The largest group among the prey tiles (HH-0748 step 5): each tile tried as the middle, the most tiles within
/// pit_group_radius_tiles winning, the earlier tile on a tie. count 0 when prey is empty.</summary>
/// <tags>magic, pit, group</tags>
pit_group find_pit_group(const magic_settings& settings, const std::vector<tile_pos>& prey);

/// <summary>Whether a kind may be part of a pit: it neither casts (magic_level above 0: it casts from up to 9 tiles, entity_manager.cpp
/// try_magic_attack) nor hits from gap tiles or farther (attack_range, try_ranged_attack). Either cuts a held cast off whatever the gap.</summary>
/// <tags>magic, pit, ranged</tags>
bool pit_kind_ok(const npc_info& npc, int gap);

/// <summary>The most monsters a pull counts on: pit_max_pack_base - pit_max_pack_per_caution x caution, never under pit_max_pack_min.</summary>
int pit_max_pack(const magic_settings& settings, double caution);

/// <summary>The gap a precast needs (HH-0748 step 5): pit_gap_tiles, raised so the fastest monster (pit_closing_tiles_per_second) is still
/// short of the caster after the cast's frames and the longest release jitter: floor(speed x time) tiles walked, plus one to stand next to
/// it, plus one to spare.</summary>
/// <tags>magic, pit, gap, precast</tags>
int pit_gap(const magic_settings& settings, bot_time cast_frames_ms);

/// <summary>What a pit entry weighs (the placeholder step 6 fills with the HP, potion, mana and threat tests).</summary>
struct pit_entry
{
	bool knows_area_spell = false;   // an area attack spell it knows and would cast (cast chance at min_cast_chance)
	int group = 0;                   // prey in the group round its target (find_pit_group), every kind pit_kind_ok
	int players_near = 0;            // players within hunt.crowd_radius_tiles of the group's middle (HH-0740: a hard rule)
	bool vetoed = false;             // a contested or non-prey monster, or a kind that casts or shoots, stands in the group
	bool on_cooldown = false;        // within pit_retry_seconds of a pit that ended early
};

/// <summary>Whether a pit starts (HH-0748 step 5, the entry hook): pit_tactic on, an area spell known, a group of pit_min_group prey, no
/// player near it, nothing in it that vetoes, and no early end within pit_retry_seconds. Step 6 adds the risk tests here.</summary>
/// <tags>magic, pit, entry</tags>
bool pit_entry_ok(const magic_settings& settings, const pit_entry& entry);

/// <summary>An area cast's aim and the monsters its square would hit there.</summary>
struct pit_aim
{
	tile_pos tile;
	int count = 0;
};

/// <summary>The aim covering the most monsters (HH-0748 step 5): every tile within reach of a prey monster, outside the caster's own reach,
/// inside the server's cast range, whose square scan_area does not veto (a player within reach + clearance, a contested or non-prey monster;
/// the splash threat budget is lifted: a pit is a pack on purpose). Most monsters first, then the farthest from the caster, then the lowest
/// row and column. nullopt when no tile holds one.</summary>
/// <tags>magic, pit, aim, area</tags>
std::optional<pit_aim> pit_best_aim(tile_pos self, int reach, int clearance, const std::vector<tile_pos>& players,
	const std::vector<area_neighbour>& monsters);

/// <summary>The pit's next move.</summary>
namespace pit_action
{
enum type : std::uint8_t
{
	wait,        // a cast or a walk is under way, or the group is still on its way
	tag,         // a spot spell at a group monster not yet coming
	walk_back,   // the nearest coming monster is inside the gap: walk back past it
	precast,     // the gap is open and a monster is in the cast's reach: precast the area spell and hold it
	hold,        // keep holding, re-aimed
	release,     // let the held cast go at the best aim
	drop_cast,   // the held cast covers nobody and a monster is close (or the hold ran out): drop it
	end,         // the pit is over (pit_view::why)
};
}

/// <summary>Why a pit ended.</summary>
namespace pit_end
{
enum type : std::uint8_t
{
	none,
	cleared,     // no pit monster left in view
	lost,        // none came or attacked for pit_idle_end_ms
	timeout,     // pit_max_seconds
	stamina,     // a walk back was due with SP under pit_min_sp
	no_spell,    // no area cast worth it: no MP for one, or choose_group_spell finds no gain (one monster left)
	leash,       // past hunt.leash_tiles of the spot
};
}

/// <summary>Whether a pit's end counts as early (pit_retry_seconds holds new pits off): every end but cleared, except a pit that released an
/// area cast and ended with one monster left or nothing coming any more: that pull worked.</summary>
bool pit_end_early(pit_end::type why, int area_casts);

/// <summary>A pit_end's name for the logs.</summary>
std::string_view pit_end_name(pit_end::type why);

/// <summary>What the pit sees this tick.</summary>
struct pit_view
{
	int members = 0;            // pit monsters in view (the group, and any prey that came at it since)
	int coming = 0;             // of them, closing in on it or attacking it
	int untagged = 0;           // of them, not coming and not tagged yet, inside the cast's reach
	int tags = 0;               // tag casts started this pit
	int max_pack = 0;           // pit_max_pack
	int nearest = 1000;         // tiles to the nearest member, coming or not (closing_in lapses for one blocked in the bunch)
	int gap = 4;                // pit_gap
	int sp = 0;
	bool has_spell = false;     // an area spell it has the MP for
	bool walking = false;       // a walk back is under way
	bool casting = false;       // a cast is out that is no held pit cast (a tag, a shield, a release waiting for its answer)
	bool holding = false;       // a pit precast is out or open
	int best_count = 0;         // pit_best_aim's count now (0: no aim)
	bot_time held_ms = 0;       // how long a ready pit cast has been held (past its frames and jitter)
	bot_time idle_ms = 0;       // since a pit monster last came or attacked (or the pit started, or the last tag)
	bot_time elapsed_ms = 0;    // since the pit started
	bool beyond_leash = false;
};

/// <summary>The pit's decision this tick, and why it ends when it does.</summary>
struct pit_step
{
	pit_action::type action = pit_action::wait;
	pit_end::type why = pit_end::none;
};

/// <summary>The pit's state machine (HH-0748 step 5), in order: the time limit; a held cast (release once area_min_targets stand in its square,
/// the nearest coming monster is within pit_release_tiles, or pit_hold_max_ms ran out; dropped when it covers nobody then, or nobody at all is
/// left); a walk or another cast waits; no pit monster left ends it (cleared), past the leash or nothing coming for pit_idle_end_ms too; no
/// area spell ends it; a member inside the gap, coming or not, is walked back from (the pit ends instead with SP under pit_min_sp); fewer coming than the
/// pack it counts on, with tags left and a group monster to tag, tags; nothing coming waits; else it precasts once a monster is in reach.</summary>
/// <tags>magic, pit, state machine</tags>
pit_step next_pit_step(const magic_settings& settings, const pit_view& view);

/// <summary>A pit's casts as the hunt books them (HH-0748 step 5 review): which cast out is the held area cast, and the counts.</summary>
struct pit_cast_book
{
	bool area_cast = false;                      // the cast out is the pit's held area cast (not a tag, not the shield)
	bool released = false;                       // its hold was lifted (re-aimed until the release itself)
	std::optional<bot_time> precast_ms;          // its precast (held_ms runs from it)
	std::optional<bot_time> last_release_ms;     // any pit release: the kill credit runs from it
	int casts = 0;                               // area casts released
	int interrupts = 0;                          // area casts a hit cut off
};

/// <summary>The held area cast goes out: area_cast on, unreleased, its precast at now.</summary>
void book_pit_precast(pit_cast_book& book, bot_time now);
/// <summary>No held area cast any more (a tag goes out, or the held one was dropped).</summary>
void clear_pit_cast(pit_cast_book& book);
/// <summary>Books a cast's outcome: any release stamps last_release_ms; an area cast's release counts and clears the held cast at once (so
/// the next tag is never taken for it); a hit before the release counts an interrupt; any other answer clears it. True for an area release
/// (the "pit: cast hit" line).</summary>
bool note_pit_cast(pit_cast_book& book, cast_outcome outcome, bot_time now);

/// <summary>What a held area cast does with its aim this tick.</summary>
namespace pit_aim_move
{
enum type : std::uint8_t
{
	follow,    // to the best aim now
	keep,      // no aim now: the held tile stays, still safe and not yet let go
	abandon,   // no aim, and the held tile is no longer safe (a player or non-prey came within its reach, the caster in it) or the hold was lifted
};
}

/// <summary>A held cast's aim (HH-0748 step 5 review, as step 3 re-checks an offset aim): the best aim when there is one; else the held tile
/// only while held_safe (area_aim_safe of it now) and not released, so it never goes off on a stale tile.</summary>
pit_aim_move::type held_aim_move(bool has_best, bool released, bool held_safe);

/// <summary>Whether the character knows an area attack spell it would cast (cast chance at min_cast_chance), whatever its MP now.</summary>
bool knows_area_spell(const magic_settings& settings, const game_data& data, const bot_character& character);

/// <summary>The tag spell (design.md section 3): the known spot attack spell (no area) of least mana it has the MP for and would cast. nullopt
/// for none.</summary>
std::optional<int> cheapest_spot_spell(const magic_settings& settings, const game_data& data, const bot_character& character);

} // namespace hb::bot_host
