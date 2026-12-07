// bot_pack.h: fighting at the edge of a pack (HH-0686): counting the monsters at the bot and closing in, preferring a target at the
// edge of a group, stepping back to a wall or corridor and breaking off before HP is low. Pure: --brain-check runs it on made-up states.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_intelligence.h"
#include "bot_map.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <vector>

namespace hb::bot_host
{

struct seen_entity;

/// <summary>One monster (prey) in view as the pack rules read it.</summary>
/// <tags>hunt, pack, threat</tags>
struct pack_npc
{
	std::uint16_t id = 0;
	tile_pos tile;
	int max_damage = 0;
	bool attacking = false;   // next to the bot and swung at it lately (hunt_task::attacks_me)
	bool closing = false;     // closing_in: walking at the bot
	int hp_left = 1;          // its kind's average HP less the damage seen on it, at least 1 (HH-0697: the weakest opens a ring first)
};

/// <summary>The threat round the bot now: the attackers next to it, the monsters closing in, the sums of their best hits and where
/// they stand on average (what a break-off walks away from).</summary>
/// <tags>hunt, pack, threat</tags>
struct threat_count
{
	int adjacent = 0;          // next to it: attacking, or walked up to it
	int closing = 0;           // two tiles or more away and walking at it
	int adjacent_damage = 0;
	int closing_damage = 0;
	tile_pos centre;           // of the counted monsters; the bot's own tile when none

	int engaged() const { return adjacent + closing; }
	int damage() const { return adjacent_damage + closing_damage; }
};

/// <summary>Whether an NPC is walking at the bot: closing_min_steps or more steps towards it in a row, the last within
/// closing_memory_ms, 1..closing_radius_tiles away, and no player sign in the courtesy window (it fights someone else).</summary>
/// <tags>hunt, pack, threat</tags>
bool closing_in(const seen_entity& npc, tile_pos self, bot_time now, const pack_settings& settings);

/// <summary>Counts the pack: a monster next to the bot when attacking or closing, one farther off when closing; the rest are idle.</summary>
/// <tags>hunt, pack, threat</tags>
threat_count count_threat(const std::vector<pack_npc>& pack, tile_pos self);

/// <summary>The attackers next to it a bot of this caution lets stand: max_adjacent_base - per_caution x caution, at least 1.</summary>
double adjacent_limit(const pack_settings& settings, double caution);

/// <summary>The engaged count a bot of this caution breaks off at: disengage_base - per_caution x caution, at least 2.</summary>
double disengage_limit(const pack_settings& settings, double caution);

/// <summary>Whether to step back: more attackers next to it than adjacent_limit, whose best hits sum to back_off_min_threat_share of
/// its HP now or more.</summary>
/// <tags>hunt, pack, back-off</tags>
bool should_back_off(const threat_count& threat, int hp, const pack_settings& settings, double caution);

/// <summary>Whether to break off: the engaged count less missed (closing monsters it failed to count, a slip) at disengage_limit or
/// more, and their best hits summing to disengage_min_threat_share of its HP now or more.</summary>
/// <tags>hunt, pack, disengage</tags>
bool should_disengage(const threat_count& threat, int hp, const pack_settings& settings, double caution, int missed = 0);

/// <summary>A target's neighbours: the monsters within neighbour_radius_tiles of it, not it and not already engaged with the bot (those
/// are counted in the threat), and the sum of their best hits.</summary>
/// <tags>hunt, pack, target</tags>
struct pack_neighbours
{
	int count = 0;
	int damage = 0;
};
pack_neighbours neighbours_of(const std::vector<pack_npc>& pack, const pack_npc& target, const pack_settings& settings);

/// <summary>The factor a target's value takes for its neighbours: 1 / (1 + edge_weight x count). A monster at the edge of a group (or
/// alone) keeps its value.</summary>
double edge_factor(int neighbours, const pack_settings& settings);

/// <summary>Whether pulling a target would bring a pack it breaks off from: the break-off test on the threat now (engaged monsters in
/// full) plus the target (when not engaged yet) and its idle neighbours at idle_neighbour_weight each.</summary>
/// <tags>hunt, pack, target</tags>
bool pulls_pack(const threat_count& threat, const pack_npc& target, const pack_neighbours& around, int hp, const pack_settings& settings,
	double caution);

/// <summary>The values a scan chooses by: an exempt candidate (one hitting the bot) keeps its value; a pull that brings a pack is -1 (no
/// candidate) while some other candidate would not, else (a dense spawn: every pull would) each keeps its value times edge_factor of its
/// neighbours, so the edge of the spawn is taken and the break-off judges what actually comes. Parallel vectors.</summary>
/// <tags>hunt, pack, target</tags>
std::vector<double> pack_values(const std::vector<double>& values, const std::vector<int>& neighbours, const std::vector<bool>& pulls,
	const std::vector<bool>& exempt, const pack_settings& settings);

/// <summary>Whether a tile is fewer than tiles steps from any of others (a break-off keeps clear of monsters outside its pack).</summary>
bool near_any(tile_pos tile, const std::vector<tile_pos>& others, int tiles);

/// <summary>Where to step back to: a tile back_off_min..max steps away, usable, never next to a pack monster, with the best of
/// 2 x its distance from the nearest pack monster (capped past the walk) less its open sides (the 8 tiles round it that open says can
/// be stood on: a wall or a corridor lets fewer reach it); a tie goes to the nearer tile, then to the first found. nullopt when no tile
/// qualifies. Deterministic: draws nothing.</summary>
/// <tags>hunt, pack, back-off</tags>
std::optional<tile_pos> back_off_tile(tile_pos self, const std::vector<tile_pos>& pack, int min_tiles, int max_tiles,
	const std::function<bool(tile_pos)>& usable, const std::function<bool(tile_pos)>& open);

/// <summary>The open sides of a tile: those of its 8 neighbours open says can be stood on.</summary>
int open_sides(tile_pos tile, const std::function<bool(tile_pos)>& open);

/// <summary>Whether a flight's walk got anywhere (HH-0697 review): it took a confirmed step. Only such a flight counts towards leaving the
/// spot (disengage_leave_count); one that took none makes the next try wait escape.leg_retry_ms.</summary>
/// <tags>hunt, pack, flight</tags>
constexpr bool flight_walked(int steps_confirmed) { return steps_confirmed > 0; }

/// <summary>Whether a walk out of a closing ring counts towards leaving the spot (HH-0697): the episode's first try counts at once, walked
/// or not (rings whose walk-outs keep going nowhere still drive it off the spot); later tries count only when they took a step.</summary>
/// <tags>hunt, pack, flight</tags>
constexpr bool box_in_flight_counts(bool first_of_episode, int steps_confirmed) { return first_of_episode || flight_walked(steps_confirmed); }

/// <summary>Whether the bot is about to be boxed in (HH-0697): some of its 8 sides still free, box_in_free_sides or fewer, with
/// box_in_min_adjacent or more attackers next to it (the live run's refills came with 0 or 1 closing, so closers are not required). 0
/// free sides is boxed in already (break_out_scores), not this. The hunt does not ask it while it holds at a back-off tile.</summary>
/// <tags>hunt, pack, box-in</tags>
bool box_in_risk(int free_sides, const threat_count& threat, const pack_settings& settings);

/// <summary>The break-out scores of a boxed-in bot (HH-0697), parallel to pack: 1 / hp_left for a monster next to it (the one with the
/// least HP left dies first and frees its tile), less a hair per point of its best hit so a tie goes to the weaker hitter; -1 for one not
/// next to it (no candidate). The chosen is the best; wits::worse_pick takes a slip's from the same scores.</summary>
/// <tags>hunt, pack, box-in, escape</tags>
std::vector<double> break_out_scores(const std::vector<pack_npc>& pack, tile_pos self);

/// <summary>The best of break_out_scores (ties to the lower index); nullopt when nothing is next to the bot.</summary>
/// <tags>hunt, pack, box-in, escape</tags>
std::optional<std::size_t> break_out_target(const std::vector<double>& scores);

/// <summary>The break-out's next target after current went dry (HH-0697 review): the best (break_out_target) while dry_swings is under
/// dry_limit (hunt_task::max_dry_swings), else the best of the other candidates; current again when there is no other.</summary>
/// <tags>hunt, pack, box-in, escape</tags>
std::optional<std::size_t> break_out_after_dry(const std::vector<double>& scores, std::size_t current, int dry_swings, int dry_limit);

/// <summary>The slip of a break-off decision (HH-0688): closing monsters not counted, rolled once when the pack first reaches the limit;
/// one for a bright bot, up to every one closing for a new player (wits::count). 0 without a roll when nothing is closing (there is none
/// to miss) or at intelligence 1. Its HP is the net: the escape still comes at its flee line.</summary>
/// <tags>hunt, pack, intelligence, mistakes</tags>
int missed_closers(const wits& mind, std::mt19937& random, const threat_count& threat);

} // namespace hb::bot_host
