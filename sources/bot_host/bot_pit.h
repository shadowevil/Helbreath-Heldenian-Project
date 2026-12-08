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
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

class game_data;
struct bot_character;
struct npc_info;
struct wits;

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

/// <summary>Whether a monster is pit prey (a candidate of try_start_pit, a kind the spot ranking pits): prey, no training dummy (it never comes at
/// a tag, d-197) and pit_kind_ok. Any other monster in a pit's group vetoes it.</summary>
/// <tags>magic, pit, prey</tags>
bool pit_prey(const npc_info& npc, int gap);

/// <summary>The most monsters a pull counts on: pit_max_pack_base - pit_max_pack_per_caution x caution, never under pit_max_pack_min.</summary>
int pit_max_pack(const magic_settings& settings, double caution);

/// <summary>The gap a precast needs (HH-0748 step 5): pit_gap_tiles, raised so the fastest monster (pit_closing_tiles_per_second) is still
/// short of the caster after the cast's frames and the longest release jitter: floor(speed x time) tiles walked, plus one to stand next to
/// it, plus one to spare.</summary>
/// <tags>magic, pit, gap, precast</tags>
int pit_gap(const magic_settings& settings, bot_time cast_frames_ms);

/// <summary>What a pit entry weighs (HH-0748 steps 5 and 6, design.md section 3, d-197 "Riskier").</summary>
struct pit_entry
{
	int group = 0;                   // prey in the group round its target (find_pit_group), every kind pit_kind_ok
	int players_near = 0;            // players within hunt.crowd_radius_tiles of the group's middle (HH-0740: a hard rule)
	bool vetoed = false;             // a contested or non-prey monster, or a kind that casts or shoots, stands in the group
	int hp = 0;
	int burst = 0;                   // the burst it foresees (HH-0702): the bail's HP line is not already crossed
	int max_hp = 1;
	int adjacent = 0;                // attackers next to it now (count_threat)
	bool outside_hitter = false;     // a monster outside the group hits it (it would bail at once)
	int health_potions = 0;
	bool poisoned = false;
	int sp = 0;                      // step 5b: SP for the runs back (pit_enter_sp_share of max_sp)
	int max_sp = 0;
	int mp = 0;
	int potion_mp = 0;               // what its mana potions would give (mana_in_potions)
	int area_mana = 0;               // the mana of its best area spell on the group's kind (best_area_spell); 0: none known
	double area_damage = 0.0;        // that spell's expected damage a cast on the kind (cast and hit chances in)
	double kind_hp = 1.0;            // the kind's average HP
	double group_threat = 0.0;       // the group's best hits summed
};

/// <summary>Why a pit does not start.</summary>
namespace pit_refusal
{
enum type : std::uint8_t
{
	none,
	off,             // pit_tactic off
	no_area_spell,   // it knows none it would cast
	small_group,     // under pit_min_group
	players,         // a player near the group
	vetoed,          // a monster the area must keep clear of, or one that casts or shoots, in the group
	hurt,            // HP under pit_enter_hp_share, or HP less the foreseen burst under pit_bail_hp_share
	ringed,          // pit_bail_adjacent attackers next to it already
	under_attack,    // a monster outside the group hits it
	potions,         // fewer than pit_enter_potions health potions
	poisoned,
	tired,           // SP under pit_enter_sp_share of max SP
	mana,            // MP and mana potions short of pit_min_area_casts area casts
	weak_spell,      // one cast does under pit_kill_share of the kind's HP
	threat,          // the group's best hits reach pit_max_threat_share of its max HP
};
}

/// <summary>The entry's own-state rules, cheap to ask before any group scan: HP at pit_enter_hp_share or more and HP less the foreseen burst
/// at pit_bail_hp_share or more (hurt), pit_enter_potions health potions or more, not poisoned, SP at pit_enter_sp_share of max SP or more
/// (step 5b). Reads hp, burst, max_hp, health_potions, poisoned, sp and max_sp only.</summary>
/// <tags>magic, pit, entry, risk</tags>
pit_refusal::type pit_vitals_refusal(const magic_settings& settings, const pit_entry& entry);

/// <summary>A pit_refusal's name for the logs.</summary>
std::string_view pit_refusal_name(pit_refusal::type why);

/// <summary>The entry hook (HH-0748 step 6): pit_tactic on, an area spell known, a group of pit_min_group prey with no player near and nothing
/// that vetoes, HP at pit_enter_hp_share or more, none of the bail's at-once reasons (HP less the burst under pit_bail_hp_share,
/// pit_bail_adjacent attackers next to it, a hitter outside the group), pit_enter_potions health potions or more, not poisoned, MP and mana potions paying
/// pit_min_area_casts area casts, one cast doing pit_kill_share of the kind's HP (0: off), and the group's best hits under
/// pit_max_threat_share of its max HP. The first rule that fails; none when the pit may start.</summary>
/// <tags>magic, pit, entry, risk</tags>
pit_refusal::type pit_refusal_of(const magic_settings& settings, const pit_entry& entry);

/// <summary>What a running pit's bail weighs (HH-0748 step 6).</summary>
struct pit_bail_view
{
	int hp = 0;
	int burst = 0;                   // the burst it foresees (HH-0702, survival_view::burst_damage)
	int max_hp = 1;
	int adjacent = 0;                // attackers next to it (count_threat)
	int mp = 0;
	int area_mana = 0;               // its best area spell's mana; 0: none
	int mana_potions = 0;
	int interrupts_in_row = 0;       // area casts cut off in a row (pit_cast_book)
	bool poisoned = false;
	int health_potions = 0;
	bool outside_hitter = false;     // a monster that is no pit member hits it (on_hit_idle does not run in phase pit)
	double late_share = 0.0;         // a late-bail slip (pit_slips::bail_late): the HP line drops this share, never under pit_bail_floor_share
};

/// <summary>Why a pit bails.</summary>
namespace pit_bail
{
enum type : std::uint8_t
{
	none,
	hp,               // foreseen HP (HP less the burst) under pit_bail_hp_share of its max
	surrounded,       // pit_bail_adjacent attackers next to it
	mana,             // MP short of one area cast and no mana potion
	interrupts,       // pit_bail_interrupts area casts cut off in a row
	poisoned,
	potions,          // no health potion left
	outside_hitter,   // hit by a monster outside the pit
};
}

/// <summary>A pit_bail's name for the logs.</summary>
std::string_view pit_bail_name(pit_bail::type why);

/// <summary>The bail rule (HH-0748 step 6, design.md section 3): the first reason that holds, in the order of pit_bail; none to go on. A bail
/// is the pack break-off (hunt_task::break_off) and holds new pits off for pit_retry_seconds.</summary>
/// <tags>magic, pit, bail, risk</tags>
pit_bail::type pit_bail_of(const magic_settings& settings, const pit_bail_view& view);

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

/// <summary>The aim at exactly one tile, under pit_best_aim's rules (outside the caster's own reach, inside the cast range, a square scan_area
/// does not veto, a monster in it); nullopt when the tile breaks one. An id-aim slip aims here, so a slip never lifts a veto.</summary>
/// <tags>magic, pit, aim, area</tags>
std::optional<pit_aim> pit_aim_at(tile_pos self, int reach, int clearance, const std::vector<tile_pos>& players, const std::vector<area_neighbour>& monsters,
	tile_pos aim);

/// <summary>A pit's intelligence slips (HH-0748 step 8, design.md section 6), rolled once as it would start, each through wits::slips: they
/// make a pit worse, never unsafe (the aim vetoes, the caster's own reach and the bail floor hold under every one).</summary>
/// <tags>magic, pit, intelligence, mistakes</tags>
struct pit_slips
{
	bool skip = false;          // passes the pit chance up (no pit)
	int stack_short = 0;        // releases with this many fewer stacked than area_min_targets (pit_view::stack_short)
	bool id_aim = false;        // aims at the nearest member's own tile (pit_aim_at) instead of the best tile; the best when that tile fails
	int gap_short = 0;          // tiles the gap falls short (pit_slip_gap)
	double bail_late = 0.0;     // share of max HP the bail line drops (pit_bail_view::late_share)
	bool habit_shield = false;  // shields on the pull with no hitters (shield_threat::habit)

	/// <summary>Whether any slip was rolled.</summary>
	bool any() const;
	/// <summary>The slips past skip, for the mistake line; empty for none.</summary>
	std::string describe() const;
};

/// <summary>Rolls a pit's slips: skip first (then nothing else); a fewer-stacked slip of wits::count up to pit_slip_stack_max (and
/// area_min_targets - 1); a gap up to pit_slip_gap_tiles_max tiles short; a late bail of wits::grow(pit_slip_bail_mild, pit_slip_bail_gross)
/// of the way from pit_bail_hp_share to pit_bail_floor_share. At intelligence 1 nothing is drawn and nothing slips.</summary>
/// <tags>magic, pit, intelligence, mistakes</tags>
pit_slips roll_pit_slips(const magic_settings& settings, const wits& wit, std::mt19937& random);

/// <summary>The gap a gap slip leaves: gap less gap_short, never under 2 (a member a tile off would cut every cast).</summary>
int pit_slip_gap(int gap, const pit_slips& slips);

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
	stamina,     // a run back was due with SP under pit_min_sp (a walk back needs none)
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
	int nearest_coming = 1000;  // tiles to the nearest member coming at it (step 5b: only that one makes a walk back a run)
	int gap = 4;                // pit_gap
	int sp = 0;
	bool has_spell = false;     // an area spell it has the MP for
	bool walking = false;       // a walk back is under way
	bool casting = false;       // a cast is out that is no held pit cast (a tag, a shield, a release waiting for its answer)
	bool holding = false;       // a pit precast is out or open
	int best_count = 0;         // pit_best_aim's count now (0: no aim)
	int stack_short = 0;        // a fewer-stacked slip (pit_slips): releases at area_min_targets less this, never under 1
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
	bool run = false;   // a walk back runs (a member coming at it deep inside the gap, pit_run_inside_tiles); else it walks, at no SP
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
	int interrupts_in_row = 0;                   // of them, since the last area release (pit_bail_interrupts)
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

/// <summary>A known area spell as the pit weighs it: its id, mana and expected damage a cast on one kind.</summary>
struct area_spell_pick
{
	int magic_id = -1;
	int mana = 0;
	double damage = 0.0;
};

/// <summary>The known area attack spell it would cast (cast chance at min_cast_chance) with the most expected damage a cast on npc (spell_damage
/// times the cast and hit chances), whatever its MP now (the mana rules weigh that); nullopt when it knows none.</summary>
std::optional<area_spell_pick> best_area_spell(const magic_settings& settings, const game_data& data, const bot_character& character, const npc_info& npc);

/// <summary>The mana a pit's area casts are counted at (pit_min_area_casts): the dearer of the spell the pit would cast (choose_group_spell over
/// the group) and the strongest one (best_area_spell, the kill share's), so neither runs short; 0 when either is missing (no pit).</summary>
int pit_cast_mana(const game_data& data, const std::optional<area_spell_pick>& strongest, const std::optional<group_choice>& pit_spell);

/// <summary>Spot ranking for pits (HH-0748 step 7): the seconds of casting a pit spends per monster of this kind on a group of pit_min_group,
/// one cast_cycle a cast (the area casts to kill one at the strongest spell's expected damage, over the group each cast hits), when step 6's
/// entry (pit_refusal_of) would let the character start one there as it arrives (full HP, no burst, no player, nothing vetoing, its MP and
/// potions, the group's best hits); nullopt when it would be refused, or the kind is no pit prey (not prey, a training dummy, casts or hits
/// from gap), or area spells are off.</summary>
/// <remarks>Counts the area casts only: the tags, the walks back and the holds a real pit spends are left out, so it is an optimistic prior
/// that the measured exp per hour (blended_exp_per_hour) corrects.</remarks>
/// <tags>magic, pit, spots, ranking</tags>
std::optional<double> pit_kill_seconds(const magic_settings& settings, const game_data& data, const bot_character& character, int potion_mp,
	int health_potions, const npc_info& npc, bot_time cast_cycle, int gap);

/// <summary>The tag spell (design.md section 3): the known spot attack spell (no area) of least mana it has the MP for and would cast. nullopt
/// for none.</summary>
std::optional<int> cheapest_spot_spell(const magic_settings& settings, const game_data& data, const bot_character& character);

} // namespace hb::bot_host
