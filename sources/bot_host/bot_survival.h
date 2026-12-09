// bot_survival.h: staying alive (HH-0666): the thresholds a personality's caution sets, which potion, food or scroll to use and when,
// when to run, and the death memory that steers spot and target choice away from where, and from what, the bot died.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_intelligence.h"
#include "bot_map.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

class bot_session;
class game_data;
struct bot_character;
struct death_record;
struct hunting_spot;
struct item_info;
struct npc_info;
struct personality;
struct seen_entity;

/// <summary>The HP, MP, SP and hunger levels a bot acts at, as shares of the maximum (hunger in points), from its caution.</summary>
/// <tags>survival, thresholds, personality</tags>
/// <remarks>HH-0655 plan section 3: a potion at 40-60% HP, flight below 25-35% without one, mana below 30% (mage), food at hunger 25 or
/// less (raised to 25-40 by caution: regeneration slows below 30 and stops at 0, regen_manager.cpp). Resting starts below 55-80% between
/// fights and goes on to 85-95%; a logout waits for 60-80% (and no poison: the client refuses a logout while poisoned).</remarks>
struct survival_thresholds
{
	double potion_hp = 0.5;
	double flee_hp = 0.3;
	double rest_below_hp = 0.65;
	double rest_until_hp = 0.9;
	double logout_hp = 0.7;
	double mana = 0.3;
	double stamina = 0.15;
	int eat_hunger = 30;
	// HH-0727 (d-192), from the escape settings: potions and the cure first, running and resting last
	int drink_potions = 2;
	double drink_flee_share = 1.0;
	double drink_floor_share = 0.25;
	bool drink_to_rest = true;
	bool cure_quick = true;
	double resume_margin = 0.05;
	double fight_wound_threat_multiple = 2.5;   // fighting, a potion is wanted under this x the threat's damage
	double scratch_potion_share = 0.5;          // and only when the HP missing is this share of the smallest potion's heal
};

/// <summary>The thresholds of a bot with this caution (0..1, clamped): a cautious bot drinks, runs and rests sooner. The escape settings
/// give the lines (base + per_caution x caution), the potion and resume keys.</summary>
survival_thresholds survival_thresholds_for(double caution, const escape_settings& escape = {});

/// <summary>What a bag item is used for.</summary>
/// <tags>survival, items</tags>
namespace item_use
{
	enum type : std::uint8_t
	{
		health,    // effect type HP (4): health potions
		mana,      // MP (5)
		stamina,   // SP (6): revitalizing potions
		cure,      // also SP (6): the server cures poison only in the SP potion's use (item_manager.cpp use_item_handler)
		food,      // HPStock (7): baguette, meat, fish; raises hunger
		recall,    // Magic (11) with effect value 1: the recall scroll
		manual,    // StudySkill (9): a skill manual, read on an errand (HH-0667) through use_manual, never by next_item_use
	};
}

/// <summary>A use's name for the logs: "health potion", "cure", "food" ...</summary>
std::string_view item_use_name(item_use::type use);

/// <summary>Whether an items row serves a use: a consumable (item type 1) of the matching effect type; never by item id (HH-0666: item
/// 97, the dilution potion, is a poison-resistance manual in this data, not a cure).</summary>
/// <tags>survival, items</tags>
bool serves(const item_info& item, item_use::type use);

/// <summary>An item's average effect: value1 dice of value2 sides plus value3 (HP, MP, SP or hunger); 0 for a scroll.</summary>
double average_effect(const item_info& item);

/// <summary>How many bag items serve a use.</summary>
int count_for(const game_data& data, const bot_character& character, item_use::type use);

/// <summary>The bag slot to use for need points (missing HP, MP, SP or hunger): the item whose average effect is nearest the need, the
/// smaller on a tie (a player saves the big potion for a big wound); for a cure or a scroll the cheapest. -1 when it has none.</summary>
/// <tags>survival, items, choice</tags>
int pick_item(const game_data& data, const bot_character& character, item_use::type use, int need);

/// <summary>The bot's state as the survival rules read it.</summary>
/// <tags>survival</tags>
struct survival_view
{
	int hp = 0;
	int max_hp = 1;
	int mp = 0;
	int max_mp = 0;
	int sp = 0;
	int max_sp = 0;
	int hunger = -1;           // -1 unknown until the first Hunger notify
	bool poisoned = false;
	bool mage = false;
	bool fighting = false;
	bool road_potion = false;  // a road drinker's walk is long and its SP low (road_potion_due, HH-0718): next_item_use takes a revitalizing potion
	int threat = 0;            // the summed best hits of the monsters next to it and of any NPC hitting it (threat_round)
	int burst_damage = 0;      // the damage a burst is expected to deal over the look-ahead (burst_damage, HH-0702); 0 with no burst
	int burst_round = 0;       // one round of it (burst_round_damage): use_due's lethal test
	int health_items = 0;
	int mana_items = 0;
	int stamina_items = 0;     // revitalizing potions: stamina and the poison cure
	int food_items = 0;
	int recall_items = 0;
	double smallest_health = 0.0;   // the smallest average effect of a health potion held; 0 with none
};

/// <summary>The view of a character now: its pools, hunger, poison, what it holds, and the fight it is in.</summary>
survival_view survival_view_of(const game_data& data, const bot_character& character, bool mage, bool fighting, int threat, int burst_damage = 0,
	int burst_round = 0);

/// <summary>The HP the survival rules weigh (HH-0702): HP now less the damage a burst is expected to deal over the look-ahead.</summary>
/// <tags>survival, burst</tags>
constexpr int foreseen_hp(const survival_view& view) { return view.hp - view.burst_damage; }

/// <summary>What the burst rule reads of the damage coming in (HH-0702).</summary>
/// <tags>survival, burst, threat</tags>
struct burst_read
{
	int window_damage = 0;    // HP lost within escape.burst_window_ms
	int window_hits = 0;      // HP drops within it
	int threat = 0;           // threat_round: best hits next to it and hitting it
	int closing_threat = 0;   // closing_threat: best hits of monsters walking at it, not yet counted in threat
	int max_hp = 1;
	bool attacked = false;    // under_attack: something hit it within escape.attacker_memory_ms
};

/// <summary>Whether the damage coming in is a burst: the rule on (a look-ahead above 0), the HP lost within the window at least
/// burst_min_share of the maximum, and something still there to deal more (a threat, a monster closing in, or an attacker). A small hit
/// never arms it, so it never moves a line in a fight the bot is winning; nor does a hit from a monster it has since killed.</summary>
/// <tags>survival, burst</tags>
bool burst_armed(const burst_read& read, const escape_settings& settings);

/// <summary>The damage expected over the look-ahead when armed, else 0: the window's damage rate per round, floored by the threat prior
/// (burst_threat_weight x threat + burst_closing_weight x closing_threat) until burst_min_hits hits measure it, times the look-ahead.
/// The window reads as at least one round.</summary>
/// <tags>survival, burst</tags>
int burst_damage(const burst_read& read, const escape_settings& settings);

/// <summary>One round of a burst's foreseen damage: burst_damage over the look-ahead; 0 when the rule is off.</summary>
/// <tags>survival, burst</tags>
int burst_round_damage(int burst_damage, const escape_settings& settings);

/// <summary>The best hits of the monsters (prey) closing in on the bot (bot_pack.h closing_in) that threat_round does not count yet: not
/// next to it, and not hitting it within memory_ms.</summary>
/// <tags>survival, burst, threat</tags>
int closing_threat(const bot_session& session, const game_data& data, bot_time now, bot_time memory_ms, const pack_settings& pack);

/// <summary>The burst read of the bot now: its HP drops within the window (bot_session::hp_drops), the threat given and the closing threat.</summary>
/// <tags>survival, burst</tags>
burst_read burst_read_of(const bot_session& session, const game_data& data, bot_time now, int threat, const bot_config& config);

/// <summary>What to use now, most urgent first; nullopt for nothing.</summary>
/// <tags>survival, items, choice</tags>
/// <remarks>
/// - A use kind in blocked (a bit per item_use::type, survival_guard's back-off after a refusal) is passed over.
/// - health: HP below potion_hp, or in a fight below 2.5 of the threat's best hits (before the hunt's own retreat rule at 2) with at
///   least half the smallest potion's average effect missing (no potion for a scratch); or, in a burst (HH-0702), foreseen_hp below
///   potion_hp with the same half potion missing.
/// - cure: poisoned (a tick every 8 s, regen_manager.cpp) and holding a revitalizing potion.
/// - stamina: in a fight with SP below its share (no swing at 0 SP); or on a long walk (view.road_potion, HH-0718).
/// - mana: a mage below its share (B6 casts; warriors never drink it).
/// - food: hunger known and at eat_hunger or less, not in a fight.
/// </remarks>
std::optional<item_use::type> next_item_use(const survival_view& view, const survival_thresholds& limits, std::uint8_t blocked = 0);

/// <summary>Whether a bot drinks a revitalizing potion on the road (HH-0718, d-190: some players use stamina potions): it has the
/// road_stamina_potions trait, walks (not a flight) with more than road_potion_min_tiles steps left, and its SP is below
/// road_potion_sp_share of its maximum, and it holds more than road_potion_keep revitalizing potions (the rest stay for the poison cure).</summary>
/// <tags>survival, stamina, road, personality</tags>
bool road_potion_due(const travel_settings& settings, bool trait, bool walking, int steps_left, int sp, int max_sp, int stamina_items);

/// <summary>The bit of a use kind in next_item_use's blocked mask.</summary>
constexpr std::uint8_t use_bit(item_use::type use) { return static_cast<std::uint8_t>(1u << use); }

/// <summary>The HP a slip's held health potion waits for (HH-0688): a line between its potion line (a bright bot) and its flee line (a
/// new player), by its mistake size; so never below the flee line, where the escape rules take over.</summary>
/// <tags>survival, intelligence, mistakes</tags>
int potion_hold_hp(const survival_thresholds& limits, int max_hp, const wits& mind);

/// <summary>When a need seen goes ahead: act_at_ms is its reaction time (a slip's lateness included), prompt_at_ms the same without the
/// lateness, hold_hp a slip's held-potion line (0: none).</summary>
/// <tags>survival, intelligence, mistakes</tags>
struct use_timing
{
	bot_time act_at_ms = 0;
	bot_time prompt_at_ms = 0;
	int hold_hp = 0;
};

/// <summary>Whether the wanted use goes ahead now (HH-0688): at act_at_ms, and a held health potion only once HP is under hold_hp. With
/// HP at or under the threat next to it (blows that could kill it) a health potion drops both the slip's lateness and its hold: it goes at
/// prompt_at_ms, the reaction time an unslipped bot has, so a bot at intelligence 1 acts exactly as before. The caller passes as threat
/// the larger of the threat and one round of a burst's expected damage (HH-0702).</summary>
/// <tags>survival, intelligence, mistakes</tags>
bool use_due(item_use::type wanted, bot_time now, const use_timing& timing, int hp, int threat);

/// <summary>Whether to break off and run (flee, then recall): attacked, foreseen_hp (HP less a burst's expected damage, HH-0702) below
/// flee_hp, and no health potion to drink. With potions held it drinks first (HH-0727): it runs only when the foreseen HP, counting
/// drink_potions of the smallest potion held (capped at the maximum HP), is still under drink_flee_share of flee_hp. Without a known
/// potion effect, or with drink_potions 0, the foreseen HP alone against that share. Whatever it holds it still runs under
/// drink_floor_share of flee_hp when the threat (the best hits at hand) exceeds its HP: a potion comes too late.</summary>
/// <tags>survival, escape</tags>
bool should_escape(const survival_view& view, const survival_thresholds& limits, bool attacked);

/// <summary>Whether the item uses go by a fight (HH-0701): its task fights, or something attacks it (under_attack), so a bot chased on a
/// walk drinks at the fight-wound line and takes its revitalizing potion for SP as one fighting does (the live run: it died at 0 SP
/// holding two).</summary>
/// <tags>survival, items</tags>
constexpr bool items_as_fighting(bool busy_fighting, bool attacked) { return busy_fighting || attacked; }

/// <summary>Whether a new escape may start now (HH-0666 re-review). Not within escape.escape_cooldown_ms of the last one (last_escape_ms,
/// nullopt for none). When the task now is an escape, only once it broke contact (fled a leg or recalled) and has rested
/// escape.escape_min_rest_ms (resting_since_ms, nullopt while not resting): a cornered bot defends (hit_answer) instead of running again.</summary>
/// <tags>survival, escape</tags>
bool may_escape_again(bool task_is_escape, bool broke_contact, std::optional<bot_time> resting_since_ms, std::optional<bot_time> last_escape_ms,
	bot_time now, const escape_settings& escape = {});

/// <summary>Whether to rest before anything else: HP below rest_below_hp, out of a fight. False at hunger 0, where nothing regenerates
/// (regen_manager.cpp is_regen_suppressed): resting would not help. False too with health potions held and drink_to_rest (HH-0727): it
/// drinks one (next_item_use) rather than wait to regenerate.</summary>
bool wants_rest(const survival_view& view, const survival_thresholds& limits);

/// <summary>How a hurt bot out of a fight heals (HH-0727, d-192): drink a potion it holds; else go to a shop it is near and buy one;
/// else (out in the middle of nowhere) rest and regenerate.</summary>
/// <tags>survival, rest, shop</tags>
enum class heal_way : std::uint8_t
{
	drink,
	shop,
	rest,
};

/// <summary>The way to heal: drink with health potions held (drink_to_rest on); shop when it holds none, a shop is at most max_doors
/// doors away (shop_doors, nullopt for no route) and it can buy (gold and no recent failure); else rest.</summary>
/// <tags>survival, rest, shop</tags>
heal_way heal_way_for(const survival_view& view, const survival_thresholds& limits, std::optional<int> shop_doors, int max_doors, bool can_buy);

/// <summary>Whether a shop is near enough to go to rather than rest (HH-0728, d-193: a rest to wait is for a bot out in the middle of
/// nowhere): a door of door_tiles (the tiles on its map that lead toward the shop) lies within max_tiles of from by tiles in a line
/// (Chebyshev). No door tile known counts as near, as before.</summary>
/// <tags>survival, rest, shop</tags>
bool shop_door_within(const std::vector<tile_pos>& door_tiles, tile_pos from, int max_tiles);

/// <summary>Whether the rest cap ends a rest: never a logout's, never a poisoned one (it ends by its own rules, HH-0727; HH-0728 review).</summary>
/// <tags>survival, rest</tags>
bool rest_cap_applies(bool logout_rest, bool poisoned);

/// <summary>Whether the pause after a rest cap stops a rest from starting: only when a heal trip is possible (a shop it can pay at); with
/// none it is out in the middle of nowhere and may rest (HH-0728 review, d-193).</summary>
/// <tags>survival, rest</tags>
bool pause_blocks_rest(bool paused, bool trip_possible);

/// <summary>Whether a rest that began at rest_started_ms has run its max_seconds (escape.rest_max_seconds, HH-0728).</summary>
/// <tags>survival, rest</tags>
bool rest_capped(bot_time rest_started_ms, bot_time now, int max_seconds);

/// <summary>Whether an idle stretch from since_ms to now lasted log_seconds or more (idle.log_seconds, HH-0728): it is logged and counted.</summary>
/// <tags>survival, idle</tags>
bool idle_long_enough(bot_time since_ms, bot_time now, int log_seconds);

/// <summary>The HP share at which an escape's or a poisoned rest ends, so the hunt resumes (HH-0727): the rest line when it holds
/// potions (it drinks up to it), else the rest line plus resume_margin; never above rest_until_hp.</summary>
/// <tags>survival, rest</tags>
double resume_share(const survival_view& view, const survival_thresholds& limits);

/// <summary>Whether a rest site is safe enough to regenerate on (HH-0738): no monster in view within safe_tiles tiles (nearest_tiles, nullopt
/// for none in view).</summary>
/// <tags>survival, rest, escape</tags>
constexpr bool rest_site_safe(std::optional<int> nearest_tiles, int safe_tiles) { return !nearest_tiles || *nearest_tiles > safe_tiles; }

/// <summary>Whether an escape with no recall walks toward its town before resting (HH-0738, d-193: running away to wait to regenerate is not
/// fine near a town): an escape that did not recall, from a site that is not safe, once (tried), not already in its town.</summary>
/// <tags>survival, rest, escape</tags>
constexpr bool wants_haven(bool escape, bool recalled, bool safe_site, bool tried, bool in_town)
{
	return escape && !recalled && !safe_site && !tried && !in_town;
}

/// <summary>What a running door run does this tick (HH-0773, judge_door_run).</summary>
/// <tags>survival, escape, doors</tags>
namespace door_run
{
	enum verdict
	{
		keep_on,    // the walk runs and steps
		through,    // on another map: it rests there
		recall,     // the recall may go now: the surer way out
		too_long,   // escape.door_flight_seconds up
		stalled,    // no step in escape.door_flight_stall_ms
		failed,     // the walk ended on this map
	};
}

/// <summary>A running door run's next move (HH-0773 review): through on another map; while the navigator awaits a reply (awaiting: a step
/// in flight, the teleport request, its approval or the teleport sent; navigator::busy) it runs on, since a cancel would drop a teleport
/// already under way (the navigator's own timeouts end a reply that never comes); else the recall as soon as it may go (recall_now), and
/// the flight legs when the run outlasts run_seconds, took no step in stall_ms (last_step_ms: its start or its last step), or the walk ended.</summary>
/// <tags>survival, escape, doors</tags>
constexpr door_run::verdict judge_door_run(bool on_new_map, bool awaiting, bool recall_now, bool walking, bot_time now, bot_time started_ms,
	bot_time last_step_ms, int run_seconds, int stall_ms)
{
	if (on_new_map) return door_run::through;
	if (awaiting) return door_run::keep_on;
	if (recall_now) return door_run::recall;
	if (now >= started_ms + static_cast<bot_time>(run_seconds) * 1000) return door_run::too_long;
	if (now >= last_step_ms + stall_ms) return door_run::stalled;
	return walking ? door_run::keep_on : door_run::failed;
}

/// <summary>Whether a resting bot may stand and defend against what hits it (HH-0738): at or over min_share of its maximum HP. Under it, it
/// runs again.</summary>
/// <tags>survival, rest, escape</tags>
constexpr bool rest_may_defend(int hp, int max_hp, double min_share) { return hp >= max_hp * min_share; }

/// <summary>Whether a hit on a resting escape sends it running again (HH-0738): hit, under min_share of its HP, fewer than max_reflees runs
/// so far, and neither the escape's nor the rest's time up.</summary>
/// <tags>survival, rest, escape</tags>
constexpr bool rest_hit_wants_run(bool hit, int hp, int max_hp, double min_share, int reflees, int max_reflees, bool escape_time_up, bool rest_time_up)
{
	return hit && !rest_may_defend(hp, max_hp, min_share) && reflees < max_reflees && !escape_time_up && !rest_time_up;
}

/// <summary>Whether the defence answers a hit on a resting escape: unless it wanted to run and a leg started (no leg to run falls to the defence,
/// HH-0738).</summary>
/// <tags>survival, rest, escape</tags>
constexpr bool rest_hit_defends(bool wants_run, bool leg_started) { return !(wants_run && leg_started); }

/// <summary>Why a rest's HP does not come back, from the bot's state (HH-0738): hunger 0 stops regeneration, poison eats it, a low hunger
/// slows it, else no cause the state shows. The hunger claim is made only at hunger 0.</summary>
/// <tags>survival, rest, questions</tags>
std::string rest_stall_cause(const survival_view& view);

/// <summary>What a bot's state at its last tick before a death in an escape says (HH-0738): poison (with or without a cure potion), hunger 0,
/// no health potion, no recall scroll, an attacker still on it. Each only when the state shows it.</summary>
/// <tags>survival, escape, questions</tags>
std::string escape_death_cause(const survival_view& view, bool attacked);

/// <summary>Whether a logout should wait: HP below logout_hp, or poisoned (the client refuses a logout while poisoned and restarts its
/// count on every HP drop, screen_on_game.cpp).</summary>
bool hurt_for_logout(const survival_view& view, const survival_thresholds& limits);

/// <summary>Whether an NPC swung at the bot's own tile within memory_ms, from any range (HH-0693: a war unit shoots from 3 tiles).</summary>
/// <tags>survival, threat, escape</tags>
bool hit_me_lately(const seen_entity& npc, bot_time now, bot_time memory_ms);

/// <summary>One NPC in view as the threat count reads it.</summary>
/// <tags>survival, threat</tags>
struct threat_source
{
	tile_pos tile;
	int max_damage = 0;
	bool prey = false;     // a monster (is_prey): it counts when next to the bot
	bool hit_me = false;   // hit_me_lately: it counts wherever it stands, prey or not (a guard or war unit of the other town)
};

/// <summary>An NPC's share of the threat round self: its best hit when it hit the bot lately, or when it is prey next to it; else 0.</summary>
/// <tags>survival, threat</tags>
int threat_share(const threat_source& npc, tile_pos self);

/// <summary>The summed shares of the NPCs round self (threat_share).</summary>
/// <tags>survival, threat</tags>
int threat_of(const std::vector<threat_source>& npcs, tile_pos self);

/// <summary>An NPC in view as a threat source: a hit within memory_ms marks it.</summary>
/// <tags>survival, threat</tags>
threat_source threat_source_of(const seen_entity& npc, const npc_info& info, bot_time now, bot_time memory_ms);

/// <summary>The threat round the bot (HH-0693): the summed best hits of the monsters (prey) next to it and of any NPC that hit it within
/// memory_ms wherever it stands, but the one with id except (0 for none: no entity has id 0).</summary>
/// <tags>survival, threat</tags>
int threat_round(const bot_session& session, const game_data& data, bot_time now, bot_time memory_ms, std::uint16_t except = 0);

/// <summary>Whether something attacks the bot now: a monster next to it swung at it (monster_attacks_me), or any NPC or player (HH-0672)
/// hit it within memory_ms from wherever it stands (HH-0693).</summary>
/// <tags>survival, threat, escape</tags>
bool under_attack(const bot_session& session, const game_data& data, bot_time now, bot_time memory_ms);

/// <summary>Whether an HP reading restarts the server's recall lock (HH-0732): HP fell, and not by a poison tick alone (the lock follows
/// swings and spells only; hp_before below 0 is no reading yet).</summary>
/// <tags>survival, recall, escape</tags>
constexpr bool hit_locks_recall(int hp_before, int hp_now, bool poisoned, bool attacked)
{
	return hp_before >= 0 && hp_now < hp_before && (!poisoned || attacked);
}

/// <summary>Whether the server kept the item of a use: its use_refused count rose, or (a recall scroll) the notice.recall.restricted count did
/// (HH-0732).</summary>
/// <tags>survival, recall, items</tags>
constexpr bool use_was_refused(int uses_refused, int refused_before, int recalls_refused, int restricted_before)
{
	return uses_refused > refused_before || recalls_refused > restricted_before;
}

/// <summary>What a hunt's leaving recall does with the server's recall lock (HH-0732): reads when it is down, waits when what is left is
/// within wait_max_ms, else ends the hunt without the scroll.</summary>
/// <tags>survival, recall, hunt</tags>
enum class leaving_recall { read, wait, skip };
constexpr leaving_recall leaving_recall_step(bot_time lock_left_ms, int wait_max_ms)
{
	if (lock_left_ms <= 0) return leaving_recall::read;
	return lock_left_ms <= static_cast<bot_time>(wait_max_ms) ? leaving_recall::wait : leaving_recall::skip;
}

/// <summary>Whether a leaving recall that has been trying to send since since_ms has run out of time (HH-0732).</summary>
/// <tags>survival, recall, hunt</tags>
constexpr bool recall_try_expired(bot_time since_ms, bot_time now, int try_max_ms)
{
	return now - since_ms >= static_cast<bot_time>(try_max_ms);
}

/// <summary>The tile of the NPC or player (HH-0672) that hit the bot last within memory_ms, from any range; nullopt when none did. A
/// player's swing counts only as player_swing_counts reads it (a refused swing is no attack).</summary>
/// <tags>survival, threat, escape</tags>
std::optional<tile_pos> last_attacker(const bot_session& session, const game_data& data, bot_time now, bot_time memory_ms);

/// <summary>What a flight leg runs from (HH-0693): the attacker, else the nearest monster, else its own tile when it was hit lately (an
/// attacker it cannot see: any way off is a leg); nullopt only when nothing hit it and nothing is near, so a bot under hits always has a
/// leg to try.</summary>
/// <tags>survival, escape, flee</tags>
std::optional<tile_pos> flee_from(tile_pos self, std::optional<tile_pos> attacker, std::optional<tile_pos> nearest, bool hit_lately);

/// <summary>What an escape's rest walks keep their distance from (HH-0704): the last attacker it fled from, else the tile the escape
/// began on; nullopt for a rest that is no escape's (nothing was run from).</summary>
/// <tags>survival, escape, rest</tags>
std::optional<tile_pos> escape_threat(std::optional<tile_pos> attacker, std::optional<tile_pos> escape_start);

/// <summary>Whether a rest walk to tile keeps its distance from threat (HH-0704): no closer to it, in steps, than from; any tile with no
/// threat. A settle leg after an escape once walked back toward the attacker it fled and died on the way.</summary>
/// <tags>survival, escape, rest</tags>
bool keeps_distance(tile_pos from, tile_pos tile, std::optional<tile_pos> threat);

/// <summary>What an escape's walk keeps its distance from (keeps_distance): the escape's threat and, for a flight leg after the first,
/// the escape's start too; nullopt for none.</summary>
/// <tags>survival, escape, flee</tags>
struct leg_bounds
{
	std::optional<tile_pos> threat;
	std::optional<tile_pos> start;
	/// <summary>Whether a walk from from to tile ends no closer to either than from.</summary>
	bool keeps(tile_pos from, tile_pos tile) const { return keeps_distance(from, tile, threat) && keeps_distance(from, tile, start); }
	/// <summary>Whether it bounds anything.</summary>
	bool any() const { return threat.has_value() || start.has_value(); }
};

/// <summary>The bounds of a flight leg (HH-0712): none for the escape's first leg (legs_started 0: any way off); every later leg, a
/// run-again and a run out of a break-out included, ends no closer to the escape's threat (escape_threat) nor to its start than the
/// tile it stands on. A live leg 2 ran from (137,107) to (125,117), 11 then 9 tiles from the escape's start, back past the troll into a
/// helhound's spells, and died.</summary>
/// <tags>survival, escape, flee</tags>
leg_bounds flight_leg_bounds(int legs_started, std::optional<tile_pos> threat, std::optional<tile_pos> escape_start);

/// <summary>A monster in view that an escape's walk keeps clear of (HH-0738): where it stands and how near is too near (its target
/// search range, capped by escape.leg_shun_max_tiles).</summary>
/// <tags>survival, escape, flee</tags>
struct leg_shun
{
	tile_pos tile;
	int radius = 0;
};

/// <summary>Whether a walk from from to tile keeps clear of every shunned monster (HH-0738: in 26 of the 53 escapes that died after more
/// than 5 s on 2026-12-08 a spell landed from a caster more than 14 tiles from where the escape began, met on the way, mostly helhounds
/// and cyclopes): the tile and every step of the straight line to it lie outside each one's radius.</summary>
/// <tags>survival, escape, flee</tags>
bool leg_clear(tile_pos from, tile_pos tile, const std::vector<leg_shun>& shun);

/// <summary>The tiles of an escape's walk away from away_from, in the order its passes are tried (HH-0738): first, when anything is
/// shunned, the usable tiles a full min_from or more from away_from (never fewer: a short leg in a crowd would stay in the attacker's
/// reach) whose line keeps clear of the shunned (leg_clear); then walk_away_tiles' own search (min_from lowered to 2 until a tile
/// passes). A pass with no tile is left out, so the result may be empty. usable is called at most once per tile.</summary>
/// <tags>survival, escape, flee</tags>
std::vector<std::vector<tile_pos>> flight_leg_passes(tile_pos from, tile_pos away_from, int min_from, int reach,
	const std::function<bool(tile_pos)>& usable, const std::vector<leg_shun>& shun);

/// <summary>What a settle leg measures its length from: the nearest monster, else its own tile (out of a danger zone, a full leg any
/// way keeps_distance allows). Never the threat itself (HH-0704 review): from a threat far off every tile near the bot is far enough,
/// and the leg could end two steps away.</summary>
/// <tags>survival, rest</tags>
tile_pos settle_away_from(std::optional<tile_pos> monster, tile_pos self);

/// <summary>Whether an escape waiting out the recall lock runs another flight leg (HH-0693): hit lately (next to it, from range or by
/// something unseen), for the lock cannot run out under hits, and no defence running (it would resume against a gone target after the
/// leg, HH-0666 review).</summary>
/// <tags>survival, escape, recall</tags>
bool runs_again(bool hit_lately, bool defending);

/// <summary>Whether an escape fights its way out (the break-out: the attacker next to it with the least HP left, however hurt): hit
/// lately with no defence running, and its flight legs spent (HH-0697), or no leg to take at all while too hurt for the defence to fight
/// (HH-0712: standing under the hits waiting for a recall lock they keep up kills it; above that line the defence answers a monster it
/// can beat).</summary>
/// <tags>survival, escape, break-out</tags>
bool breaks_out(bool hit_lately, bool defending, bool legs_spent, bool no_leg, bool too_hurt);

/// <summary>Whether an escape's defence starts as a cornered one (HH-0712 part 2: hit_answer, hunt_task::defend): its last leg search
/// found no tile, it was hit lately, and the escape's time (escape_limit_ms) is not up; past it new defences are ordinary ones and the
/// escape settles.</summary>
/// <tags>survival, escape, defence</tags>
constexpr bool escape_cornered(bool no_leg, bool hit_lately, bool escape_time_up) { return no_leg && hit_lately && !escape_time_up; }

// Death memory (HH-0666). A death weighs 1 when it happens and exp(-age / memory_seconds) after, age in play seconds (the bot's
// own time online, so a death is not forgotten while it is logged out).

/// <summary>How a spot weighs the deaths (HH-0729, travel.death_* keys; HH-0710, the rest of the death memory): the defaults are
/// travel_settings' own, with the level rule and the map shares off (level_band 0 turns the level rule off).</summary>
struct death_weighting
{
	int level = 0;                  // the bot's level now
	int level_band = 0;             // a death at a level this far under it ...
	double old_level_share = 1.0;   // ... counts this share
	double map_kind_share = 0.0;    // a death by a kind counts this against every spot on its map with the kind about it (roaming too)
	double map_share = 0.0;         // a death beyond reach counts this against every spot of its map
	double memory_seconds = 10800.0;   // a death's weight falls by e every this many play seconds (travel.death_memory_seconds)
	int reach = 10;                 // tiles round a spot a death counts against it (travel.death_reach_tiles)
	double kind_share = 0.5;        // a death by a kind counts this much against every spot and target of that kind (travel.killer_kind_share)
	double danger_base = 20.0;      // danger_factor: 1 / (1 + (base + per_caution x caution) x danger) (travel.danger_factor_*)
	double danger_per_caution = 20.0;
	double min_weight = 0.02;       // forget_old_deaths drops a death below this weight (about 11.7 h of play at the default memory)
	int max_kept = 40;              // and the oldest past this many
};

/// <summary>The weighting travel's keys give a bot of this level (0: the level rule is off, as for a kind's danger).</summary>
death_weighting death_weighting_for(const travel_settings& travel, int level);

/// <summary>A death's weight now: 1 when fresh, falling by e every memory_seconds of play.</summary>
double death_weight(const death_record& death, double play_seconds, double memory_seconds);

/// <summary>A death's weight with its level rule: death_weight, times old_level_share when it died level_band or more levels below
/// rules.level.</summary>
double leveled_death_weight(const death_record& death, double play_seconds, const death_weighting& rules);

/// <summary>The summed weights of the deaths on map within rules.reach of a width x height area at (x, y).</summary>
double area_danger(const std::vector<death_record>& deaths, std::string_view map, int x, int y, int width, int height, double play_seconds,
	const death_weighting& rules = {});

/// <summary>The summed weights of the deaths by a monster kind (killer_config), times rules.kind_share.</summary>
double kind_danger(const std::vector<death_record>& deaths, int config_id, double play_seconds, const death_weighting& rules = {});

/// <summary>The summed weights of the deaths on a spot's map by any kind about the spot (its mix, roaming included), times
/// rules.map_kind_share: the helhounds that killed a bot on 2ndmiddle weigh on every spot there they roam to.</summary>
double map_kind_danger(const std::vector<death_record>& deaths, const hunting_spot& spot, double play_seconds, const death_weighting& rules);

/// <summary>The summed weights of the deaths on a spot's map, less those within rules.reach of it (area_danger), times rules.map_share.</summary>
double map_danger(const std::vector<death_record>& deaths, const hunting_spot& spot, double play_seconds, const death_weighting& rules);

/// <summary>The factor a danger puts on a score: 1 / (1 + (danger_base + danger_per_caution x caution) x danger), 1 / (1 + (20 + 20 x caution)
/// x danger) by default. A fresh death is 21 to 41 times less, so a spot it just died at loses to any comparable one (rank_spots,
/// bot_spots.h).</summary>
double danger_factor(double danger, double caution, const death_weighting& rules = {});

/// <summary>Each spot's factor for rank_spots: the danger of deaths round it (area_danger), by its monster kind or by a kind about it on its
/// map (the larger of kind_danger and map_kind_danger) and anywhere on its map (map_danger).</summary>
std::vector<double> spot_death_factors(const std::vector<hunting_spot>& spots, const std::vector<death_record>& deaths, double play_seconds,
	double caution, const death_weighting& rules = {});

/// <summary>Drops deaths below rules.min_weight, then the oldest past rules.max_kept.</summary>
void forget_old_deaths(std::vector<death_record>& deaths, double play_seconds, const death_weighting& rules = {});

/// <summary>The npc_configs id of a Killed notify's killer key (npc.&lt;unique_name&gt;.name); -1 for a player's name or an unknown key.</summary>
int killer_config(const game_data& data, std::string_view killer);

/// <summary>Uses potions, food and the cure beside the bot's tasks (HH-0666), the way stat points are spent beside them: none of them is
/// a motion, so a walk or a fight goes on while it drinks.</summary>
/// <tags>survival, items, pacing</tags>
/// <remarks>
/// - Choice: next_item_use on the bot's view each tick; the item by pick_item.
/// - Pacing as a player: a need waits a reaction time (150-450 ms when HP is under flee_hp, else 300-1200 ms, stretched by the pause
///   trait) before the use; one use is out at a time, answered by ItemDepletedEraseItem, set_item_count use_refused or the slot
///   emptying, else given up after escape.use_answer_timeout_ms; the next waits 100 ms after the answer as the client does (item_use_ready, d-076)
///   plus 150-500 ms. A use the server kept (or left unanswered) blocks its kind for refusal_backoff 10-30 s (a refusal repeats while
///   its cause lasts), logged at info once a minute.
/// - The recall scroll is used only on use_recall (the escape task's, the hunt's leaving and boxed-in reads), on the same channel.
/// - The server refuses a scroll within 10 s of damage by a swing or spell (item_manager.cpp, recall_damage_lock_ms) and keeps it
///   (HH-0732). The guard holds that lock from what it sees (an HP fall by attack, a refused scroll) for escape.recall_lock_ms, and
///   use_recall sends nothing while it is up, for every caller.
/// </remarks>
class survival_guard
{
public:
	struct counters
	{
		int potions = 0;     // health, mana and stamina potions spent
		int food = 0;
		int cures = 0;
		int recalls = 0;     // scrolls the server spent (a teleport followed)
		int manuals = 0;     // skill manuals read (HH-0667)
		int refused = 0;     // uses the server kept the item for
	};

	static constexpr bot_time after_answer_ms = 100;
	static constexpr bot_time refusal_log_ms = 60000;  // one refusal line a minute at info, the rest at debug

	/// <summary>The use kinds blocked at now (use_bit mask).</summary>
	std::uint8_t blocked(bot_time now) const;
	/// <summary>Blocks a use kind until until_ms (a refusal's back-off).</summary>
	void block(item_use::type use, bot_time until_ms) { m_blocked_until[use] = until_ms; }

	/// <summary>At login: nothing out, nothing wanted, the counts at 0.</summary>
	void reset();
	/// <summary>Every tick in the game while alive: follows a use out, else uses what next_item_use wants once its reaction time passed.
	/// A need newly seen may be a slip of mind (HH-0688): the bot notices it late, one more ordinary reaction time later for a bright bot,
	/// up to three for a new player, even when HP is critical; a health potion is also held until HP falls to a line between its potion
	/// line (bright) and its flee line (a new player), never while the threat next to it could kill it. burst_damage and burst_round are
	/// the brain's burst read (HH-0702, 0 for none): a burst that foresees HP under the flee line takes the quick reaction, one round of it
	/// that could kill counts as lethal, and a potion only the burst called for is a thought.</summary>
	void update(bot_session& session, const game_data& data, const personality& traits, const escape_settings& escape, bool mage, bool fighting,
		int threat, int burst_damage, int burst_round, std::mt19937& random, bot_time now, const wits& mind = {}, bool road_potion = false);
	/// <summary>Reads a recall scroll now when one is held, no use is out and the server's recall lock is not believed up; true when the
	/// request went out.</summary>
	bool use_recall(bot_session& session, const game_data& data, bot_time now);
	/// <summary>Whether the server's recall lock is believed up at now (a hit or a refused scroll within escape.recall_lock_ms).</summary>
	bool recall_locked(bot_time now) const { return !reached(now, m_recall_lock_until_ms); }
	/// <summary>How long the believed recall lock still has to run at now (0 when it is down).</summary>
	bot_time recall_lock_left(bot_time now) const { return reached(now, m_recall_lock_until_ms) ? 0 : m_recall_lock_until_ms - now; }
	/// <summary>Starts the recall lock at now for lock_ms (a hit seen, a refusal); never shortens one running.</summary>
	void note_recall_lock(bot_time now, bot_time lock_ms) { m_recall_lock_until_ms = std::max(m_recall_lock_until_ms, now + lock_ms); }
	/// <summary>Reads the manual in a bag slot now when no use is out (on the potions' channel, so their pacing holds); true when the
	/// request went out. SkillTrainSuccess and ItemDepletedEraseItem answer it.</summary>
	bool use_manual(bot_session& session, int slot, bot_time now);
	/// <summary>Whether a use is out or the pause after the last one runs (an errand waits before reading a manual).</summary>
	bool busy(bot_time now) const { return m_pending.has_value() || !reached(now, m_next_use_ms); }
	/// <summary>Whether a health potion is out now (an escape waits for its answer).</summary>
	bool drinking_health() const { return m_pending && m_pending->use == item_use::health; }
	const counters& used() const { return m_used; }

private:
	struct pending_use
	{
		int slot = -1;
		int item_id = 0;
		item_use::type use = item_use::health;
		int used_before = 0;
		int refused_before = 0;
		int restricted_before = 0;   // character.recalls_refused: the notice a refused recall scroll sends
		bot_time sent_ms = 0;
	};

	bool send(bot_session& session, int slot, item_use::type use, bot_time now);
	void follow(const bot_session& session, std::mt19937& random, bot_time now, const escape_settings& escape);

	bot_time m_recall_lock_until_ms = 0;
	int m_last_hp = -1;                       // the HP of the last tick in game, for the hits that restart the recall lock
	std::optional<pending_use> m_pending;
	std::optional<item_use::type> m_wanted;   // a need seen, waiting out the reaction time
	bot_time m_act_at_ms = 0;
	bot_time m_prompt_at_ms = 0;              // m_act_at_ms without a slip's lateness: a lethal threat brings a potion back to it
	bool m_critical = false;                  // the need was timed with the quick reaction (foreseen HP under the flee line)
	int m_hold_hp = 0;                        // a slip's held health potion waits until HP falls under this (0: no hold)
	bot_time m_next_use_ms = 0;
	std::array<bot_time, item_use::manual + 1> m_blocked_until{};
	bot_time m_next_refusal_log_ms = 0;
	counters m_used;
};

} // namespace hb::bot_host
