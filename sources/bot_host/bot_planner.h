// bot_planner.h: the brain's pure decisions (HH-0655 plan section 1): which monster to fight, whether a player has it, whether an item
// is worth carrying, how fast to swing and where to hunt. No network, no clock of their own: --brain-check runs them on made-up states
// against the real game data.

#pragma once

#include "bot_clock.h"
#include "bot_game_data.h"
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
struct loot_settings;
struct map_info;
struct monster_stats;
struct npc_info;
struct wits;
class world_data;

/// <summary>Whether a monster is game for a bot at all: it gives exp (shopkeepers, guards and town NPCs give none) and is no boss.</summary>
/// <tags>planner, prey, monsters</tags>
/// <remarks>Side is not a test: rabbits and cats are side 0 like the shopkeepers (npc_configs). Bosses: dragon 34, gargoyle 38,
/// centaur 39, abaddon 48 (HH-0655 plan section 2).</remarks>
bool is_prey(const npc_info& npc);

/// <summary>Whether a monster is a training dummy (npc_type 34: the barracks' dummy and attack_dummy, npc_configs). d-197: bots train on
/// them only at low levels (travel.dummy_max_level), and a dummy is no pit prey (it does not come at a tag).</summary>
/// <tags>planner, prey, monsters, dummy</tags>
bool is_training_dummy(const npc_info& npc);

/// <summary>The share of its swings score_target takes as hits before it has learnt a monster (a spell's damage, which carries its own
/// chances, is divided by it, HH-0668).</summary>
constexpr double prior_hit_chance = 0.6;
/// <summary>The share of a monster's swings the planner and the exit check (HH-0791) take as hits on the bot.</summary>
constexpr double monster_hit_chance = 0.5;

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
	// The prey gate (HH-0729, travel.spot_max_hit_share / spot_max_kill_risk / spot_gate_min_level; 0 shares = off): score_target takes no
	// new prey whose best hit passes max_hit_share of max_hp, or whose kill at full HP costs more than max_kill_risk of it
	double max_hit_share = 0.0;
	double max_kill_risk = 0.0;
	int gate_min_level = 0;        // the gate holds from this level up
	// HH-0763 (hunt.min_damage_over_regen; 0 = off): score_target takes no prey it would hurt slower than this many times its regeneration
	double min_damage_over_regen = 0.0;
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

/// <summary>weapon_of's arm for item_id (0: fists), whether or not it is equipped: the weapon a caster would take out (HH-0763).</summary>
/// <tags>planner, weapon, swing time</tags>
weapon_arm arm_of(const game_data& data, const bot_character& character, int item_id);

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

/// <summary>The damage a monster must outlive, in fight_ms, before a fight left on fight_overrun is reported as unkillable (HH-0755):
/// share times its most HP plus the most it can heal in that time (one roll of 1..(hp_max - hp_min) / 2 + 5 each
/// npc_regen_interval_ms, and one more for the roll under way). Share 0 reports every overrun.</summary>
/// <tags>planner, combat, give up, report</tags>
/// <remarks>The 33 overruns of the 2026-12-08 side run all fell short: 6 to 69 damage against 34 to 108 needed. The bot fought too
/// slowly (casts cut off at a 54% share, 4.0 damage a landed cast), while a one-cast estimate holds for 82-87% of spell kills.</remarks>
int unkillable_damage(const npc_info& npc, bot_time fight_ms, double share);
constexpr bot_time npc_regen_interval_ms = 15000;   // fixed: the server's HpUpTime (game.h), an NPC's regeneration roll (entity_manager.cpp)

/// <summary>A monster's average regeneration in HP a second (HH-0763): unkillable_damage's roll of 1..(hp_max - hp_min) / 2 + 5 each
/// npc_regen_interval_ms, at its mean.</summary>
/// <tags>planner, combat, regen</tags>
double npc_regen_per_second(const npc_info& npc);

/// <summary>The damage a second a fighter expects to deal: its damage a swing at prior_hit_chance, over its swing time (HH-0763).</summary>
/// <tags>planner, combat</tags>
double fighter_damage_per_second(const fighter& me);

/// <summary>Whether damage_per_second beats margin times the monster's average regeneration (HH-0763). A margin at or below 0 is off.</summary>
/// <tags>planner, combat, regen</tags>
/// <remarks>2026-12-08 side run: bare-handed fights at about 0.3 damage/s against about 0.4 HP/s of regen ran to the give-up.</remarks>
bool outpaces_regen(double damage_per_second, const npc_info& npc, double margin);

/// <summary>Whether a fight under way is outpaced by the monster's regeneration (HH-0763): after check_seconds of fighting, and twice
/// its expected time, the damage dealt in it (anyone's) came slower than margin times that regeneration. Margin at or below 0 is off;
/// no damage at all is left to the zero-damage rules (dry swings and casts, unkillable_finding).</summary>
/// <tags>planner, combat, regen, give up</tags>
bool fight_outpaced(int damage, bot_time fighting_ms, double expected_seconds, const npc_info& npc, double margin, int check_seconds);

/// <summary>Whether fight_outpaced may leave the target (HH-0763 review): not in a defence, not boxed in (no free side), and not while the
/// target hits the bot (HH-0701: such a target is fought to the end; a losing fight is the retreat's and the escape's).</summary>
/// <tags>planner, combat, regen, give up</tags>
bool outpaced_leave_allowed(bool defending, bool free_side, bool hits_bot);

/// <summary>Whether a spell fight has stopped paying (HH-0763): the steps back before a cast are spent (precast_step_back_max) and
/// cut_off_interrupts casts in a row were cut off (0: never). The overrun fights cast into cut-offs at a 54% share, 7% log-wide.</summary>
/// <tags>planner, combat, magic</tags>
bool casting_cut_off(int step_backs, int step_back_max, int interrupts_in_row, int cut_off_interrupts);

/// <summary>What the bot did in a fight it left on fight_overrun (HH-0755), for the unkillable report candidate: its combat mode, how it
/// fought, what it sent and what came back. Counted since the target was last picked (fight_overrun's clock spans every fight with it).</summary>
/// <tags>planner, combat, give up, report</tags>
struct overrun_fight
{
	std::string_view combat_mode = "?";   // bot_character::combat_mode_text: on, off or ? (no echo yet)
	bool by_spell = false;
	bool fists = false;                   // no weapon in hand (weapon_of: item 0)
	int swings = 0;                       // swings and releases at the target
	int casts = 0;                        // of them, releases
	int landed = 0;                       // casts the MP fall confirmed
	int fizzled = 0;
	int interrupted = 0;
	int unanswered = 0;                   // unpaid, refused or abandoned casts
	int hits = 0;                         // damage entries on the target (anyone's)
	int damage = 0;                       // damage on the target (anyone's)
	int dry = 0;                          // swings or casts since its last damage entry
	int dry_limit = 0;                    // the give-up for them (max_dry_swings, or dry_cast_limit by spell)
	int step_backs = 0;                   // steps back before a cast (magic.precast_step_back_max)
	int no_attack_exits = 0;              // walks off a no-attack tile to cast (magic.no_attack_exit_max)
	int refused = 0;                      // motions the server refused (any motion_reject reason)
};

/// <summary>The fight as the unkillable report candidate's tail reads it: "; fight since the pick: mode on, by spell, 8 swings, 8 casts
/// (7 landed, 0 fizzled, 1 cut off, 0 unanswered), 0 hits for 0 damage, 8 dry of 40, 4 steps back, 0 no-attack exits, 0 motions
/// refused". Only numbers vary within one mode and way of fighting, so such reports stay one finding (normalize_report_fact).</summary>
/// <tags>planner, combat, give up, report</tags>
std::string overrun_fight_text(const overrun_fight& fight);

/// <summary>Whether a fight left on fight_overrun is an unkillable finding (HH-0755): its damage reached needed (unkillable_damage), or
/// zero_damage_attacks landed casts and swings (0 off) did no damage at all, as on a monster that takes none. Else the fight was slow.</summary>
/// <tags>planner, combat, give up, report</tags>
bool unkillable_finding(const overrun_fight& fight, int needed, int zero_damage_attacks);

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
		no_cast_tile, // no tile to cast from outside a no-attack area (HH-0760): its hits do not bring it back, it cannot be cast at from here
		outpaced,     // its regeneration outpaces the hands the bot has left (HH-0763): its hits do not bring it back
	};
}

/// <summary>Whether a monster that hits the bot may be fought again before its ignore time is out: only after leaving it for reasons
/// of place or HP (lost, retreat, ending, pack). The others hold, or an attacker would undo the give-up on every hit (HH-0664 review 3).</summary>
/// <tags>planner, combat, give up</tags>
bool attacker_overrides(give_up::type why);

/// <summary>What a live leave entry does to a monster in the scan (HH-0736): hard holds skip it; soft holds let it through every filter
/// and take it only when nothing else passes them (pick_with_holds).</summary>
/// <tags>planner, hunt, give up</tags>
enum class leave_hold
{
	none,   // the entry gives way: the monster is an ordinary candidate
	soft,   // boxed in, or a hitter within the leave's cooldown: a candidate of last resort
	hard,   // left alone
};

/// <summary>The leave hold for a monster it left: boxed in, any neighbour is a way out, but a left one only as the last resort (it was
/// re-picked every 30 ms before); a monster that hits it overrides an entry that allows it, but within the leave's cooldown only as the
/// last resort.</summary>
/// <tags>planner, hunt, give up</tags>
leave_hold leave_entry_hold(bool boxed, bool override_allowed, bool cooling);

/// <summary>The pick among candidates by value (values below 0 are closed): the best of those no leave entry holds, else the best held
/// one (HH-0736). While a held one is open, a candidate not next to the bot does not pass it: the bot fights what is at it rather than
/// walk away under its hits. The index, and whether it is a held one; nullopt when none is open.</summary>
/// <tags>planner, hunt, give up</tags>
std::optional<std::pair<std::size_t, bool>> pick_with_holds(const std::vector<double>& values, const std::vector<bool>& held,
	const std::vector<bool>& adjacent);

/// <summary>The break-out scores with every monster it left closed (-1) while another next to it is open: a weakest-first repick takes a
/// fresh neighbour, and the left one only when it is all there is (HH-0736).</summary>
/// <tags>planner, hunt, give up</tags>
std::vector<double> break_out_without_left(std::vector<double> scores, const std::vector<bool>& left);

/// <summary>A break-out pick (boxed in) of a monster it left starts its fight clock afresh: the stored time of the leave would end the
/// fight at once on fight_overrun (HH-0736). Erases the monster's entry in fought.</summary>
/// <tags>planner, hunt, give up</tags>
template <typename ignored_map, typename fought_map, typename id_type>
void restart_fight_clock(bool boxed, const ignored_map& ignored, fought_map& fought, id_type id)
{
	if (boxed && ignored.contains(id)) fought.erase(id);
}

/// <summary>Whether a walk out of a closing ring holds the scan and the hit answer off (HH-0736): while that walk runs and its hold
/// (pack.ring_walk_hold_ms from its start) is not out, unless no side is free, where the break-out pick runs. Live, a pick 20 ms after the
/// walk-out started cancelled it with 0 steps, and the box-in rule left the same ant again 240 ms later: 147 times in a minute. Released
/// (ring_walk_released) it ends early: a walk that goes nowhere does not stand the bot unanswered under its ring.</summary>
/// <tags>planner, hunt, pack</tags>
bool ring_walk_holds(std::optional<bot_time> hold_until_ms, bool walking, bool boxed, bool released, bot_time now);

/// <summary>Whether a walk-out's hold is released early (HH-0736 review): no step confirmed stall_ms after its start (the walk is stuck),
/// or the bot at its retreat line (should_retreat), where it defends itself rather than walk on under the hits.</summary>
/// <tags>planner, hunt, pack</tags>
constexpr bool ring_walk_released(bot_time walked_ms, int steps_confirmed, bot_time stall_ms, bool at_retreat_line)
{
	return at_retreat_line || (steps_confirmed == 0 && walked_ms >= stall_ms);
}

/// <summary>Whether the box-in may leave its target for a walk-out: not when the last walk-out went nowhere (no step confirmed), or each
/// stall would release the hold, the scan would take the ant back, and the box-in would leave it again (HH-0736 review). It fights where it
/// stands and walks again once the target is gone.</summary>
/// <tags>planner, hunt, pack</tags>
constexpr bool ring_leave_allowed(bool has_target, bool last_walk_out_stalled) { return !(has_target && last_walk_out_stalled); }

/// <summary>Whether the stop leaves the target (fight and step-back alike): past the stop's grace, a side free, and the target not
/// hitting the bot. A hitter is fought to the end (HH-0701); the step-back once left it regardless, so the scan picked it back and the
/// fight stepped back again (HH-0736 live: 9 such leaves of one ant in a minute).</summary>
/// <tags>planner, hunt</tags>
constexpr bool ending_leaves_target(bool grace_over, bool free_side, bool hits_bot) { return grace_over && free_side && !hits_bot; }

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

/// <summary>Whether a spot tile is near enough for a walk away (HH-0701): within max_tiles of the bot. A spot tile farther off is a walk
/// across the map with the chaser behind it (59 s and 134 steps in the live run); walk_away_tiles round the bot is taken instead.</summary>
/// <tags>planner, retreat, walk away</tags>
bool within_flee_reach(tile_pos from, tile_pos tile, int max_tiles);

/// <summary>Whether a hunt answers an attacker now while it wraps up (HH-0701): the hit was first noticed at noticed_ms, and a slip's
/// late_ms (0 for none) has passed since. Nothing noticed, no answer.</summary>
/// <tags>planner, chaser, intelligence</tags>
bool chaser_answer_due(std::optional<bot_time> noticed_ms, bot_time late_ms, bot_time now);

/// <summary>Whether a monster counts as hitting the bot for a scan (HH-0701 review): it swung at it from next to it, or, while the hunt
/// wraps up, hit it from any range. A wrap-up scan takes only these, and they skip the view-edge, lost-place, detour and pack-pull checks
/// (the hazard check stays on the swing from next to it).</summary>
/// <tags>planner, chaser</tags>
constexpr bool wrap_up_hitter(bool wrapping, bool attacker, bool hit_lately) { return attacker || (wrapping && hit_lately); }

/// <summary>Whether a scan takes only what hits the bot, from any range (HH-0703): a hunt wrapping up (HH-0701), a defence (a helhound's
/// spells from 7 tiles were never answered: the defence took only a monster next to it), or a hunt answering a hit on its way to the spot
/// (never prey it passes). Such a scan's hitter is wrap_up_hitter with this as its first argument.</summary>
/// <tags>planner, chaser, defence</tags>
constexpr bool scans_hitters_only(bool wrapping, bool defending, bool travelling) { return wrapping || defending || travelling; }

/// <summary>Hits by monsters the hunt will not fight (HH-0703), kept by the brain across defences (each hit_answer starts a new one): a
/// count within a window, and a slip's extra hits rolled once at its first hit.</summary>
/// <tags>planner, defence, escape</tags>
struct unbeatable_hits
{
	int hits = 0;
	std::optional<bot_time> last_ms;
	int slip_hits = 0;   // the escape waits this many hits more (d-182: a slip, rolled once an episode)
};

/// <summary>Counts one hit by a monster the scan will not take: a hit window_ms or more after the last starts a new count (and a new slip
/// roll). True when it started a new count.</summary>
/// <tags>planner, defence, escape</tags>
bool note_unbeatable_hit(unbeatable_hits& episode, bot_time now, bot_time window_ms);

/// <summary>Whether a hit by a monster the scan will not take asks for an escape (HH-0703): the key is on and the hits counted reach
/// hits_before plus the slip's extra hits. Else the bot walks away (hitter_walk_tiles).</summary>
/// <tags>planner, defence, escape</tags>
constexpr bool unbeatable_escape_due(bool escape_on, const unbeatable_hits& episode, int hits_before)
{
	return escape_on && episode.hits >= hits_before + episode.slip_hits;
}

/// <summary>Whether a hit by a monster the scan did not take counts towards the escape (HH-0703, unbeatable_hits). judged_hitter: the scan
/// rejected the hitter itself (too risky, one hit could kill, a kind too strong here, out of reach), which always counts. held_by_self: the
/// bot's own state held it (too hurt, out of mana, a give-up left that monster alone), which counts only in a defence or a hit answered on
/// the way (answering); at its spot a hunt walks such a hitter off as before (a retreat or a break-off is no escape).</summary>
/// <tags>planner, defence, escape</tags>
constexpr bool counts_as_unbeatable(bool judged_hitter, bool held_by_self, bool answering) { return judged_hitter || (held_by_self && answering); }

/// <summary>Whether a monster standing in a danger zone is passed over by the scan (HH-0712). Prey in a zone is, but a hitter (one
/// hitting the bot, wrap_up_hitter) next to it is judged as any other (check_prey): answering it takes no step into the zone, and refusing
/// it for the place alone counted it unbeatable (counts_as_unbeatable) and asked an escape that had no tile out of the zone to run to
/// (live: a level 30 mage stood under an orc's 12 hits). A hitter further off stays refused: the approach walk keeps out of the zones.</summary>
/// <tags>planner, danger, defence</tags>
constexpr bool danger_zone_refuses(bool target_in_zone, bool hitter, bool adjacent) { return target_in_zone && !(hitter && adjacent); }

/// <summary>Whether a defence takes a hitter past the scan's refusals (HH-0712 part 2): cornered (an escape with no flight leg to take) and
/// the monster hits it. Too risky, a kind too strong here, in a danger zone, a give-up, too hurt: none of them stands it under the hits
/// any more (live: a level 36 mage with 190 MP stood 15 s under an ogre it judged too risky, cast nothing and died). It still needs a
/// path to the hitter.</summary>
/// <tags>planner, defence, escape</tags>
constexpr bool cornered_takes(bool cornered, bool hitter) { return cornered && hitter; }

/// <summary>Whether the scan takes a monster check_prey judged: eligible, boxed in (the break-out's pick, HH-0697), or a cornered
/// defence's hitter (taken_anyway: cornered_takes).</summary>
/// <tags>planner, defence, escape</tags>
constexpr bool scan_takes(bool eligible, bool boxed, bool taken_anyway) { return eligible || boxed || taken_anyway; }

/// <summary>Whether the scan passes over a monster for standing in a danger zone (danger_zone_refuses), never a cornered defence's hitter
/// (taken_anyway: cornered_takes).</summary>
/// <tags>planner, defence, danger</tags>
constexpr bool scan_zone_refuses(bool taken_anyway, bool target_in_zone, bool hitter, bool adjacent)
{
	return !taken_anyway && danger_zone_refuses(target_in_zone, hitter, adjacent);
}

/// <summary>How far from what hits it a walk away ends (HH-0703): retreat_tiles, and past the hitter's target search range, so it does not
/// walk up again at once (search_range 0 for none seen).</summary>
/// <tags>planner, defence, retreat</tags>
constexpr int hitter_walk_tiles(int retreat_tiles, int search_range) { return retreat_tiles > search_range ? retreat_tiles : search_range + 1; }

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

/// <summary>Whether prey met on the way to the spot is worth the detour (HH-0700): its value at least floor_share of the spot's prey's
/// value at the same distance. With no value for the spot's prey (none, or no prey for this bot) any is.</summary>
/// <tags>planner, target score, detour</tags>
bool worth_detour(double value, double spot_value, double floor_share);

/// <summary>Whether prey is met on the way to the spot (HH-0700): on the spot's map and farther than detour_tiles from its rectangle. Off
/// the spot's map (a door mid-hunt) it is not: no floor there.</summary>
/// <tags>planner, target score, detour</tags>
bool on_the_way(bool on_spot_map, int tiles_from_spot, int detour_tiles);

/// <summary>Whether the bot would not fight a monster that attacked it (HH-0773): a kind too strong for it (is_dangerous), one hit that
/// could kill it, or too risky, judged as a hitter is (no prey gate, no regen rule). No prey (a boss, a town NPC) is not counted.</summary>
/// <tags>planner, target score, detour</tags>
bool refuses_fight(const npc_info& npc, const monster_stats* learned, fighter me);

/// <summary>A monster in view the bot would not fight (refuses_fight): its object id and tile, for the detour shun (HH-0773).</summary>
/// <tags>planner, target score, detour</tags>
struct shun_mark
{
	std::uint16_t id = 0;
	tile_pos tile;
};

/// <summary>Whether tile lies closer than tiles (diagonals one step) to a shunned monster other than self_id (HH-0773): a monster never
/// shuns itself. A reach of 0 or less is off.</summary>
/// <tags>planner, target score, detour</tags>
bool near_shunned(tile_pos tile, const std::vector<shun_mark>& marks, int tiles, std::uint16_t self_id);

/// <summary>Whether a scan that found no target still saw prey it waits on (HH-0700 review): prey it is too hurt for, or prey near a
/// lost place. Such a scan is no want of prey, so the no-prey timeout does not end the hunt for it.</summary>
/// <tags>planner, target score, lost targets</tags>
bool prey_waits(int held_back, int lost_skipped);

/// <summary>Whether a tile lies within edge_tiles of the edge of the server's view round self (world_view::interest_x / interest_y), or past
/// it: prey there leaves view at the bot's first step away (HH-0700). 0 edge tiles flags only what is past the edge.</summary>
/// <tags>planner, target score, view</tags>
bool near_view_edge(tile_pos self, tile_pos tile, int edge_tiles);

/// <summary>Where a target went out of sight (HH-0700): where it was last seen, and until when no prey near it is taken.</summary>
struct lost_place
{
	tile_pos tile;
	bot_time until_ms = 0;
};

/// <summary>Drops the lost places whose time ran out, then whether tile lies within radius tiles of any left.</summary>
/// <tags>planner, target score, lost targets</tags>
bool near_lost_place(std::vector<lost_place>& places, tile_pos tile, int radius, bot_time now);

/// <summary>Drops the times older than window_ms, then whether count or more are left: a bot that keeps picking prey and losing it
/// (HH-0700).</summary>
/// <tags>planner, lost targets, thoughts</tags>
bool loss_loop(std::vector<bot_time>& times, bot_time now, bot_time window_ms, int count);

/// <summary>Whether prey is beyond the leash (HH-0740): more than leash_tiles from the spot's rectangle (tiles_from_spot). Only once the
/// bot has been at its spot (arrived); on the way there prey is judged by the detour rules. A leash of 0 is off.</summary>
/// <tags>planner, target score, leash</tags>
constexpr bool beyond_leash(bool arrived, int prey_tiles_from_spot, int leash_tiles)
{
	return arrived && leash_tiles > 0 && prey_tiles_from_spot > leash_tiles;
}

/// <summary>A player in view: its object id and tile.</summary>
/// <tags>planner, courtesy</tags>
struct player_spot
{
	std::uint16_t id = 0;
	tile_pos tile;
};

/// <summary>Whether a player in view counts as a contestant for prey (HH-0767): it stepped, swung or cast within active_window_ms. An idle,
/// AFK or shopping player never made a move the bot saw, so it does not. A window of 0 counts every player.</summary>
/// <tags>planner, courtesy</tags>
bool player_contests(std::optional<bot_time> active_ms, bot_time now, bot_time active_window_ms);

/// <summary>Whether another player will have this monster first (HH-0740): one stands within contest_tiles of it and nearer to it than the
/// bot; at the same distance the lower object id takes it (both sides judge alike, so exactly one yields). A radius of 0 is off. The
/// player's own hits are player_engaged's business (d-159); this is the prediction before any.</summary>
/// <tags>planner, target score, courtesy</tags>
bool contested_by_player(const std::vector<player_spot>& players, tile_pos monster, tile_pos self, std::uint16_t own_id, int contest_tiles);

/// <summary>How many of the tiles lie within radius tiles of tile.</summary>
/// <tags>planner, crowd</tags>
int players_near(const std::vector<tile_pos>& players, tile_pos tile, int radius);

/// <summary>The factor a spot's score takes for the crowd the bot saw there (HH-0740): 1 up to free_players players about it, falling to
/// 1 / (1 + penalty) at twice as many, as the memory fades over memory_seconds. Bounded, so a crowded spot is dearer, never shut.</summary>
/// <tags>planner, spots, crowd</tags>
double crowd_factor(double players, double age_seconds, int free_players, double penalty, int memory_seconds);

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
/// player's kill or drop, an item from a map block) is never its (courtesy, d-159), except gold that pick_free_gold finds free (HH-0768).</summary>
/// <tags>planner, loot, courtesy</tags>
bool own_drop(int source_npc, bool dropped, bot_time seen_ms, const std::vector<own_kill>& kills, bot_time now);
constexpr bot_time loot_window_ms = 20000;

/// <summary>Gold on top of a ground tile in view, and when the bot first saw it there (HH-0768).</summary>
/// <tags>planner, loot, free gold</tags>
struct gold_pile
{
	tile_pos tile;
	bot_time seen_ms = 0;
};

/// <summary>The nearest gold pile that is free for the bot to take (HH-0768): within rules.free_gold_detour_tiles of from, and either no
/// active player (active_players: the tiles of those player_contests counts) within rules.free_gold_player_radius of it, or seen lying
/// rules.free_gold_grace_seconds or longer. Gold beside a player still fighting or looting there is theirs for the grace time (d-159).
/// nullopt when none is free, or with a detour of 0.</summary>
/// <tags>planner, loot, free gold, courtesy</tags>
/// <remarks>The age is now - seen_ms, a lower bound: the world view forgets a tile that leaves its view and stamps it afresh when it
/// comes back.</remarks>
std::optional<tile_pos> pick_free_gold(const std::vector<gold_pile>& piles, tile_pos from, const std::vector<tile_pos>& active_players, bot_time now,
	const loot_settings& rules);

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

/// <summary>Whether a looted item is worth carrying (HH-0655 plan section 3, HH-0734): gold always; a quest item of the loot settings
/// (up to special_max_carried of all kinds together); gear that beats what it wears (is_gear_upgrade: it puts it on); consumables up to a stack of 10; anything
/// else when it sells for the bar a stone (sell_bar_per_stone x (1 - greed)) or, while the load after the pickup stays light
/// (light_load_share of the carry weight), when the shop pays min_sale_gold for it. Never past the carry weight, and never into the last
/// free bag slots (a reserve of reserve_base down by round(greed x reserve_span)) unless it joins a stack or is gold, a quest item or an
/// upgrade. An upgrade the server refused (refused: bag slots, as bot_session::refused_equips) or one it already carries a copy of is
/// no upgrade. The sale itself is the next errand's (judge_bag).</summary>
/// <tags>planner, loot, judge item</tags>
/// <remarks>Weights: an items row's weight is in thousandths of a stone and a stack weighs weight x count; the carry limit is the
/// max_load formula in stones x 1000 (player_stats.cpp calc_max_load), what bot_character::max_load holds before the x 1000.</remarks>
item_judgement judge_item(const game_data& data, const bot_character& character, int item_id, int count, double greed, bool caster,
	const std::vector<int>& refused, const loot_settings& rules);

/// <summary>A ground item the bot judged not worth taking, and until when it is not judged again (HH-0734).</summary>
/// <tags>planner, loot, judge item</tags>
struct left_drop
{
	tile_pos tile;
	int item_id = 0;
	bot_time until_ms = 0;
};

/// <summary>Remembers that the item on a tile was left, for memory_ms (nothing for 0); the same tile and item only renew their time.</summary>
/// <tags>planner, loot, judge item</tags>
void remember_left(std::vector<left_drop>& memory, tile_pos tile, int item_id, bot_time now, bot_time memory_ms);

/// <summary>Drops the entries whose time ran out, then whether this item on this tile was left: a different item that landed on the
/// tile is judged afresh.</summary>
/// <tags>planner, loot, judge item</tags>
bool recently_left(std::vector<left_drop>& memory, tile_pos tile, int item_id, bot_time now);

/// <summary>Remembers free gold on a tile the bot could not reach or the server refused (HH-0768), so it is passed over for
/// rules.free_gold_retry_seconds (at least 30 by its range): not at every scan, and apart from loot.left_memory_seconds, which may be 0.
/// recently_left reads the memory.</summary>
/// <tags>planner, loot, free gold</tags>
void remember_failed_gold(std::vector<left_drop>& memory, tile_pos tile, int item_id, bot_time now, const loot_settings& rules);

/// <summary>The weight the bag holds, in the items' thousandths of a stone.</summary>
/// <tags>planner, weight</tags>
long long carried_weight(const game_data& data, const bot_character& character);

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

/// <summary>What made a danger_zone (HH-0773 route dangers): a spawn area, where a kind killed the bot, where a monster was seen.</summary>
namespace zone_kind
{
	enum type
	{
		spawn,
		death,
		sighting,
	};
}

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
	zone_kind::type kind = zone_kind::spawn;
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

/// <summary>A side's number as npc_configs and the server count it: 1 aresden, 2 elvine, 0 anything else (a traveller).</summary>
/// <tags>planner, hazard, side</tags>
int side_number(std::string_view side);

/// <summary>Whether an NPC would attack the bot on sight (HH-0695): the server's target_search (entity_manager.cpp) for an NPC of side
/// under 10 that deals damage, searches for targets (target_search_range above 0, so no shopkeeper, official or gail) and is no prey (a war
/// unit, a guard, a tower). A traveller only when it is a criminal (the neutral guard, side 0, takes it too); a citizen when the NPC is of
/// the other side, or of its own once it is a criminal; a neutral NPC (side 0) never targets a citizen.</summary>
/// <tags>planner, hazard, war units, guards</tags>
/// <remarks>The server's rule, so it stays in code (d-167). Monsters (side 10) are prey or bosses: the hunt's own rules judge them.</remarks>
bool hostile_unit(const npc_info& npc, int own_side, bool criminal);

/// <summary>The radius of a hostile unit's danger zone: its attack range, or its target search range when keep_out_of_notice and that is
/// larger, plus margin_tiles (hazard_settings).</summary>
/// <tags>planner, hazard</tags>
int hazard_reach(const npc_info& npc, int margin_tiles, bool keep_out_of_notice);

/// <summary>A hostile unit in view as a danger zone: a square of radius tiles round it (the server measures ranges by the larger of the
/// two axis distances).</summary>
/// <tags>planner, hazard</tags>
struct hazard_zone
{
	std::uint16_t id = 0;
	int config_id = -1;
	tile_pos centre;
	int radius = 0;          // as the bot judges it: a slip's misjudgement is taken off (judged_radius)
	bool closing = false;    // walking at the bot (bot_pack.h closing_in)
	bool contains(tile_pos tile, int slack = 0) const
	{
		const int dx = tile.x > centre.x ? tile.x - centre.x : centre.x - tile.x;
		const int dy = tile.y > centre.y ? tile.y - centre.y : centre.y - tile.y;
		return (dx > dy ? dx : dy) <= radius + slack;
	}
};

/// <summary>Whether a tile is in any of the zones, each grown by slack tiles.</summary>
/// <tags>planner, hazard</tags>
bool in_hazard(const std::vector<hazard_zone>& zones, tile_pos tile, int slack = 0);

/// <summary>Whether a walk plans round the zones (navigator::plan): there are some, it does not start in one (that walk is the way out),
/// and some goal lies outside them.</summary>
/// <tags>planner, hazard, pathing</tags>
bool shuns_hazards(const std::vector<hazard_zone>& zones, tile_pos start, const std::vector<tile_pos>& goals);

/// <summary>The zone the bot must walk away from now: one it stands in, or one whose unit walks at it from within closing_buffer tiles of
/// its edge; of those, the one it stands deepest in (its distance less the radius the smallest). nullptr when none presses.</summary>
/// <tags>planner, hazard, closing</tags>
const hazard_zone* pressing_hazard(const std::vector<hazard_zone>& zones, tile_pos self, int closing_buffer);

/// <summary>A walk out of a pressing zone (hunt_task::check_hazard): the zone, the least distance from its unit the walk ends at, and
/// whether it counts toward the hunt's break-offs (pack_settings disengage_leave_count).</summary>
/// <tags>planner, hazard</tags>
struct hazard_flight
{
	hazard_zone zone;
	int min_from = 0;      // past the closing band (radius + closing_buffer), and at least radius + flee_slack
	bool counts = false;   // a hunt on its spot only: neither a defence nor a hunt still travelling to the spot
};

/// <summary>The walk out a bot standing at self needs now, if a zone presses it (pressing_hazard). It ends past the closing band, so a unit
/// still walking at the bot no longer presses it there and the flight is not taken again at once.</summary>
/// <tags>planner, hazard, closing</tags>
std::optional<hazard_flight> plan_hazard_flight(const std::vector<hazard_zone>& zones, tile_pos self, int flee_slack, int closing_buffer,
	bool on_spot);

/// <summary>Drops the goals inside any zone (navigator::walk_to, go_through_door): a walk never ends where a hostile unit would attack,
/// so an errand or a hunt's route to a door a unit stands by fails at once rather than walking in and being stepped aside again.</summary>
/// <tags>planner, hazard, pathing</tags>
void drop_hazard_goals(std::vector<tile_pos>& goals, const std::vector<hazard_zone>& zones);

/// <summary>Whether a walk stepped aside from refuses its goals a while (navigator::refuse_goals): its steps still ahead go through a zone
/// and were planned that way (no way round). A path planned clear of the zones (planned_round) is planned again round a unit that comes
/// near, so a unit merely closing refuses nothing. A bot at self inside a zone walks out by the first steps: those count for nothing.</summary>
/// <tags>planner, hazard, pathing</tags>
bool refuses_after_step_aside(const std::vector<hazard_zone>& zones, tile_pos self, const std::vector<tile_pos>& ahead, bool planned_round);

/// <summary>The radius a bot reads a zone as (HH-0688 slip, d-182): the radius, or after a slip short by mild tiles for a bright bot
/// (hazard.reach_slip_mild, HH-0754), down to floor for a new player (wits::grow from mild to radius - floor), and never below floor (the
/// result is clamped to it). The caller's floor is the unit's attack range + 1, so a slip costs a chase, never a stand inside
/// its reach. No slip when the radius is at the floor already. Draws only when the chance is above 0, so intelligence 1 draws nothing.</summary>
/// <tags>planner, hazard, intelligence, mistakes</tags>
int judged_radius(int radius, int floor, const wits& mind, std::mt19937& random, double mild);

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
