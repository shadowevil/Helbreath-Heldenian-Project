// bot_planner.h: the brain's pure decisions (HH-0655 plan section 1): which monster to fight, whether a player has it, whether an item
// is worth carrying, how fast to swing and where to hunt. No network, no clock of their own: --brain-check runs them on made-up states
// against the real game data.

#pragma once

#include "bot_clock.h"
#include "bot_map.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::bot_host
{

class game_data;
struct bot_character;
struct item_info;
struct map_info;
struct monster_stats;
struct npc_info;
class world_data;

/// <summary>Whether a monster is game for a bot at all: it gives exp (shopkeepers, guards and town NPCs give none) and is no boss.</summary>
/// <tags>planner, prey, monsters</tags>
/// <remarks>Side is not a test: rabbits and cats are side 0 like the shopkeepers (npc_configs). Bosses: dragon 34, gargoyle 38,
/// centaur 39, abaddon 48 (HH-0655 plan section 2).</remarks>
bool is_prey(const npc_info& npc);

/// <summary>The share of its swings score_target takes as hits before it has learnt a monster (a spell's damage, which carries its own
/// chances, is divided by it, HH-0668).</summary>
constexpr double prior_hit_chance = 0.6;

/// <summary>The bot as a fighter, as the target score needs it.</summary>
/// <tags>planner, target score</tags>
struct fighter
{
	int level = 1;
	int hp = 1;                    // now
	int max_hp = 1;
	double damage_per_swing = 1.0; // the average of its weapon's dice (or its fists), before misses
	bot_time swing_ms = 700;       // between swings
	double caution = 0.5;          // the personality trait, 0..1
};

/// <summary>What the bot knows of its weapon arm: the swing time and the average damage of a swing.</summary>
/// <tags>planner, weapon, swing time</tags>
struct weapon_arm
{
	bot_time swing_ms = 624;   // calc::swing_time(attack delay): the server's honest minimum for a swing
	double damage = 1.0;
	int item_id = 0;           // the equipped weapon, 0 for fists
};

/// <summary>The bot's weapon arm: its equipped weapon (right hand or both hands) by its items row, else its fists.</summary>
/// <tags>planner, weapon, swing time</tags>
/// <remarks>The swing time is calc::swing_time of the attack delay the server last reported (stat snapshots, notify_sender.cpp) when
/// it was for this weapon, else of the server's rule (item_manager.cpp: attack delay = swing speed - STR / 13, at least 0).
/// Weapon damage: item_effect_value1 dice of item_effect_value2 sides plus value3 (the server's weapon dice, unverified for every
/// weapon type); fists fist_damage.</remarks>
weapon_arm weapon_of(const game_data& data, const bot_character& character);

/// <summary>The average bare-hand hit: the server rolls dice(1, STR / 12), at least 1 (combat_manager.cpp attack setup).</summary>
/// <tags>planner, weapon, fists</tags>
double fist_damage(int str);

/// <summary>The bag slot of the best weapon the bot could equip now (unequipped, durability left, its level, STR for the weight, no
/// gender limit, no bow, not among the refused slots); -1 when there is none.</summary>
/// <tags>planner, weapon, equip</tags>
/// <remarks>Some of the server's checks only (item_manager.cpp equip_item_handler): others, such as an item's own stat need (INT for
/// Stormbringer), are not known here, so a refusal the bot noticed (refused) is passed in. For a weapon, effect values 4-6 are its
/// dice against large monsters, not a stat need. HH-0664: the starter dagger wears 1 durability a landed hit (300 in all,
/// combat_manager.cpp attack_wear_weapon) and is unequipped when it breaks.</remarks>
int usable_weapon_slot(const game_data& data, const bot_character& character, const std::vector<int>& refused = {});

/// <summary>Whether the character has the weapon's skill (items.related_skill) above 0, or the weapon needs none (-1). A skill at 0 never
/// trains (skill_manager.cpp calculate_ssn_skill_index) and adds nothing to the hit ratio (item_manager.cpp calc_total_item_effect), so
/// such a weapon wants its manual first (bot_errands.h).</summary>
/// <tags>planner, weapon, skill</tags>
bool knows_weapon_skill(const bot_character& character, const item_info& weapon);

/// <summary>The equipped weapon (right hand or both hands) by its items row; 0 for fists.</summary>
/// <tags>planner, weapon</tags>
int equipped_weapon(const game_data& data, const bot_character& character);

/// <summary>A target's verdict: eligible or not (and why not), and its value, risk and expected fight time.</summary>
/// <tags>planner, target score</tags>
struct target_score
{
	bool eligible = false;
	std::string_view why_not;      // empty when eligible
	double value = 0.0;            // exp per second of fighting and walking, after risk
	double risk = 0.0;             // the share of the bot's HP the fight is expected to cost
	double seconds_to_kill = 0.0;
};

/// <summary>Scores a monster at distance tiles: score = exp_mid x multiplier / (seconds to kill + walk) x (1 - risk), where risk =
/// expected hits taken x damage per hit / HP now (HH-0655 plan section 3).</summary>
/// <tags>planner, target score, risk</tags>
/// <remarks>Learned monster_stats (5 samples or more) replace the priors for swings to kill (never below hp_mid / damage_per_swing, as
/// they may come from a better weapon) and damage per hit. The prior: hp_mid /
/// (damage_per_swing x 0.6 hits) swings, one monster swing per 1.2 s landing half the time for its average damage. Not eligible: not
/// prey, a single hit at its maximum could kill the bot, or the risk is past 0.8 - 0.5 x caution.</remarks>
target_score score_target(const npc_info& npc, const monster_stats* learned, const fighter& me, int distance);

/// <summary>What the bot saw of a monster that tells whether a player is fighting it, and since when.</summary>
/// <tags>planner, courtesy</tags>
/// <remarks>A player sign: a player's swing at its tile, its swing at a player's tile, or damage on it no swing of the bot's explains
/// (a spell or an arrow leaves no attack entry on the monster's tile). Signs run together while they come less than courtesy_ms
/// apart; player_since_ms is the first of the current run, player_last_ms the latest.</remarks>
struct engagement
{
	std::optional<bot_time> player_since_ms;
	std::optional<bot_time> player_last_ms;
	std::uint16_t player_id = 0;                // the player of the first sign when an attack entry named one; 0 unknown
	std::optional<bot_time> damaged_ms;         // its last damage entry, from anyone
	std::optional<bot_time> own_first_swing_ms; // the bot's first swing at it; nullopt before it has struck
	bool player_adjacent = false;               // a player stands next to it now
	std::uint16_t own_id = 0;                   // the bot's object id, for a tie
};

/// <summary>Whether a player (another bot counts as one) has this monster: courtesy (d-159), so the bot never takes a player's kill.
/// Whoever strikes first keeps it; whoever joins later yields.</summary>
/// <tags>planner, courtesy, first strike</tags>
/// <remarks>Before its first swing the bot yields to any sign of the last courtesy_ms, to any damage on it in that time and to a
/// player standing next to it. Once it has struck it fights on unless a player's run of signs, still going, began clearly first:
/// more than first_strike_tie_ms before its own first swing. Within that, the lower object id keeps it (both sides judge alike);
/// a sign with no player id (damage) never wins a tie. A player who joined later or only walks by does not stop it.</remarks>
bool player_engaged(const engagement& seen, bot_time now);
constexpr bot_time courtesy_ms = 5000;
// Each side measures the other's first swing late by the network: two bots both judge "I struck first" only if that lateness passes
// this margin, so it sits well above any local delay (HH-0664 review N1)
constexpr bot_time first_strike_tie_ms = 1300;

/// <summary>Whether the bot should break off a fight and walk away: HP below a share of its maximum that caution raises (15% to 40%),
/// or below two of the monster's best hits.</summary>
/// <tags>planner, retreat, risk</tags>
/// <remarks>A first cut (HH-0664 review): potions and resting come with B4.</remarks>
bool should_retreat(int hp, int max_hp, double caution, int npc_max_damage);

/// <summary>Whether a fight has run so far past its expected time that the monster will not die for it: longer than
/// fight_overrun_factor times score_target's seconds to kill, and never less than fight_overrun_floor_ms.</summary>
/// <tags>planner, combat, give up</tags>
/// <remarks>HH-0664 live run: a slime (2.2 s expected) took 2540 confirmed swings over 33 minutes without dying, and the bot never
/// left it. A rabbit (4.0 s expected) killed in 14.1 s is an ordinary slow kill, so the bound is wide.</remarks>
bool fight_overrun(bot_time fight_ms, double expected_seconds);
constexpr bot_time fight_overrun_floor_ms = 30000;
constexpr double fight_overrun_factor = 10.0;

/// <summary>Why a hunt left a target; it decides whether the monster hitting the bot may be taken again before its ignore time.</summary>
/// <tags>planner, combat, give up</tags>
namespace give_up
{
	enum type : std::uint8_t
	{
		lost,         // out of sight, not reached, no free tile next to it
		retreat,      // low HP
		ending,       // the hunt stops
		courtesy,     // a player has it
		dry_swings,   // swings without damage
		too_fast,     // the server refused its swings as too fast
		overrun,      // fight_overrun: it does not die
		pack,         // a pack aggroed round the bot (HH-0686): it broke off to re-engage later
	};
}

/// <summary>Whether a monster that hits the bot may be fought again before its ignore time is out: only after leaving it for reasons
/// of place or HP (lost, retreat, ending, pack). The others hold, or an attacker would undo the give-up on every hit (HH-0664 review 3).</summary>
/// <tags>planner, combat, give up</tags>
bool attacker_overrides(give_up::type why);

/// <summary>Whether a rise in the target's damage entries may be the bot's own landed hit, which should wear its weapon (an equip's
/// confirmation, bot_session::note_landed_hit): it swung since the last rise, and nobody else (a player's signs, damage beyond its own
/// swings) hit the target in the courtesy window.</summary>
/// <tags>planner, combat, equip</tags>
/// <remarks>HH-0664 review 1: another attacker's hits once read as its own, so a working weapon was refused for the session.</remarks>
bool own_landed_hit(int swings, int swings_at_last_hit, bool others_hitting);

/// <summary>Whether a watched weapon equip is confirmed by wear: its durability moved since the equip, and it is still equipped or wore
/// out on that hit (durability 0: ItemDurabilityEnd took it off, which is no refusal; HH-0664 review 2).</summary>
/// <tags>planner, equip</tags>
bool equip_worn_in(bool equipped, int durability, int durability_at_equip);

/// <summary>The bag slots of refused equips, kept as (slot, item id), whose slot still holds that item: a slot refilled with another
/// item may be tried (HH-0664 review 3).</summary>
/// <tags>planner, equip</tags>
std::vector<int> refused_slots(const bot_character& character, const std::vector<std::pair<int, int>>& refused);

/// <summary>Whether equipping at position (hb::shared::item::EquipPos) takes off an item worn at worn, as the client's unequip_slot
/// calls and the server's equip_item_handler release: the same position; a two-hander and either hand; a full-body robe and the armour
/// pieces.</summary>
/// <tags>planner, equip</tags>
bool equip_displaces(int position, int worn);

/// <summary>A target score factor from the bot's record against a monster kind on this hunt: (damaged + 1) / (damaged + undamaged +
/// 1), where damaged counts monsters its hits hurt and undamaged those it left because its hits did nothing.</summary>
/// <tags>planner, target score, damage</tags>
/// <remarks>HH-0664: elvfarm slimes often absorb physical damage (special ability 3), and a bare-hand hit of 1 does 0 to them. A kind
/// that keeps absorbing its hits drops down the list; one it has hurt keeps its score.</remarks>
double damage_record_factor(int damaged, int undamaged);
constexpr int max_zero_damage_hits = 5;   // landed hits in a row that did 0 damage before the monster is left for good

/// <summary>The tiles to walk away to when the hunting spot has none: within reach of from (2 or more steps), at least min_from from
/// away_from, and usable; min_from steps down to 2 until some tile qualifies. Empty when none does.</summary>
/// <tags>planner, retreat, walk away</tags>
/// <remarks>HH-0664 review 3: slime spots are 8-14 x 7-8 tiles, so a tile 6 from an attacker inside the spot often does not exist.</remarks>
std::vector<tile_pos> walk_away_tiles(tile_pos from, tile_pos away_from, int min_from, int reach,
	const std::function<bool(tile_pos)>& usable);

/// <summary>A scan's view of one monster: a target it may take, or one its HP holds it back from (it rests, which is no want of
/// prey), or neither.</summary>
/// <tags>planner, target score, retreat</tags>
struct prey_check
{
	target_score score;               // eligible when it may take it
	bool held_back_by_hp = false;     // prey it would retreat from at once (should_retreat with its hits and others_max_damage)
};

/// <summary>Checks a monster for a scan: not prey, held back by HP (the bot's HP against this monster's best hit plus
/// others_max_damage, the monsters already next to the bot), or scored by score_target.</summary>
/// <tags>planner, target score, retreat</tags>
prey_check check_prey(const npc_info& npc, const monster_stats* learned, const fighter& me, int distance, int others_max_damage);

/// <summary>The scores a target slip (HH-0688) takes its runner-up from (bot_intelligence.h runner_up): each candidate's value, or -1
/// (no candidate) for a value of 0 or less; and when any candidate is attacking the bot, -1 for every one that is not, so a slip never
/// leaves an attacker unanswered.</summary>
/// <tags>planner, target score, intelligence, mistakes</tags>
std::vector<double> slip_target_scores(const std::vector<double>& values, const std::vector<bool>& attacking);

/// <summary>A kill credited to the bot: its own target, which it swung at and no player had.</summary>
/// <tags>planner, loot, courtesy</tags>
struct own_kill
{
	std::uint16_t npc_id = 0;
	int config_id = -1;
	tile_pos tile;
	bot_time at_ms = 0;   // when the bot heard of the death
};

/// <summary>Whether a ground item is the bot's to take: an ItemDrop it saw come from one of its own kills of the last loot_window_ms,
/// seen within drop_match_ms of that death (an NPC id the server reuses names another monster later). Anything else (another
/// player's kill or drop, an item from a map block) is never its (courtesy, d-159).</summary>
/// <tags>planner, loot, courtesy</tags>
bool own_drop(int source_npc, bool dropped, bot_time seen_ms, const std::vector<own_kill>& kills, bot_time now);
constexpr bot_time loot_window_ms = 20000;

/// <summary>Keep the item or leave it on the ground, and why.</summary>
/// <tags>planner, loot, judge item</tags>
enum class keep_verdict : std::uint8_t
{
	keep,
	leave,
};

struct item_judgement
{
	keep_verdict verdict = keep_verdict::leave;
	std::string_view reason;
};

/// <summary>Whether a looted item is worth carrying (HH-0655 plan section 3): gold always; consumables up to a stack of 10; anything
/// else by sell price per stone against greed. Never past the carry weight, and never into the last free bag slots (a reserve of 8 down
/// to 2 as greed rises) unless it joins a stack. Bag selling comes in B5.</summary>
/// <tags>planner, loot, judge item</tags>
/// <remarks>Weights: an items row's weight is in thousandths of a stone and a stack weighs weight x count; the carry limit is the
/// max_load formula in stones x 1000 (player_stats.cpp calc_max_load), what bot_character::max_load holds before the x 1000.</remarks>
item_judgement judge_item(const game_data& data, const bot_character& character, int item_id, int count, double greed);

/// <summary>The weight the bag holds, in the items' thousandths of a stone.</summary>
/// <tags>planner, weight</tags>
long long carried_weight(const game_data& data, const bot_character& character);

/// <summary>One monster kind at a spot and how many of it are about: the spot's own spawns, or kinds that reach it from around
/// (HH-0669: a spawn area nearby, the map's random generator).</summary>
/// <tags>planner, hunting spot, spawn</tags>
struct mix_entry
{
	int npc_config_id = 0;
	double weight = 0.0;      // monsters of the kind about the spot (random_mix: its share of the spawns)
	bool roaming = false;     // reaches the spot from around it; not the spot's own spawn
	bool operator==(const mix_entry&) const = default;
};

/// <summary>A place to hunt: one spawn area (map_spot_mob_generators) of one monster, or one cell of a map whose random generator
/// spawns a mix anywhere on it (HH-0669, bot_spots.h).</summary>
/// <tags>planner, hunting spot</tags>
struct hunting_spot
{
	std::string map;
	int x = 0;
	int y = 0;
	int width = 0;
	int height = 0;
	int npc_config_id = 0;     // the spawn area's monster; a random cell's most common kind
	int max_mobs = 0;          // a random cell's: its share of the map's living monsters
	bool random_cell = false;  // a random generator's cell: mix holds the kinds and their shares
	std::vector<mix_entry> mix;
	bool contains(tile_pos tile) const { return tile.x >= x && tile.y >= y && tile.x < x + width && tile.y < y + height; }
	/// <summary>"map x,y": the spot's key in the logs, the brain file (map, cell_x, cell_y) and the progress CSV.</summary>
	std::string key() const;
};

/// <summary>The exp a kill of this monster gives a character of this level, on average: exp_mid times the server's low-level multiplier
/// (3.0 at 1, 1.0 from 80; player_progression.cpp get_exp).</summary>
/// <tags>planner, exp</tags>
double kill_exp(const npc_info& npc, int level);

/// <summary>Whether a map's level range lets a character of this level stay: at its level_limit or above, and margin levels or more
/// below its upper_level_limit (the server recalls past it, connection_monitor.cpp). A map world.db lacks is let in.</summary>
/// <tags>planner, level band</tags>
bool map_admits_level(const world_data& world, std::string_view map, int level, int margin = 0);

/// <summary>Whether a monster is too strong to go near: two hits at its maximum kill the bot, or the stone golem (below level 6) and
/// giant ant (below level 4) overrides.</summary>
/// <tags>planner, danger</tags>
bool is_dangerous(const npc_info& npc, int level, int max_hp);

/// <summary>An area to keep out of: a spawn area of a monster too strong for the bot, grown by danger_margin tiles.</summary>
/// <tags>planner, danger</tags>
struct danger_zone
{
	std::string map;
	int x0 = 0;
	int y0 = 0;
	int x1 = 0;   // inclusive
	int y1 = 0;
	int npc_config_id = 0;
	bool contains(std::string_view on_map, tile_pos tile) const { return on_map == map && tile.x >= x0 && tile.y >= y0 && tile.x <= x1 && tile.y <= y1; }
	/// <summary>Whether a width x height rectangle at (x, y) on a map overlaps the zone.</summary>
	bool overlaps(std::string_view on_map, int x, int y, int width, int height) const
	{
		return on_map == map && x <= x1 && x + width - 1 >= x0 && y <= y1 && y + height - 1 >= y0;
	}
};
constexpr int danger_margin = 8;

/// <summary>The spawn areas on maps that are too dangerous: a monster whose two hits at its maximum would kill a bot of this max HP, a
/// stone golem (13) below level 6 (the plan's override for arefarm, whatever the HP), or a giant ant (3) below level 4 (HH-0666).</summary>
/// <tags>planner, danger</tags>
std::vector<danger_zone> danger_zones(const game_data& data, const std::vector<std::string>& maps, int level, int max_hp);

/// <summary>Whether a tile is in any of the zones.</summary>
bool in_danger(const std::vector<danger_zone>& zones, std::string_view map, tile_pos tile);

/// <summary>The farm of a home town: arefarm for aresden, elvfarm for elvine; empty for any other.</summary>
std::string home_farm_of(std::string_view town);

/// <summary>The city hall of a home town: cityhall_1 for aresden, cityhall_2 for elvine; empty for any other.</summary>
/// <tags>planner, citizenship</tags>
std::string cityhall_of(std::string_view town);

/// <summary>Whether a character would join a town now if it could: level citizenship_level or more and still a traveller (location
/// NONE). A location not yet known (empty) is not a traveller.</summary>
/// <tags>planner, citizenship</tags>
bool wants_citizenship(int level, std::string_view location);
constexpr int citizenship_level = 5;   // d-161: 2.20's RequestCivilRightHandler, as player_progression.cpp request_civil_right_handler

/// <summary>Why a citizenship request must not go out now; empty when it may. It may only from the home town's city hall, its maps row's
/// location the home town, at citizenship_level or more, as a traveller.</summary>
/// <tags>planner, citizenship, safety</tags>
/// <remarks>The server checks only the level and NONE, then writes the current map's location_name into the character for good
/// (player_progression.cpp request_civil_right_handler); asked on default it makes the character a citizen of "default", on the other
/// town's maps a citizen of that town. So the map is checked here, again at the moment of sending (a death moves a traveller to
/// default).</remarks>
std::string_view citizenship_refusal(int level, std::string_view location, std::string_view map, const map_info* map_row,
	std::string_view home_town);

} // namespace hb::bot_host
