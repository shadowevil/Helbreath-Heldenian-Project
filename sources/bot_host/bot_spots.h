// bot_spots.h: where to hunt (HH-0655 B7, HH-0669): the catalogue of every hunting spot in the world, the exp per hour a bot expects at
// each (a prior from the spawn mix, blended with what it measured there over its sessions), danger and curiosity, level bands, how deep
// it may go for what it carries, and William's paid teleport. Pure functions over the game data, so --brain-check runs them.

#pragma once

#include "bot_clock.h"
#include "bot_planner.h"
#include "bot_shared.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

class game_data;
class map_cache;
class world_data;
struct bot_character;
struct death_record;
struct magic_settings;
struct monster_stats;
struct spot_stats;
struct travel_settings;

/// <summary>Every hunting spot in the world (HH-0669): each spawn area (map_spot_mob_generators; generators on one rectangle make one
/// spot of their kinds) and each cell of a map with a random generator, on the maps the server loads. Built once, when first asked, from world.db and the .amd tile maps; shared by every bot.</summary>
/// <tags>spots, catalogue</tags>
/// <remarks>A random map is cut into travel.cell_tiles squares inside the server's edge margin; a square with less than
/// min_cell_walkable_share walkable tiles is no spot. Each spot's mix also lists, as roaming, the monsters within spot_reach_tiles of it:
/// spawn areas by the share of their area inside, and for a spawn area on a random map the generator's monsters on the walkable tiles
/// inside (a random cell's mix is in monsters alive there, so the two weigh alike). Which spots a bot may use is rank_spots's business (level band, side, danger,
/// avoid_maps, depth). Main thread only, like the map cache.</remarks>
class spot_catalogue
{
public:
	spot_catalogue(const game_data& data, map_cache& maps, const travel_settings& settings);

	/// <summary>The spots, built on the first call (main makes it before any session starts, and logs the count and time).</summary>
	const std::vector<hunting_spot>& spots();
	/// <summary>The spot with this key ("map x,y"); nullptr when there is none.</summary>
	const hunting_spot* find(std::string_view key);

private:
	void build();

	const game_data& m_data;
	map_cache& m_maps;
	const travel_settings& m_settings;
	bool m_built = false;
	std::vector<hunting_spot> m_spots;
};

/// <summary>How a caster fights one monster kind, for the ranking (HH-0687): its fighter by its best spell for the kind (bot_magic.h
/// spell_fighter at full MP), and whether its full MP and mana potions pay for the kill (magic.spot_mana_cover).</summary>
/// <tags>spots, ranking, magic</tags>
struct spell_fit
{
	fighter me;
	bool enough_mana = true;
	std::optional<double> pit_kill_seconds;   // HH-0748 step 7: a pit's casting seconds a kill on a group (bot_pit.h pit_kill_seconds);
	                                          // nullopt when it would not pit the kind
};

/// <summary>What a spot needs for the pit rate (HH-0748 step 7), from the magic settings: pit_min_group prey within pit_group_radius_tiles of
/// one tile, and the gap that decides which kinds a pit can hold (pit_kind_ok).</summary>
/// <tags>spots, ranking, magic, pit</tags>
struct pit_spot_rules
{
	int group = 0;
	int radius_tiles = 0;
	int gap = 0;
};

/// <summary>The pit_spot_rules of the magic settings and the cast frames (pit_gap); nullopt when pit_tactic or area_spells is off.</summary>
/// <tags>spots, ranking, magic, pit</tags>
std::optional<pit_spot_rules> pit_spot_rules_of(const magic_settings& magic, bot_time cast_frames_ms);

/// <summary>A caster's spell_fit against a monster kind; nullopt for a kind it has no spell for (judged by its weapon). Empty for a warrior.</summary>
using spell_fit_fn = std::function<std::optional<spell_fit>(const npc_info&)>;

/// <summary>The ranking's spell_fit_fn for a caster (HH-0687): bot_magic.h spell_fighter from base with the character at its full MP and
/// its mana potions, one cast a cast_cycle, area spells as the hunt allows them; enough_mana when the cover reaches magic.spot_mana_cover.
/// The pit rate (HH-0748 step 7) when step 6's entry would let it pit the kind on arrival with its health_potions (pit_gap from cast_frames_ms).
/// Empty when caster is false (a warrior, or a mage with no attack spell yet: its weapon ranks the spots).</summary>
/// <tags>spots, ranking, magic</tags>
spell_fit_fn caster_fit(const magic_settings& magic, const game_data& data, const bot_character& character, const fighter& base, bot_time cast_cycle,
	bot_time cast_frames_ms, int health_potions, bool caster);

/// <summary>How much a bot of this sociability minds a crowd: scales travel.crowd_spot_players, so a sociable bot minds one less and a
/// crowd does not leave as one (0.7 for 0, 1.3 for 1).</summary>
/// <tags>spots, crowd, personality</tags>
double crowd_tolerance(double sociability);

/// <summary>The players about a spot that are no crowd for a bot of this tolerance: travel.crowd_spot_players x tolerance, at least 1.</summary>
/// <tags>spots, crowd</tags>
int free_crowd_players(const travel_settings& settings, double tolerance);

/// <summary>What the bot is and carries, as rank_spots needs it.</summary>
/// <tags>spots, ranking</tags>
struct travel_input
{
	fighter me;                       // hp at its maximum: a spot is judged as the bot is when it arrives
	spell_fit_fn by_spell;            // a caster's fight by spell (HH-0687): its spells, not its weapon, rank the spots; empty for a warrior
	std::optional<pit_spot_rules> pits;   // HH-0748 step 7: a caster's pit rules (pit_spot_rules_of); nullopt for no pit rate
	std::string location;             // the character's location: NONE, aresden, elvine
	std::string home_town;            // where it lives (its side's town, else its home town)
	std::string current_map;
	std::optional<tile_pos> position; // where it stands on current_map; nullopt: spots there are not checked by region
	// HH-0759: the tile maps, for a spot's part of its map (dglv2's regions are joined only by doors onto the map itself, HH-0762): a spot
	// no walk or such door leads to from where the bot arrives is refused. Null: not checked
	map_cache* maps = nullptr;
	double curiosity = 0.3;
	int health_potions = 0;
	bool can_recall = false;          // a recall scroll held (bot_brain::can_recall)
	int food = 0;
	int hunger = 100;
	int logout_timeout_seconds = 600;
	const std::vector<spot_stats>* learned = nullptr;
	const std::vector<death_record>* deaths = nullptr;
	double play_seconds = 0.0;
	std::string last_spot;            // the key of the spot it last hunted, if that hunt went well (hysteresis)
	std::function<const monster_stats*(int)> monster;   // what it learned of a monster kind; may be empty
	double danger_slack = 0.0;        // HH-0688: a slip's share (0..1) of the way from its danger-share limit to 1 it also takes; 0 normally
	// HH-0740, HH-0792: the players it expects about a spot now (bot_brain::expected_players); empty: no crowd read
	std::function<double(const hunting_spot& spot)> crowd_players;
	double crowd_tolerance = 1.0;     // crowd_tolerance of its sociability
	std::function<bool(const hunting_spot& spot)> spot_cooling;   // HH-0792: a spot left for a crowd lately; empty: none
	const shared_reader* shared = nullptr;   // HH-0707: what its faction's pool says (exp rate, danger, crowd); null: nothing read
	std::function<bool(std::string_view map)> map_cooling;   // HH-0791: a map left for a lethal mark lately (exit_cool_offs); empty: none
};

/// <summary>One spot as rank_spots judged it.</summary>
/// <tags>spots, ranking</tags>
struct spot_rank
{
	std::size_t index = 0;            // into the catalogue
	bool eligible = false;
	std::string_view why_not;         // empty when eligible
	double prior = 0.0;               // exp per hour from the mix, for this fighter
	double estimate = 0.0;            // the prior blended with what it measured there
	double learned_hours = 0.0;
	int visits = 0;
	double danger_share = 0.0;        // of the monsters about the spot, those too strong for it (dangerous_share)
	double map_danger = 0.0;          // HH-0783: the largest out-hit share (out_hits) of its map and the maps the way there passes
	double bad_ends = 0.0;            // its visits there that ended badly (faded)
	double death_factor = 1.0;        // its deaths there and by its kinds (HH-0666), and on the maps the way passes (HH-0783)
	double spot_death_factor = 1.0;   // the part of death_factor from its deaths there and by its kinds: what a spot slip tests (HH-0783)
	double crowd = 1.0;               // the factor the crowd it saw there gave the score (HH-0740; 1: none)
	double explore = 0.0;             // the curiosity bonus
	double stay = 1.0;                // HH-0772: the stay-put bonuses it got (its map, home farm, last spot), faded by level
	int route_cost = 0;               // find_map_route's cost from where it stands
	int depth = 0;                    // doors from its town
	double score = 0.0;               // before the random stretch
	double own_score = 0.0;           // HH-0707: the same without the pool (its own record and prior only)
	double shared_effect = 1.0;       // score / own_score
	shared_spot_read pooled;          // HH-0707: what the pool said of the spot (danger, crowd, others there)
	bool gate_dropped = false;        // ranked by the last-resort pass with the prey gate off (HH-0729): the hunt there must not gate its prey either
	bool by_weapon = false;           // a caster ranked by its weapon, no spot being open by its spells (HH-0687 fallback)
};

/// <summary>The exp per hour a fighter expects from a spot's mix: per spawn met, the mix's average exp of the kinds it would take
/// (score_target eligible at full HP, not is_dangerous), over the search time plus their average seconds to kill. 0 when it would take
/// none.</summary>
/// <tags>spots, exp per hour, prior</tags>
/// <remarks>Search time: search_seconds x sqrt(area / max_mobs) / 10, clamped to min_search_seconds..max_search_seconds; a random cell's max_mobs is its share (by
/// walkable tiles) of the maximum_object - 30 monsters the map's generator keeps alive. A monster it learned (5 kills) uses its learned swings and damage, as score_target does.</remarks>
/// <remarks>A caster (by_spell, HH-0687) is judged against each kind by its best spell for it, the weapon's record of swings aside; a
/// kind whose kill its MP would not pay for counts as one it would not take.</remarks>
/// <remarks>The pit rate (HH-0748 step 7, with pits): the kinds it would pit (spell_fit::pit_kill_seconds) at that rate when a pit's square
/// holds pits->group of them on average and under one monster that vetoes a pit (no pit prey: a caster, a hitter from the gap, a dummy, no
/// prey, or one too strong for it), as try_start_pit takes a group.</remarks>
double prior_exp_per_hour(const travel_settings& settings, const game_data& data, const hunting_spot& spot, const fighter& me,
	const std::function<const monster_stats*(int)>& monster, const spell_fit_fn& by_spell = {}, const std::optional<pit_spot_rules>& pits = std::nullopt);

/// <summary>Sets the prey gate of a fighter from travel.spot_max_hit_share, spot_max_kill_risk and spot_gate_min_level (HH-0729). The
/// one place the gate's limits enter, so the spot ranking (too_strong) and the hunt on arrival (score_target) judge a monster alike.</summary>
/// <tags>spots, danger, prey gate</tags>
void apply_prey_gate(fighter& me, const travel_settings& settings);

/// <summary>The largest share any one kind has among the monsters about a spot (its own and roaming) of the kinds only the prey gate
/// refuses (too_strong for the fighter, not without the gate; HH-0729). 0 when none is.</summary>
/// <tags>spots, danger</tags>
double strongest_refused_share(const game_data& data, const hunting_spot& spot, const fighter& me,
	const std::function<const monster_stats*(int)>& monster, const spell_fit_fn& by_spell = {});

/// <summary>Whether a monster is too strong for the fighter at full HP: is_dangerous, a boss (no prey), or score_target would not take it
/// (one hit could kill, or too risky for its caution); a caster by its best spell for it (by_spell, HH-0687). For monsters only: a town
/// NPC is no prey either.</summary>
/// <tags>spots, danger</tags>
bool too_strong(const npc_info& npc, const fighter& me, const std::function<const monster_stats*(int)>& monster, const spell_fit_fn& by_spell = {});

/// <summary>The share of the monsters about a spot (its own spawns and those that reach it, mix_entry::roaming) that are too_strong for
/// the fighter (HH-0669 live run: 2ndmiddle's skeleton areas showed "danger 0%" among the random generator's golems and helhounds).</summary>
/// <tags>spots, danger</tags>
double dangerous_share(const game_data& data, const hunting_spot& spot, const fighter& me, const std::function<const monster_stats*(int)>& monster,
	const spell_fit_fn& by_spell = {});

/// <summary>Whether a monster out-levels the fighter (HH-0783): is_dangerous, one hit could kill it, or from gate_min_level its best hit
/// is over max_hit_share of its max HP (the prey gate's hit rule; a kind only costly to kill, such as a golem, is not counted).</summary>
/// <tags>spots, danger, maps</tags>
bool out_hits(const npc_info& npc, const fighter& me);

/// <summary>Whether a caster (magic_level > 0, prey) is one the fighter would not fight at full HP (HH-0773): judged as a hitter (no prey
/// gate, no regen rule), by its spells when by_spell fits one. Its spells reach 9 tiles and keep the recall lock up, so out_hits' melee hit
/// undercounts it (helhound 35, cyclops 48).</summary>
/// <tags>spots, danger, maps</tags>
bool out_casts(const npc_info& npc, const fighter& me, const std::function<const monster_stats*(int)>& monster, const spell_fit_fn& by_spell);

/// <summary>The map rule's share (HH-0783, HH-0773) of map's living monsters that out-level the bot: out_hits, out_casts when
/// travel.map_caster_rule, and a kind its own deaths weigh travel.map_killer_min_danger against (kind_danger), wherever it died. The
/// refused kinds are their own rule (map_refused_share).</summary>
/// <tags>spots, danger, maps</tags>
double map_out_hit_share(const travel_settings& settings, const game_data& data, std::string_view map, const travel_input& input);

/// <summary>The areas of map a walk goes round (HH-0773, navigator::set_route_dangers): each spawn area of a kind refused answers true for
/// (refuses_fight, by its spells for a mage) widened by route_shun_spawn_margin; route_shun_death_tiles round each death on map by a kind
/// its deaths weigh route_shun_killer_min_danger against (kind_danger); route_shun_sight_tiles round each sighting (a refused monster
/// seen lately). Each zone's kind tells them apart (plan_round_tiers drops sightings, then deaths); npc_config_id is the spawn area's or
/// the killer's kind, 0 for a sighting. Empty when travel.route_shun is off.</summary>
/// <tags>spots, danger, route</tags>
std::vector<danger_zone> route_danger_zones(const travel_settings& settings, const game_data& data, std::string_view map, int level,
	const std::function<bool(int config_id)>& refused, const std::vector<death_record>* deaths, double play_seconds,
	const std::vector<tile_pos>& sightings);

/// <summary>The share of a population (game_data::map_population) whose kinds too_strong_of answers true for (monsters only, as dangerous_share).</summary>
/// <tags>spots, danger, maps</tags>
double population_danger_share(const game_data& data, const std::vector<mix_entry>& population, const std::function<bool(const npc_info&)>& too_strong_of);

/// <summary>The kinds about a spot (its own and those that reach it) that would kill the fighter fast (is_dangerous): a hunt never takes
/// them, wherever they wander.</summary>
/// <tags>spots, danger</tags>
std::vector<int> dangerous_kinds(const game_data& data, const hunting_spot& spot, int level, int max_hp);

/// <summary>What the bot measured at a spot; nullptr before its first visit.</summary>
/// <tags>spots, learning</tags>
const spot_stats* learned_at(const std::vector<spot_stats>& learned, const hunting_spot& spot);

/// <summary>The prior blended with the measurements: (prior x prior_weight_seconds / 3600 + exp) / (prior_weight_seconds + seconds) per
/// hour. The prior alone before a visit; the measurement more as time there grows.</summary>
/// <tags>spots, learning, exp per hour</tags>
double blended_exp_per_hour(const travel_settings& settings, double prior, const spot_stats* learned);

/// <summary>The curiosity bonus (UCB): curiosity x curiosity_weight x sqrt(ln(total_visits + 1) / (visits + 1)).</summary>
/// <tags>spots, curiosity</tags>
double exploration_bonus(const travel_settings& settings, double curiosity, int total_visits, int visits);

/// <summary>One visit's measurements folded into the bot's record of a spot: time, exp (never below 0: a death's loss is the death's),
/// kills, deaths, potions, and how badly it ended (bad_end: 0 well, up to 1 for a death; bad_end_amount); past learn_window_seconds the
/// old part fades so the record follows the bot as it grows.</summary>
/// <tags>spots, learning</tags>
void learn_visit(const travel_settings& settings, std::vector<spot_stats>& learned, const hunting_spot& spot, double seconds, double exp,
	int kills, int deaths, int potions, double bad_end, std::int64_t unix_now);

/// <summary>How much of a bad end a closed visit counts (HH-0730; 92% of visits used to count one, so every spot was penalised alike).
/// A death counts 1. Without one: a flight or a ring closing round it (flight_or_box) that cost max_hp_lost_share of its max HP or more
/// (travel.bad_end_hp_share), or bad_end_pack_breaks break-offs in the visit, counts travel.bad_end_flight_share. Anything else, 0.
/// The death itself is also weighed by the spot's death memory (deaths, death_factor); that is a separate term of the score, as before.</summary>
/// <tags>spots, learning, bad end</tags>
double bad_end_amount(const travel_settings& settings, bool died, bool flight_or_box, double max_hp_lost_share, int pack_breaks);

/// <summary>The share of max HP a visit lost: from its HP on arrival down to the lowest it had (0 when it never fell below arrival, so
/// a bot that arrived hurt and was not hit loses nothing).</summary>
/// <tags>spots, learning, bad end</tags>
double hp_lost_since(int arrival_hp, int lowest_hp, int max_hp);

/// <summary>A death soon after a visit ended (within bad_end_seconds, on the way out) charged to that spot's record: one death and one
/// bad end more less what the closed visit counted (already_counted), nothing else (HH-0669 live run: an escape dropped the visit, then the bot died crossing the map). False when the bot
/// has no record of the spot.</summary>
/// <tags>spots, learning, death</tags>
bool charge_death(std::vector<spot_stats>& learned, const hunting_spot& spot, double already_counted);

/// <summary>The steps from a tile to a spot's rectangle (diagonals one step); 0 inside it.</summary>
/// <tags>spots, distance</tags>
int tiles_from_spot(const hunting_spot& spot, tile_pos tile);

/// <summary>A box-in after a visit closed (HH-0697: a defence ringed on the spot's map) charged to that spot's record: amount of a bad end
/// more, nothing else. False when the bot has no record of the spot.</summary>
/// <tags>spots, learning, box-in</tags>
bool charge_bad_end(std::vector<spot_stats>& learned, const hunting_spot& spot, double amount);

/// <summary>Whether a death is the last visited spot's to pay for (charge_death): on the spot's own map, at most bad_end_seconds after
/// the visit closed. A death on another map is the trip's, not the spot it came from.</summary>
/// <tags>spots, learning, death</tags>
bool died_leaving(const travel_settings& settings, const hunting_spot& spot, std::string_view death_map, std::int64_t seconds_since_close);

/// <summary>The doors from a town to a map for a character of this level (enemy maps never entered); nullopt when unreachable.</summary>
/// <tags>spots, depth</tags>
std::optional<int> doors_from(const world_data& world, const travel_settings& travel, std::string_view town, std::string_view map, int level,
	std::string_view enemy_town);

/// <summary>A door an escape that cannot recall runs through (HH-0773): where it leads and its doorway tile nearest the bot.</summary>
struct escape_door
{
	std::string dest_map;
	tile_pos tile;
	int tiles = 0;        // Chebyshev from the bot
	int from_depth = 0;   // doors from home to the map it runs from
};

/// <summary>Where and how an escape asks for a door (escape_door_from).</summary>
/// <tags>spots, escape, doors</tags>
struct escape_door_ask
{
	std::string_view map;
	tile_pos from;
	int level = 1;
	std::string_view home_town;
	std::string_view enemy_town;
	int max_tiles = 0;
	const std::vector<std::string>* ran_from = nullptr;   // maps it ran from this escape: never a destination (no ping-pong); may be null
	std::optional<int> shallower_than;                    // a run after the first: only from a map with fewer doors from home than this
	std::function<bool(std::string_view map)> too_dangerous;   // the map out-hit limit (map_too_dangerous); empty: none
};

/// <summary>The nearest door of ask.map within ask.max_tiles of ask.from (a doorway tile it reaches over the terrain when grid is given)
/// that leads somewhere no worse (HH-0773, HH-0785): not the same map nor one it ran from, not the enemy town's location, a map that admits
/// the level, recall possible there, not too_dangerous (dropped when it leaves no door), and no more doors from home_town than ask.map
/// (never a deeper floor). nullopt when
/// there is none, when ask.map's own doors from home are unknown, or when ask.map is not shallower_than.</summary>
/// <tags>spots, escape, doors</tags>
std::optional<escape_door> escape_door_from(const world_data& world, const travel_settings& travel, const map_grid* grid, const escape_door_ask& ask);

/// <summary>The names in kinds (travel.map_refused_kinds) that match no npc's unique name: startup warns of each once (HH-0773).</summary>
/// <tags>spots, danger, config</tags>
std::vector<std::string> unknown_npc_kinds(const game_data& data, const std::vector<std::string>& kinds);

/// <summary>The map out-hit limit (HH-0783): map_max_danger_share x (danger_caution_base - caution), caution clamped to 0..1.</summary>
/// <tags>spots, danger</tags>
double map_danger_limit(const travel_settings& settings, double caution);

/// <summary>The share of map's living monsters (game_data::map_population) of a kind in travel.map_refused_kinds, for a bot of this level
/// (HH-0773); 0 at travel.map_refused_below_level and above.</summary>
/// <tags>spots, danger, maps</tags>
double map_refused_share(const travel_settings& settings, const game_data& data, std::string_view map, int level);

/// <summary>Whether a map whose refused share (map_refused_share) is this is shut whatever the bot's caution (HH-0773): a share above 0 and
/// at least travel.map_refused_min_share, that floor moved danger_slack of the way to 1 for a slip (HH-0688), as the map rule's limit.</summary>
/// <tags>spots, danger, maps</tags>
bool map_refused_closes(const travel_settings& settings, double refused_share, double danger_slack);

/// <summary>Whether the refused kinds shut map (map_refused_closes), or more of its living monsters out-hit the bot (map_out_hit_share)
/// than its map_danger_limit, as rank_spots refuses a spot's map (HH-0783); the out-hit part never with map_max_danger_share 0.</summary>
/// <tags>spots, escape, danger</tags>
bool map_too_dangerous(const travel_settings& settings, const game_data& data, std::string_view map, const travel_input& input);

/// <summary>Why a spot this many doors from the bot's town is too deep for what it carries; empty when it may go. Past deep_free_doors it
/// needs deep_fight_potions health potions to fight its way back out (a recall is read only once it got away, HH-0669 live run), and with
/// no recall deep_potions_per_door more a door past them; with no food, deep_min_hunger; and with no recall, a walk home
/// (deep_walk_seconds_per_door a door) inside deep_timeout_share of the logout timeout, so a leaving bot makes its building.</summary>
/// <tags>spots, depth, supplies</tags>
std::string_view too_deep(const travel_settings& settings, int depth, const travel_input& input);

/// <summary>Whether a hunt on a map this deep should turn back now (HH-0669 drain limits): past deep_free_doors with fewer than
/// deep_leave_potions health potions (recall or not: a recall is no help mid-fight), or with no food at deep_leave_hunger or below.
/// Empty when it may stay; else why.</summary>
/// <tags>spots, depth, supplies, leave</tags>
std::string_view drained(const travel_settings& settings, int depth, int health_potions, bool can_recall, int food, int hunger);

/// <summary>The spot the pool's danger moved the choice off (HH-0707): the eligible spot with the best score / pooled.danger (the score
/// without the danger factor), when it is not chosen, its danger is under 1 and it would beat the chosen one's score / pooled.danger. nullopt
/// when the tie rule, the stretch or another spot's pooled exp lift made the choice, or nothing was avoided.</summary>
/// <tags>spots, ranking, shared learning</tags>
std::optional<std::size_t> spot_avoided_by_pool(const std::vector<spot_rank>& ranks, std::size_t chosen);

/// <summary>Ranks every spot of the catalogue for a bot (HH-0669; HH-0707 with input.shared: the pooled exp rate blended into the prior
/// under its own record by pooled time, the pool's bad ends added to its own, and the pool's danger and crowd factors on the score;
/// own_score and shared_effect keep what the pool changed): not eligible on an avoided, recall-impossible or enemy-town map, a map
/// whose level band excludes it (level_band_margin below the upper limit), unreachable, too deep (too_deep; doors from its town, else
/// from where it stands), a spawn area whose own kind is is_dangerous or that overlaps a danger zone (danger_zones), a spot whose
/// dangerous share (dangerous_share, roaming monsters counted) passes max_danger_share x (danger_caution_base - caution) (that limit moved
/// input.danger_slack of the way to 1 for a slip, HH-0688; the other rules stay absolute), a spot where one kind the prey gate refuses
/// (apply_prey_gate: its best hit over spot_max_hit_share of max HP, or a kill costing over spot_max_kill_risk) is spot_strong_kind_share
/// of the monsters about it (HH-0729; dropped, like the no-potion limit, when it leaves nowhere open), a spot whose map, or a monster map the
/// way there passes, has more than map_max_danger_share x (danger_caution_base - caution) of its living monsters that out-hit it (HH-0783,
/// game_data::map_population, out_hits; moved by input.danger_slack like the spot's limit, dropped first when it leaves nowhere open, before
/// the strongest-kind rule) or that a refused kind shuts under the gate level whatever its caution (map_refused_closes, HH-0773; part of
/// the map rule, dropped with it), or a mix it would take nothing of. The
/// score: the blended exp per hour, x (1 - dangerous share)^danger_weight, x its death factor (HH-0783: its deaths on the maps the way passes
/// count death_route_share each), / (1 + bad_end_weight x its bad ends
/// there), x (1 + curiosity bonus), / (1 + route cost x door_penalty), x the bonuses for the map it stands on, its home farm and the spot
/// it just hunted well, each faded by level (stay_bonus_share, HH-0772). A caster (by_spell) with no spot open by its spells is ranked by its weapon instead (HH-0687, every rank marked
/// by_weapon), so it always has somewhere to hunt.</summary>
/// <tags>spots, ranking</tags>
std::vector<spot_rank> rank_spots(const travel_settings& settings, const game_data& data, const std::vector<hunting_spot>& spots,
	const travel_input& input);

/// <summary>How much of each stay-put bonus (current_map_bonus, home_farm_bonus, last_spot_bonus) a bot of this level gets (HH-0772): 1 at
/// level 1, falling evenly to travel.stay_bonus_floor_share at travel.stay_bonus_fade_level and after. A bonus b counts 1 + (b - 1) x this
/// share.</summary>
/// <tags>spots, ranking</tags>
double stay_bonus_share(const travel_settings& settings, int level);

/// <summary>A ranking's why, for the plan's debug line (HH-0772): the closed spots counted by why_not (most first), then the chosen spot and
/// the alternatives best other open spots, each with its score parts: exp/h, danger, deaths, curiosity, pooled danger, crowd, the bad-end
/// divisor (own, pooled, the pool's evidence and its map hours), the route divisor and the stay bonuses.</summary>
/// <tags>spots, ranking, logging</tags>
std::string rank_breakdown(const travel_settings& settings, const std::vector<hunting_spot>& spots, const std::vector<spot_rank>& ranks,
	std::optional<std::size_t> chosen, int alternatives);

/// <summary>The walkable ones of a few tiles spread over the spot (5 x 5): the tiles the reachability tests and a route's goal use.</summary>
/// <tags>spots, reachability, regions</tags>
std::vector<tile_pos> spot_sample_tiles(const map_grid& grid, const hunting_spot& spot);

/// <summary>Whether any spot_sample_tiles tile is in from's static region (HH-0759): walkable without a door. The hunt's arrival opens a
/// visit on it; else a route takes the map's doors onto itself first.</summary>
/// <tags>spots, reachability, regions</tags>
bool spot_reachable(const map_grid& grid, tile_pos from, const hunting_spot& spot);

/// <summary>Whether any spot_sample_tiles tile is in one of regions (regions_reached: from where it arrives, through the map's doors onto
/// itself, HH-0762).</summary>
/// <tags>spots, reachability, regions</tags>
bool spot_in_regions(const map_grid& grid, const std::set<std::uint32_t>& regions, const hunting_spot& spot);

/// <summary>Whether the spot can be reached from from by walking and the map's doors onto itself (HH-0762): the one test the ranking and
/// the hunt's arrival both use, so a spot the ranking keeps is never booked unreachable on arrival.</summary>
/// <tags>spots, reachability, regions</tags>
bool spot_reachable_by_doors(const world_data& world, const map_grid& grid, tile_pos from, const hunting_spot& spot);

/// <summary>What a hunt does with its spot from where it stands on the spot's map (HH-0762, hunt_task::begin_visit).</summary>
/// <tags>spots, reachability, regions</tags>
enum class spot_arrival : std::uint8_t
{
	visit,         // walkable from here (or no tile map to tell): a visit opens
	by_doors,      // behind the map's doors onto itself: a route takes them first
	unreachable,   // no walk or door leads there: booked as travel.unreachable_seconds with no exp
};

/// <summary>spot_arrival for the spot from here: visit when grid is null or spot_reachable, by_doors when spot_reachable_by_doors, else
/// unreachable.</summary>
/// <tags>spots, reachability, regions</tags>
spot_arrival arrival_at_spot(const world_data& world, const map_grid* grid, tile_pos here, const hunting_spot& spot);

/// <summary>rank_spots's why_not for a spot no walk and no door of its map leads to from where the bot arrives (HH-0759, HH-0762).</summary>
constexpr std::string_view why_not_region = "on a part of its map no walk or door leads to from where it arrives";
/// <summary>rank_spots's why_not for a spot whose map, or a map on the way there, passes the map rule (HH-0783, out_hits).</summary>
constexpr std::string_view why_not_map_out_hits = "too many of the monsters on its map out-hit it";
constexpr std::string_view why_not_way_out_hits = "the way there crosses a map whose monsters out-hit it";

/// <summary>The best eligible spot after a random stretch of +-curiosity/2 on each score (bots spread, d-159); nullopt when none is.
/// Spots within tie_share (HH-0707) of the best stretched score are a tie, settled without a question: the lower route cost, then the
/// spot with fewer bots there now (pooled.others), then the higher stretched score (the random one).</summary>
/// <tags>spots, ranking</tags>
std::optional<std::size_t> pick_spot(const std::vector<spot_rank>& ranks, double curiosity, std::mt19937& random, double tie_share = 0.0);

/// <summary>A trip by William's paid teleport (teleport_destinations): the row, the city hall it is bought at, where it lands.</summary>
/// <tags>spots, william, teleport</tags>
struct william_trip
{
	int teleport_id = 0;
	std::string hall;        // the city hall of the bot's town
	std::string dest_map;
	int cost = 0;
	int saving = 0;          // route cost saved against the doors
	tile_pos landing;        // where it lands on dest_map (HH-0759: a spot must be walkable from there); (-1,-1): the initial point
};

/// <summary>Whether a William trip leaves the spot in reach (HH-0759): true unless it lands on the spot's map, on a known tile, where neither
/// a walk nor the map's doors onto itself lead to the spot (spot_reachable_by_doors, HH-0762). A landing on the initial point (-1,-1) or a
/// map with no tile map is not checked.</summary>
/// <tags>spots, william, reachability</tags>
bool william_lands_in_reach(const william_trip& trip, const hunting_spot& spot, const world_data& world, map_cache& maps);

/// <summary>Whether to reach a map by William (HH-0669): a teleport_destinations row whose source location is the citizen's town, side its
/// own (or both, all), level in [min_level, max_level) (3.82: max exclusive), its destination's level band admitting the bot (the server
/// would recall it after it paid), gold for the cost and william_gold_reserve; and the route through the city hall (its cost +
/// william_door_cost + the route on from the landing map) at least william_min_saving cheaper than the doors. nullopt otherwise.</summary>
/// <tags>spots, william, teleport</tags>
/// <remarks>With the bot's faction pool (HH-0708) the doors, the onward route and the teleport itself cost what the faction learned of them
/// (shared_edge_costs); null: static costs. The server checks only the map's location, not where in the city hall the bot stands
/// (teleport_list_manager.cpp). Rows of location "lost" match no map in this world. Heldenian rows (side heldenian) are left out: the winner's side is
/// not known here.</remarks>
std::optional<william_trip> william_route(const travel_settings& settings, const game_data& data, std::string_view location, int level,
	std::uint64_t gold, std::string_view from, std::string_view to, const shared_pool* pool = nullptr);

} // namespace hb::bot_host
