// bot_tasks_hunt.h: the hunt (HH-0655 B2): melee on level-appropriate monsters at a hunting spot, the loot of its own kills and free gold.

#pragma once

#include "bot_explore.h"
#include "bot_intelligence.h"
#include "bot_magic.h"
#include "bot_pack.h"
#include "bot_pit.h"
#include "bot_planner.h"
#include "bot_spots.h"
#include "bot_tasks.h"
#include "bot_threat.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>Whether a hunting bot puts its weapon away now (hunt_settings): sheathing is on, the bot is one that sheathes (sociability at
/// least 1 - sheathe_share), it has been idle (no fight, no hit) for sheathe_idle_ms x (1 + caution), nothing attacks it or closes in,
/// and it stands outside every danger zone.</summary>
/// <tags>hunt, combat mode, party, trade</tags>
bool sheathe_now(const hunt_settings& settings, double sociability, double caution, std::optional<bot_time> idle_since_ms, bot_time now,
	const threat_count& threat, bool in_danger_zone);

/// <summary>The critical strike a weapon makes (HH-0771): its attack type and the skill the server wants at 100 for it
/// (combat_manager.cpp check_attack_type; the client's combat_system.cpp get_attack_type sends the same). attack_type 0 is none: a bow,
/// which a bot never shoots.</summary>
/// <tags>hunt, critical, weapon</tags>
struct critical_arm
{
	int attack_type = 0;
	int skill = -1;
};

/// <summary>critical_arm for a weapon class (items.weapon_class; 0 bare hands) and its item id (the StormBringer, 845, has its own type).</summary>
/// <tags>hunt, critical, weapon</tags>
critical_arm critical_arm_of(int weapon_class, int item_id);

/// <summary>critical_arm for the weapon the character holds (equipped_weapon), else for bare hands.</summary>
/// <tags>hunt, critical, weapon</tags>
critical_arm critical_arm_of(const game_data& data, const bot_character& character);

/// <summary>A fight as the critical rule reads it (HH-0771).</summary>
/// <tags>hunt, critical</tags>
struct critical_fight
{
	double expected_kill_s = 0.0;   // the pick's score_target seconds to kill (0 for a monster that is no prey)
	double risk = 0.0;              // the pick's score_target risk: the share of its HP the fight was expected to cost
	double hp_mid = 0.0;            // the monster's average HP (npc_configs)
	double swings_left = 0.0;       // its HP left (the average less the damage seen) over the bot's expected damage a swing
	bool boss = false;              // a monster that is no prey with HP (a boss): fought only when it hits the bot
	bool emergency = false;         // defending, cornered or boxed in below hunt.critical_emergency_hp_share of its HP
};

/// <summary>Whether a swing should be a critical, and why (for the log).</summary>
/// <tags>hunt, critical</tags>
struct critical_verdict
{
	bool use = false;
	bool judged = false;            // the gates (on, a critical for the weapon, skill 100, a charge) passed: the target was judged
	std::string_view why;
};

/// <summary>The critical rule (HH-0771, hunt.critical_*). Gates first: critical_strikes on, a critical for the weapon, its skill at 100 or
/// more, a charge left. Then never at a target its HP left falls to in critical_easy_swings; an emergency spends one, the reserve
/// included; else none while the charges are at critical_reserve or below; then a boss, a monster of critical_hp or more, a pick
/// expected to take critical_kill_seconds or more, or one expected to cost critical_risk of its HP or more gets one; anything else is easy
/// prey. Each trigger at 0 is off.</summary>
/// <tags>hunt, critical</tags>
critical_verdict judge_critical(const hunt_settings& rules, const critical_arm& arm, const bot_character& character, int charges,
	const critical_fight& fight);

/// <summary>judge_critical with the character's own count (super_attack_left).</summary>
/// <tags>hunt, critical</tags>
critical_verdict judge_critical(const hunt_settings& rules, const critical_arm& arm, const bot_character& character, const critical_fight& fight);

/// <summary>The charges as the hunt counts them (HH-0771): the server's count less the criticals sent since that count last changed, so a
/// SuperAttackLeft answer that comes late cannot let a swing dip into the reserve. Any change of the server's count is its answer: the
/// sent ones are forgotten and the count is taken whole.</summary>
/// <tags>hunt, critical</tags>
/// <remarks>A refill landing between a critical and its answer is taken as the answer, so for that one swing the count may read one high.</remarks>
struct critical_ledger
{
	int seen = -1;                  // the server's count last read
	int unanswered = 0;             // criticals sent since it changed

	/// <summary>The charges left now, given the server's count.</summary>
	int charges(int server_count);
	/// <summary>A critical went out.</summary>
	void sent() { ++unanswered; }
};

/// <summary>One target's critical slip (d-182), rolled once at its first judged decision.</summary>
/// <tags>hunt, critical, intelligence</tags>
struct critical_slip
{
	bool rolled = false;
	bool forget = false;            // a hard target: it forgets its criticals at this one
	int waste = 0;                  // easy prey: this many criticals spent on it (never into the reserve)
};

/// <summary>The verdict after the bot's intelligence (the one mistake curve, d-182): at its first judged decision on a target a slip either
/// forgets the criticals a hard target should get, or wastes wits::count of its spare charges (above the reserve; none when it has none)
/// on easy prey. The gates are never slipped, and intelligence 1 draws nothing. The slip is noted on the brain log (wits::note).</summary>
/// <tags>hunt, critical, intelligence</tags>
bool critical_after_slip(const critical_verdict& verdict, int spare, critical_slip& slip, const wits& wit, std::mt19937& random,
	std::string_view account);

/// <summary>The prey monsters in view as the pack rules read them (HH-0686): attacking, closing, and the HP each has left (HH-0697);
/// the escape's break-out reads it too.</summary>
/// <tags>hunt, pack, threat</tags>
std::vector<pack_npc> pack_in_view(const task_context& context, bot_time now);
/// <summary>pack_in_view into out (cleared first, its capacity kept).</summary>
void fill_pack(const task_context& context, bot_time now, std::vector<pack_npc>& out);

/// <summary>A monster's name for the logs: its npc_configs name, else its config id.</summary>
std::string npc_name(const game_data& data, int config_id);

/// <summary>Every NPC in view but target_id as an area cast weighs it (HH-0748 step 3): its tile, whether a player fights it (a veto), whether
/// it is prey (pack holds it; else a veto), and its HP left and best hit from the pack.</summary>
/// <tags>magic, area, veto</tags>
std::vector<area_neighbour> area_neighbours(const task_context& context, const std::vector<pack_npc>& pack, int target_id, bot_time now);

/// <summary>The tiles an area cast must keep clear (d-159): every player, every monster another player fights and every non-prey one.</summary>
std::vector<tile_pos> area_veto_tiles(const navigator& nav, const std::vector<area_neighbour>& monsters);

/// <summary>Hunts at one spot for a while: travels there, roams it, fights the best monster in view with the plain swing, picks up what
/// its own kills drop and free gold it walks past, and goes on until its time is up.</summary>
/// <tags>bot task, hunt, combat, loot</tags>
/// <remarks>
/// - Targets: the NPCs in view scored by bot_planner score_target (prey, not too risky, within max_target_range), never one in a danger
///   zone (but a hitter next to it is judged as any other: danger_zone_refuses, HH-0712)
///   or of a danger zone's kind (the arefarm stone golems) and never one a player has (player_engaged, d-159): whoever strikes
///   first keeps a monster. Before its first swing the bot yields to any player sign; once it has struck it fights on unless a
///   player clearly struck first, and then leaves it unlooted.
/// - Fighting: combat mode on first (the server ignores a swing outside it, combat_manager.cpp swing_admitted; the flag follows the
///   server's echo); walk next to the target, swing each weapon swing time plus 40-250 ms; re-approach when it moves. Given up: no
///   damage entry in max_dry_swings swings (dry_cast_limit casts by spell), max_zero_damage_hits landed hits in a row that carried 0 damage (an absorbing monster;
///   that kind then scores lower, damage_record_factor), or too_fast_give_up timing refusals in a row (no new target for
///   too_fast_rest_ms). A monster hitting the bot may be taken again only after a give-up of place or HP (attacker_overrides).
///   Unarmed, it equips the best usable weapon in the bag (check_weapon), else hunts bare-handed and says so once.
/// - Danger: on low HP against the target's best hit plus every other monster next to it (should_retreat), in the approach or the
///   fight, it walks away; it takes no new target until its HP is back, and a scan held back only by HP counts as resting, not as a
///   want of prey. Hit while roaming or pausing (a hit mid-walk is kept for the walk's end), it fights back when it can beat the
///   attacker (scored attacker_bonus higher), else walks on; when the spot has no tile far enough away it walks off the spot
///   (walk_away_tiles).
/// - A kill is the bot's when its own target dies within kill_credit_ms of its last swing; only then are the drops it saw come from
///   that monster its to take (own_drop), each judged by judge_item, picked up one at a time from the top of the tile's stack within
///   loot_window_ms.
/// - Free gold (HH-0768): roaming or pausing, and after its own loot, it takes gold on top of a tile in view that pick_free_gold finds
///   free (no active player near it, or lain past the grace time) within free_gold_detour_tiles; one it cannot reach is not tried
///   again for loot.free_gold_retry_seconds. Every loot walk keeps out of danger zones and hazards. Gold under another item is not taken.
/// - A fight that runs far past its expected time (fight_overrun, counting every pick of that monster) is left, and that monster is
///   not taken again for unkillable_ignore_ms even when it hits the bot; the bot walks away from it.
/// - Deaths: while dead it waits; after the restart it forgets its kills and loot (as on any map change) and travels back to the
///   spot. A stop request (or the end of its time) takes no new target and ends it at once when walking (the walk is cancelled),
///   travelling, pausing or approaching;
///   a fight or a loot run gets stop_grace_ms to finish, then is left. It turns combat mode off and finishes.
/// - Defence (defend()): the logout task's answer to a hit (HH-0664). A short hunt round the bot that takes only a monster hitting
///   it, next to it or from range (HH-0703), when it can beat it, and else walks away from it (or runs: Hitters below); it ends once the
///   attacker is dead or left behind.
/// - Magic (HH-0668): a caster in casting mode (bot_brain::casting) scores prey by its best attack spell (choose_attack_spell: the
///   damage a cast after the cast and hit chances, the cast cycle as its swing time, spell_target_factor for its mana), closes to a
///   distance drawn from cast_distance_min..max inside the server's cast range (in_cast_reach), frees its hands
///   (spell_caster::free_hands) and casts (precast, frames, release). Its defence shield goes up when hitters threaten a
///   long enough fight (shield_to_cast, HH-0748); an area spell only when area_clear. A release counts as a swing for the kill credit and the courtesy rules; a
///   kill with any cast in it teaches the hits taken only. By spell the dry give-up is dry_cast_limit casts (the fizzles and resists
///   its chances expect), not max_dry_swings. kite_after_interrupts casts cut off in a row with the target next to it: it steps
///   kite_tiles back (up to kite_slack_tiles more). While a cast holds (precast out or open) it never moves. A pause heals by
///   spell (heal_to_cast) when its hands are free. Out of casting mode, or with a weapon in hand, it fights as above.
/// - A caster's hands (HH-0687) are the brain's (bot_brain::update_loadout): its wand or empty hands, a melee weapon only in a fight
///   out of mana. Out of mana with no mana potion it takes no new prey between fights but waits for its MP (waits_for_mana), up to
///   magic.mana_wait_max_seconds; anything hitting it is still answered.
/// - Logs: target choices, swings and steps on debug; kills, loot, courtesy and give-ups on the brain log at info.
/// - Travel (HH-0669): a spot on a random-spawn map is one cell of it; the kinds of its mix that would kill the bot fast are never
///   taken. Its time at the spot (from arrival to its end, a death, a door away or the task dropped, abandon) is a visit the brain learns
///   from (note_spot_visit); a door back onto the spot's map opens a new one.
///   It wraps up when its level leaves the map's band (level_band_margin before the upper limit), when a deep map drains its supplies
///   (bot_spots drained, checked every drain_check_seconds), and when no tile of the spot can be walked to from where it arrived (that
///   visit counts unreachable_seconds with no exp). A leaving bot on a deep map reads a recall scroll before it ends
///   (deep_recall_on_leave), so its walk to a building starts in town.
/// - Exit discipline (HH-0791, bots.json risk): at its spot it keeps an exit plan (plan_exit: a recall scroll, the nearest door within
///   risk.exit_door_max_tiles, or a walk), its door looked for again every risk.exit_refresh_ms. Every tick of a visit, in any phase, the
///   threat memory's lethal marks seen lately (risk.exit_sight_ms, fading after) are weighed (exit_check): one seen now that would reach
///   it within the exit's time plus risk.contact_margin_seconds ("contact coming"), or HP under risk.exit_hp_reserve x the damage the run
///   out would take ("exit unsafe"), is a risk leave. The visit closes as fled, and for a recall or a door the hunt goes to its end at
///   once by the planned way: the door when it is the quicker (a run of at most risk.exit_door_seconds), else the scroll while the lock
///   is down whatever its depth; each is the other's fallback (the escape's door run is the fallback for an escape that came anyway). A
///   contact-coming leave cools the map off (risk.exit_cool_off_seconds, bot_brain::note_exit_cool_off): no spot on it is chosen again
///   before then. Deterministic: no draw.
/// - Packs (HH-0686, bot_pack.h, bots.json pack): it counts the attackers next to it and the monsters closing in. A scan values a
///   target by edge_factor of its neighbours (the edge of a group first) and passes over one whose pull would bring a pack it breaks
///   off from (pulls_pack, idle neighbours at idle_neighbour_weight) while another target would not (pack_values: in a dense spawn the
///   edge is taken), never one already hitting it. In a fight with more attackers next to it than its caution lets stand
///   (should_back_off) it steps back to a wall or corridor tile (back_off_tile, out of the danger zones), then holds there hold_ms for
///   the target to come (phase back_off; a monster hitting it ends the hold and the scan answers it); back_off_cooldown_ms between
///   back-offs. When a pack aggroes (should_disengage) in the approach, the fight or the hold, it leaves the target (give_up::pack),
///   walks disengage_tiles away from the pack to a tile disengage_clear_tiles from the monsters outside it (any tile away when none is),
///   and for disengage_cooldown_ms takes no new target but what hits it, nor breaks off again; disengage_leave_count break-offs in
///   disengage_window_seconds end the hunt once the walk away is done (a fled visit). An episode (one slip roll) ends after
///   closing_memory_ms quiet. A defence keeps none of these. Slips (HH-0688), each rolled once a decision and as big as the bot's
///   mistake size (wits): a late back-off (half the cooldown for a bright bot, up to twice it for a new player), closing monsters not
///   counted (missed_closers, rolled when the pack first reaches the limit), a target slip that takes a worse target by its value without
///   the pack's discount (wits::worse_pick), which may pull from inside a pack, and a slow look round after a kill (m_dawdle_ms).
/// - Box-ins (HH-0697, bots.json pack box_in_*): with few sides free round it (navigator::free_sides) and a ring closing (box_in_risk)
///   it leaves its target and walks out (check_box_in), in a defence too, never while it holds at a back-off tile; once a ring has
///   closed, through any side that opens. A flight's walk is never cancelled by the wrap-up. Boxed in (no side free) the scan takes only
///   the attacker next to it with the least HP left, however hurt the bot is (break_out_scores); the fight neither retreats, breaks off
///   nor stops for the wrap-up's grace. Either makes the visit a bad end; with no visit open the last spot on the map pays
///   (bot_brain::note_box_in).
/// - Hostile units (HH-0695, bots.json hazard): a war unit or guard that would attack it on sight (hostile_unit) is a zone it keeps out
///   of. No roam, walk-away or back-off tile inside one, no target in one or next to it, no approach tile inside one; in one, or with one
///   closing on it, it leaves what it does and walks out (check_hazard), in a defence too. A flight counts as a pack break-off towards
///   leaving the spot (a fled visit).
/// - Detours and lost prey (HH-0700, bots.json hunt): farther than detour_from_spot_tiles from the spot, prey worth less than
///   detour_value_floor of the spot's prey at the same distance is passed over (worth_detour); on the spot's map only, and
///   only its walk there is no want of prey. Prey skipped near a lost place is no want of prey either (prey_waits). No
///   prey within view_edge_tiles of the edge of the server's view, and none within lost_place_tiles of where a target went out of sight
///   before a swing for lost_place_cooldown_ms (near_lost_place). Each exempts what attacks the bot, a defence and a box-in. A slip (d-182) chases a
///   worthless detour now and then, rolled once a monster; intelligence 1 draws nothing. lost_loop_count targets lost with no swing
///   within lost_loop_window_ms raise a question (loss_loop).
/// - Chasers (HH-0701, bots.json hunt): a walk away from what hits it (on_hit_idle, a retreat, a break-off, a walk out of a ring) takes a
///   spot tile only within flee_walk_max_tiles of the bot, else a tile round it (walk_away). Wrapping up (a leave, a stop, the end) it
///   still scans for what hits it, a monster next to it or hitting it from range (wrap_up_hitter), mid-walk, in a pause and once more
///   before the hunt ends (chaser_holds_ending), and fights it when it can beat it (the scan's own prey checks); such a
///   target is neither dropped for the wrap-up nor for the stop's grace while it keeps hitting. A slip (d-182) answers chaser_late_ms
///   late, rolled once a wrap-up; intelligence 1 draws nothing. The item uses go by a fight while anything attacks it
///   (items_as_fighting, bot_brain::update_survival).
/// - Hitters (HH-0703, bots.json hunt): a defence, a wrap-up and a hit answered on the way to the spot scan only what hits it, next to
///   it or from range (scans_hitters_only; a monster's spell marks its caster, world_view::on_npc_cast). On the way (update_travel), a
///   hit with a monster hitting it stops the route: the scan answers it, or it walks away off the route's map too, then the route starts
///   again (resume_travel); an HP fall with no hitter in view within travel_hit_grace_ms walks on. An escape asked on the way, once it
///   runs, books the spot as a fled visit of travel.unreachable_seconds (bot_brain::escape_task), so the next choice does not send it
///   the same way again. A walk away from a hit ends hitter_walk_tiles off (defend_retreat_tiles, past the hitter's target search
///   range). A hitter the scan judged and would not take (too risky, a kind too strong here, out of reach), and in a defence or on the
///   way any while it cannot fight (too hurt, out of mana, a give-up: counts_as_unbeatable), counts in the brain's episode across
///   defences (unbeatable_hit_window_ms); at unbeatable_hits_before_escape hits it asks the brain for an escape
///   (unbeatable_hitter_escape), which runs unless an escape just ran (may_escape_again: the walk goes on and the next hit asks again).
///   The scan's rejection is a debug line. A slip (d-182) runs late: one more hit for a bright bot, up to unbeatable_slip_max_hits for a
///   new player, rolled once an episode; intelligence 1 draws nothing.
/// - Pits (HH-0748 step 5, d-195, bot_pit.h, bots.json magic pit_*): a mage fighting by spell whose target stands in a group of prey
///   (pit_refusal_of: HP, health potions, poison, MP, spell strength and the group's threat, step 6, d-197) turns to phase pit: a defence shield if the group can hit, tags with its cheapest spot spell, walks
///   back whenever a member is inside the gap (pit_gap), precasts its area spell at the tile covering the most, holds and re-aims it and
///   releases on area_min_targets, a close monster or the hold's end, then walks back again. Its kills are its own (m_kills) within
///   kill_credit_ms of a release; it loots them when the pit ends. The pack's back-off and break-off do not run meanwhile; the retreat,
///   box-in, hazard rules and the time cap do. Logs "pit: starts", "pit: tagged N", "pit: cast hit N" (the square's count at the release),
///   "pit: killed", "pit: ends".
/// </remarks>
class hunt_task : public bot_task
{
public:
	/// <summary>A hunt at spot for duration_ms; depth is the spot's doors from the bot's town (the drain limits).</summary>
	/// gate_dropped: the spot was chosen with the prey gate off (rank_spots' last resort), so this visit hunts without it too: a weak bot
	/// the gate shut out of every spot would otherwise refuse all prey on arrival, leave, and pick the same spot again (HH-0729).
	hunt_task(task_context& context, hunting_spot spot, bot_time duration_ms, int depth = 0, bool gate_dropped = false);

	/// <summary>Sets the prey gate on the fighter a scan judges prey with, unless the visit's spot was chosen with the gate dropped
	/// (spot_rank::gate_dropped).</summary>
	static void set_prey_gate(fighter& me, const travel_settings& settings, bool gate_dropped);

	/// <summary>A defence where the bot stands: fights back at what hits it when it can beat it, else walks away (see remarks), never to
	/// a tile walk_bounds refuses (an escape's later flight legs, HH-0712). Cornered (an escape with no flight leg, HH-0712 part 2), it
	/// fights what hits it whatever the odds (cornered_takes) and never retreats from it.</summary>
	static std::unique_ptr<hunt_task> defend(task_context& context, const leg_bounds& walk_bounds = {}, bool cornered = false);

	std::string_view name() const override { return m_defend ? "defend" : "hunt"; }
	std::string_view phase_name() const override;
	task_result update(task_context& context, bot_time now) override;
	bool busy_fighting() const override
	{
		return m_phase == phase::approach || m_phase == phase::fight || m_phase == phase::back_off || m_phase == phase::loot || m_phase == phase::pit;
	}
	/// <summary>Books the open visit (HH-0669) when an escape, a fault or the session's end dropped the hunt: not a good one, and a bad
	/// end when it fled a losing fight.</summary>
	void abandon(task_context& context, bot_time now, bool losing_fight) override;

	/// <summary>Whether a monster next to the bot swung at its tile in the last memory_ms (escape.attacker_memory_ms).</summary>
	static bool attacks_me(const seen_entity& npc, tile_pos self, bot_time now, bot_time memory_ms);

	static constexpr int swing_jitter_min_ms = 40;   // a player's click never lands on the exact frame (HH-0655 plan section 3); the
	static constexpr int swing_jitter_max_ms = 250;  // escape's break-out swings so too (HH-0697)
	static constexpr int max_dry_swings = 12;        // swings with no new damage entry before the target is left (the break-out's too)

private:
	enum class phase : std::uint8_t
	{
		starting,
		travel,     // to the spot's map
		roam,       // walking to a tile of the spot, looking for prey
		pause,      // standing a moment, looking for prey
		approach,   // walking next to the target
		fight,
		back_off,   // stepping back from a crowd to a wall or corridor, then holding there for the target (HH-0686)
		pit,        // a mage's pit (HH-0748 step 5, bot_pit.h): tag a group, walk back, hold an area cast and release it on the lot
		loot,
		ending,     // turning combat mode off before finishing
	};

	static constexpr int max_target_range = 15;
	static constexpr int too_fast_give_up = 3;   // swing refusals in a row before the target is left (the server cuts off past 10)
	static constexpr int retreat_distance = 6;
	static constexpr double attacker_bonus = 3.0;              // a monster hitting the bot scores this much more
	static constexpr bot_time kill_credit_ms = 3000;
	static constexpr bot_time scan_interval_ms = 500;
	static constexpr bot_time approach_timeout_ms = 20000;
	static constexpr bot_time no_prey_timeout_ms = 120000;
	static constexpr bot_time hurt_pause_limit_ms = 20000;   // too hurt to take prey this long: the hunt ends so the brain can rest it (HH-0666)
	static constexpr bot_time ending_timeout_ms = 6000;
	static constexpr bot_time stop_grace_ms = 15000;          // a fight or loot run in hand when the stop comes may finish this long
	static constexpr bot_time unkillable_ignore_ms = 600000;  // a monster left on fight_overrun is not taken again for this long
	static constexpr int defend_radius = 8;                   // a defence roams this far round where it began
	static constexpr bot_time defend_duration_ms = 60000;
	static constexpr bot_time weapon_check_ms = 10000;

	void begin(task_context& context, bot_time now);
	task_result update_travel(task_context& context, bot_time now);
	void update_roam(task_context& context, bot_time now);
	void update_pause(task_context& context, bot_time now);
	void update_approach(task_context& context, bot_time now);
	void update_fight(task_context& context, bot_time now);
	void update_back_off(task_context& context, bot_time now);
	void update_loot(task_context& context, bot_time now);
	task_result update_ending(task_context& context, bot_time now);

	/// <summary>Walks to a random standable tile of the spot out of every danger zone, at least min_from tiles from away_from when given
	/// and at least clear_tiles from every tile of shun (a break-off keeps clear of other monsters, HH-0686); pauses instead when none is
	/// found.</summary>
	void roam(task_context& context, bot_time now, std::optional<tile_pos> away_from = std::nullopt, int min_from = 0,
		const std::vector<tile_pos>& shun = {}, int clear_tiles = 0);
	/// <summary>Every few seconds of a visit: marks the bot arrived once it is within the leash (HH-0740), and on the hunt's first arrival
	/// looks at the present (look_at_present).</summary>
	void note_arrival(task_context& context, bot_time now);
	/// <summary>HH-0792: what it sees about the spot against what it expected when the hunt began (surprises_of), as one thought that
	/// reasons from one to the other (describe_present, debug when as expected); a crowd that costs the spot more than
	/// explore.replan_value_share (crowd_replans) leaves it to choose again. Once a hunt: the next choice already expects that crowd.</summary>
	void look_at_present(task_context& context, bot_time now);
	/// <summary>Walks to a standable tile at or near the spot's centre (HH-0740); false when none could start.</summary>
	bool walk_to_centre(task_context& context);
	/// <summary>HH-0773: about once a second, gives the navigator the areas of the map it stands on that every walk rounds
	/// (route_danger_zones): its refused kinds' spawn areas (bot_brain::refuses_rested), its deaths by kinds that killed it, and where each
	/// lethal mark of the threat memory is predicted to be (HH-0788: threat_memory::predicted_lethal, kept risk.sight_memory_seconds).</summary>
	void refresh_route_dangers(task_context& context, bot_time now);
	/// <summary>Walks to a standable tile min_from..reach steps from away_from, out of every danger zone, clear_tiles from shun and none
	/// that bounds refuses (a few tries); false when none could start. Only the walk away from hits passes bounds (m_walk_bounds,
	/// HH-0712): the walk out of a hostile unit's zone and a kite stay unbounded, as standing under a guard's fire is worse. With keep_out
	/// (HH-0739) no tile in that map's no-attack areas.</summary>
	bool walk_away(task_context& context, tile_pos away_from, int min_from, int reach, travel_pace pace, const std::vector<tile_pos>& shun = {},
		int clear_tiles = 0, const leg_bounds& bounds = {}, const map_info* keep_out = nullptr);
	/// <summary>Breaks off the fight on low HP (should_retreat) and walks away from the target.</summary>
	void retreat(task_context& context, bot_time now, tile_pos from_target);
	/// <summary>Forgets kills, loot and ignored monsters: after a death or on another map they name other things.</summary>
	void forget_area(task_context& context);
	/// <summary>Keeps out of the hostile units' zones (HH-0695, navigator::hazards): in one, or one closing on it (pressing_hazard), it
	/// leaves its target and walks to flee_slack_tiles past the zone, clear of every zone; nothing else runs until that walk ends. True
	/// while it walks out (or has just started to). A walk that could not start is tried again escape.leg_retry_ms later. Outside a defence
	/// each flight counts as a break-off towards pack.disengage_leave_count.</summary>
	bool check_hazard(task_context& context, bot_time now);
	/// <summary>A break-off or hazard flight counted: disengage_leave_count of them within disengage_window_seconds and it leaves the spot
	/// once the walk away is done (m_leave_after_flight, a fled visit).</summary>
	void note_flight(const task_context& context, bot_time now);
	/// <summary>The walk just started is a flight that counts (note_flight) once it ends, and only if it took a step (HH-0697 review).</summary>
	void count_flight_if_walked(const navigator& nav);
	/// <summary>Every tick: a counted flight whose walk ended is noted when it took a step; one replaced by another task is not.</summary>
	void settle_flight(const task_context& context, bot_time now);
	/// <summary>The bot's HP is below its caution share: it does not take a new target until it has some back.</summary>
	bool too_hurt(const task_context& context) const;
	/// <summary>should_retreat against the target's best hit plus the rest of the threat round the bot (threat_round: every other monster
	/// next to it and any NPC hitting it from range).</summary>
	bool should_retreat_now(const task_context& context, const seen_entity& target, bot_time now) const;
	/// <summary>Whether a monster hits the bot: it swung at it from next to it (attacks_me) or hit it from any range, within
	/// escape.attacker_memory_ms.</summary>
	bool hits_me(const task_context& context, const seen_entity& npc, bot_time now) const;
	/// <summary>Wrapping up (HH-0701): the first time something attacks it, thinks it and rolls once whether a slip turns on it late
	/// (hunt.chaser_late_ms); the scans then answer only what hits it (chaser_answer_due).</summary>
	void notice_chaser(task_context& context, bot_time now);
	/// <summary>Wrapping up: notice_chaser, then, once its answer is due, a scan (on a scan-due tick, or at once with force) for what hits
	/// it. True when it took a target.</summary>
	bool answer_chaser(task_context& context, bot_time now, bool force);
	/// <summary>Before a wrap-up ends the hunt (roam's walk over, or a pause): true while it answers a chaser (a forced scan took one) or
	/// waits out a slip's late turn.</summary>
	bool chaser_holds_ending(task_context& context, bot_time now);
	/// <summary>Keeps a hit taken since the last idle check (roam or pause), walking or not; the check moves on.</summary>
	void note_hit(const task_context& context);
	/// <summary>note_hit, then whether a hit is pending; the mark is cleared.</summary>
	bool take_hit(const task_context& context);
	/// <summary>Unarmed: equips the best usable weapon in the bag, else logs "no usable weapon" once a session (every
	/// weapon_check_ms). Then puts on a piece it carries that beats what it wears (gear_upgrade_slot, HH-0734). A caster takes no weapon
	/// and no shield: its hands are the brain's (HH-0687).</summary>
	void check_weapon(task_context& context, bot_time now);
	/// <summary>A caster out of mana (bot_brain::out_of_mana) with magic.wait_for_mana and nothing hitting it: no new prey while it waits
	/// for its MP, at most magic.mana_wait_max_seconds a wait, then it hunts with its weapon until the MP is back. Logged at each start and
	/// at the limit.</summary>
	bool waits_for_mana(task_context& context, bot_time now);
	/// <summary>The time spent fighting the current target since each first swing, its earlier picks included (fight_overrun).</summary>
	bot_time fought_ms(bot_time now) const;
	/// <summary>Hit while not fighting: fights back when it can (scan favours its attacker), else walks on, away from it, to
	/// hitter_walk_tiles (hunt.defend_retreat_tiles, past the hitter's search range); a hitter the scan would not take, or any while it
	/// cannot fight, is answer_unbeatable's (HH-0703).</summary>
	void on_hit_idle(task_context& context, bot_time now);
	/// <summary>The monster hitting the bot (hits_me): the last scan's rejected hitter while it still does, else the latest; nullptr for
	/// none.</summary>
	const seen_entity* hitter_in_view(const task_context& context, bot_time now) const;
	/// <summary>A hit by a monster it will not fight (HH-0703): counted in the brain's episode (note_unbeatable_hit, its slip rolled at the
	/// first hit); once unbeatable_escape_due, asks the brain for an escape (bot_brain::ask_escape), else thinks once an episode that it
	/// walks away. why is the scan's reason.</summary>
	void answer_unbeatable(task_context& context, const seen_entity& hitter, std::string_view why, int walk_tiles, bot_time now);
	/// <summary>A hit on the way answered (m_travel_answer): the route to the spot's map starts again from where the bot is, or on that map
	/// the hunt goes on.</summary>
	void resume_travel(task_context& context, bot_time now);
	/// <summary>Between fights (roam, pause): puts the weapon away once sheathe_now says so, so players and bots can party or trade.</summary>
	void maybe_sheathe(task_context& context, bot_time now);
	/// <summary>Stands for a moment (1-5 s, now and then up to 15, scaled by the pause trait), scanning for prey.</summary>
	void pause(task_context& context, bot_time now);
	/// <summary>Picks the best prey in view and starts the approach; false when there is none.</summary>
	bool scan(task_context& context, bot_time now);
	/// <summary>What the bot saw of a monster, for player_engaged.</summary>
	engagement engagement_of(const task_context& context, const seen_entity& npc) const;
	/// <summary>Leaves the target for ignore_ms (it is not scanned again until then, nor when it hits the bot unless
	/// attacker_overrides(kind)) and goes back to looking.</summary>
	void drop_target(task_context& context, bot_time now, bot_time ignore_ms, give_up::type kind, std::string_view why);
	/// <summary>The target went out of sight (HH-0700): lost before any swing, where it was last seen becomes a lost place and the loss
	/// counts towards the loop question; then drop_target.</summary>
	void lose_target(task_context& context, bot_time now);
	/// <summary>Whether a slip (d-182) chases prey not worth the detour (worth_detour): rolled once a monster (its id and life), so a
	/// scan every 500 ms does not make a dim bot chase each one; intelligence 1 draws nothing and never does.</summary>
	bool detour_slip(task_context& context, const wits& wit, const seen_entity& npc, double value, double spot_value);
	void on_target_died(task_context& context, const seen_death& death, bot_time now);
	/// <summary>The target's death, when one came after it was picked (an older death of its id was another monster's).</summary>
	const seen_death* target_death(const world_view& view) const;
	/// <summary>The nearest tile of an own kill whose top item is an own drop worth keeping; logs and skips those it leaves. With none,
	/// free gold (free_gold_tile).</summary>
	std::optional<tile_pos> next_loot_tile(task_context& context, bot_time now);
	/// <summary>The tile of the nearest free gold in view (HH-0768, pick_free_gold): gold on top of a tile it has not left or failed to
	/// reach lately, nobody standing on it, out of danger zones and hazards and within its walk bounds, that judge_item keeps (bag room
	/// and weight); nullopt when none, and always in a defence, a hit answered on the way, a wrap-up, a social hold or too hurt.</summary>
	std::optional<tile_pos> free_gold_tile(task_context& context, bot_time now);
	/// <summary>Between fights (roam, pause): starts a loot run to free gold when free_gold_tile finds some, never mid-flight. A roam walk
	/// is cancelled for it.</summary>
	bool go_for_free_gold(task_context& context, bot_time now);
	/// <summary>A loot tile it could not reach or empty: skipped for this loot run; free gold there is not tried again for
	/// loot.free_gold_retry_seconds (remember_failed_gold), any other top item for loot.left_memory_seconds.</summary>
	void give_up_loot_tile(task_context& context, tile_pos tile, bot_time now);
	/// <summary>Counts the items gained since the last pickup started.</summary>
	void settle_pickups(task_context& context);
	/// <summary>Whether the hunt should wrap up now: a stop request or its time is up.</summary>
	bool wrapping_up(bot_time now) const;
	/// <summary>Whether a fight or loot run in hand must be left for the stop: wrapping up for stop_grace_ms already.</summary>
	bool grace_over(bot_time now);
	/// <summary>Leaves a target on fight_overrun: it does not die for the bot (logged as a report candidate, with the fight's
	/// overrun_fight_text: HH-0755).</summary>
	void give_up_unkillable(task_context& context, bot_time now, const seen_entity& target);
	/// <summary>The fight with the target since its pick, as a give-up line reads it (overrun_fight_text: HH-0755, HH-0763).</summary>
	overrun_fight fight_summary(const task_context& context, const seen_entity& target) const;
	/// <summary>Whether the weapon a caster would take out (caster_hands' melee step; its fists when none) outpaces the target's regeneration
	/// (outpaces_regen at hunt.min_damage_over_regen, HH-0763). True for a kind the data lacks.</summary>
	bool hands_outpace(task_context& context, const seen_entity& target) const;
	/// <summary>A spell fight turns from its casts (out of MP, or casting_cut_off): to the weapon when hands_outpace, else the target is
	/// left (give_up::outpaced). weapon_ms > 0 holds the weapon that long (brain weapon_until); a target hitting the bot is fought on.</summary>
	void turn_from_casting(task_context& context, const seen_entity& target, bot_time weapon_ms, std::string_view why, bot_time now);
	/// <summary>The session's motions the server refused so far, every motion_reject reason summed (HH-0755).</summary>
	static int motions_refused(const navigator& nav);
	/// <summary>Follows the target's damage entries: its own landed hits and the zero-damage run (a weapon's wear only for a swing). False
	/// when the target was left (its hits do nothing, or no damage in dry_limit swings or casts: max_dry_swings, dry_cast_limit).</summary>
	bool follow_target_hits(task_context& context, const seen_entity& target, const engagement& seen, int dry_limit, bot_time now);
	/// <summary>The attack type of the next swing at the target (HH-0771): its weapon's critical when judge_critical, after the slip, says
	/// so, else the plain swing; the reason is kept in m_critical_why for the log.</summary>
	int next_attack_type(task_context& context, const seen_entity& target, const weapon_arm& arm, bot_time now);
	/// <summary>Whether the target is in reach to fight from here: next to it for the weapon, in_cast_reach of the drawn distance by spell.</summary>
	bool in_reach(tile_pos from, tile_pos target) const;
	/// <summary>The fight by spell (see remarks): one step a tick.</summary>
	void fight_by_spell(task_context& context, const seen_entity& target, const engagement& seen, bot_time now);
	/// <summary>Starts a cast of a spell on itself (a heal, the shield); false when none was sent.</summary>
	bool cast_on_self(task_context& context, std::optional<int> magic_id, bot_time now);
	/// <summary>What a cast came to: the release counts as a swing on the target; the outcome goes to the brain.</summary>
	void on_cast(task_context& context, cast_outcome outcome, bot_time now);
	/// <summary>Whether the cast out is an attack cast the trace follows: the fight's cast at its target, or the pit's area cast.</summary>
	bool traces_cast() const;
	/// <summary>What the release now going out is, as the trace reads it later (HH-0763 item B).</summary>
	cast_snapshot snapshot_cast(task_context& context) const;
	/// <summary>Feeds the trace's finished casts: one thought for each that had no effect, and the summary every trace_summary_casts casts.</summary>
	void feed_cast_trace(task_context& context, bot_time now);
	/// <summary>Gives a cast up when the bot must move or the target is gone.</summary>
	void abandon_cast(task_context& context);

	/// <summary>In a fight by spell, before a cast at the target (HH-0748 step 5): starts a pit when pit_refusal_of finds nothing against the group round the
	/// target (prey of kinds pit_kind_ok, not left alone, no contested or non-prey monster among them, no player within
	/// hunt.crowd_radius_tiles of its middle). True when the pit started (phase pit).</summary>
	bool try_start_pit(task_context& context, const seen_entity& target, bot_time now);
	/// <summary>One tick of the pit (bot_pit.h next_pit_step): credits the pit monsters' deaths, retreats on low HP as any fight does, keeps
	/// the members (any prey that comes at it joins), then shields at the pull, tags, walks back, precasts, holds and re-aims, releases or
	/// drops the cast, or ends. The pack's back-off and break-off do not run while it lasts (the pit bail is step 6); the box-in, hazard,
	/// retreat and escape rules do.</summary>
	void update_pit(task_context& context, bot_time now);
	/// <summary>Credits the deaths of pit monsters: one within kill_credit_ms of a pit release is its kill (m_kills for the loot, the hunt's
	/// count); the member is dropped either way.</summary>
	void settle_pit_deaths(task_context& context);
	/// <summary>The one way a pit ends: the held cast dropped, the "pit: ends" line, the state cleared; an early end (anything but cleared)
	/// holds new pits off for pit_retry_seconds. When the phase is still pit it loots the pit's kills, else pauses.</summary>
	void end_pit(task_context& context, bot_time now, std::string_view why, bool early);
	/// <summary>A tag: the cheapest spot spell at the group monster to_tag (distance tiles off); none to tag with spends the pull's tags.</summary>
	void pit_tag(task_context& context, const seen_entity* to_tag, int distance, bot_time now);
	/// <summary>A walk back to the gap plus pit_walk_slack_tiles from the nearest member at from; pit_walk_fail_max walks in a row that cannot
	/// start end the pit.</summary>
	void pit_walk_back(task_context& context, tile_pos from, bool run, const pit_view& view, bot_time now);
	/// <summary>The pit's area precast at aim, held (lead_ms is the cast's frames and longest jitter; the hold's own cap lies past the pit's).</summary>
	void pit_precast(task_context& context, int magic_id, const pit_aim& aim, bot_time lead_ms, const pit_view& view, bot_time now);
	/// <summary>The held cast follows the best aim (held_aim_move); with no aim it keeps its tile only while that is still safe (area_aim_safe
	/// against the veto tiles) and not let go, else it is dropped. With release its hold is lifted (once).</summary>
	void pit_reaim(task_context& context, const std::optional<pit_aim>& aim, bool release, int reach, const pit_view& view, bot_time now);
	/// <summary>Drops the held cast that covers nobody.</summary>
	void pit_drop_cast(task_context& context, const pit_view& view);

	/// <summary>The prey monsters in view as the pack rules read them (HH-0686), read once a tick (fill_pack into m_pack).</summary>
	const std::vector<pack_npc>& pack_of(const task_context& context, bot_time now);
	/// <summary>The threat of this tick's pack round the bot; it also samples the attackers next to it for the summary.</summary>
	threat_count threat_now(const task_context& context, const std::vector<pack_npc>& pack, bot_time now);
	/// <summary>Breaks off when a pack aggroed (should_disengage, its slip rolled once a pack episode), to a tile clear of the monsters
	/// outside it; true when it did. Never in a defence, nor again within disengage_cooldown_ms.</summary>
	bool check_disengage(task_context& context, const std::vector<pack_npc>& pack, const threat_count& threat, bot_time now);
	/// <summary>The break-off itself (check_disengage, a pit's bail): leaves the target (give_up::pack, its leave hold), takes no new target for
	/// disengage_cooldown_ms, and walks disengage_tiles away from the pack, clear of the monsters outside it; the walk counts as a flight
	/// towards leaving the spot.</summary>
	void break_off(task_context& context, const std::vector<pack_npc>& pack, const threat_count& threat, bot_time now, std::string_view why);
	/// <summary>A pit's bail (HH-0748 step 6): the "pit: bails" line, the pit ended early (pit_retry_seconds), every member held off for
	/// pack.leave_cooldown_pack_ms as a break-off's target is, then the break-off.</summary>
	void bail_pit(task_context& context, const std::vector<pack_npc>& pack, const threat_count& threat, bot_time now, std::string_view reason);
	/// <summary>Steps back from a crowd in a fight (should_back_off, its late slip rolled once a crowd episode); true when it did.</summary>
	bool check_back_off(task_context& context, const std::vector<pack_npc>& pack, const threat_count& threat, bot_time now);
	/// <summary>Whether an episode whose condition is gone has been quiet closing_memory_ms (quiet_since is stamped on the first quiet
	/// tick); true ends it, so a flickering count rolls its slip once.</summary>
	bool episode_quiet(std::optional<bot_time>& quiet_since, bool condition, const task_context& context, bot_time now) const;
	/// <summary>A ring closing round it (HH-0697, box_in_risk): leaves its target and walks disengage_tiles out through a free side (a
	/// slip waits first, rolled once an episode), in a defence too; true when it did. Boxed in (no side free) it fights on and the scan
	/// takes the attacker with the least HP left. Builds the pack only when the free sides are few.</summary>
	bool check_box_in(task_context& context, bot_time now);
	/// <summary>Boxed in (no free side) for boxed_recall_seconds, whatever stands round it: reads a recall scroll once an episode (HH-0736).
	/// True when the read went out.</summary>
	bool check_boxed_recall(task_context& context, bot_time now);
	/// <summary>Whether a box-in episode is open (a ring closing or closed round it, not yet quiet): a defence is held open meanwhile.</summary>
	bool ringed() const { return m_box_since_ms.has_value() || m_box_closed; }
	/// <summary>Whether a walk out of a closing ring is under way and holds the scan and the hit answer off (ring_walk_holds, HH-0736):
	/// not boxed in, the walk stepping (ring_walk_released), and the bot above its retreat line.</summary>
	bool walking_out_of_ring(const task_context& context, bot_time now, bool boxed) const;
	/// <summary>An episode's first box-in: the thought, and the bad end it costs the spot (the open visit, else bot_brain::note_box_in).</summary>
	void note_box_in(task_context& context, int free, const threat_count& threat);
	/// <summary>The pack summary line, every summary_seconds or when forced (the hunt's end); counts restart after it.</summary>
	void log_pack_summary(const task_context& context, bot_time now, bool force);
	/// <summary>The current fight's largest count of attackers next to it, on debug when 2 or more; the count restarts.</summary>
	void close_fight_pack(const task_context& context);

	/// <summary>The bot is at the spot: a visit starts (the exp, kills and potions now), unless no tile of the spot can be walked to from
	/// here (false): then a route takes the map's doors onto itself to the spot's part of the map (HH-0762), or, when none leads there, the
	/// hunt ends with an unreachable visit.</summary>
	bool begin_visit(task_context& context, bot_time now);
	/// <summary>How a visit ended: normal (the hunt's end, a door away), a death, fled (an escape took over), or the task dropped (a
	/// fault, the session's end). Only a normal end that found prey counts as gone well; a death or a flight is a bad end.</summary>
	enum class visit_end : std::uint8_t
	{
		normal,
		died,
		fled,
		dropped,
	};
	/// <summary>The visit ends: its measurements go to the brain; nothing when none is open.</summary>
	void close_visit(task_context& context, bot_time now, visit_end end);
	/// <summary>Each tick of a visit, in any phase but a defence's: the risk leave (check_exit); then, roaming or pausing, every
	/// drain_check_seconds the level band and the deep-map drain limits. When it should leave the hunt wraps up (m_leaving, logged).</summary>
	void check_leave(task_context& context, bot_time now);
	/// <summary>HH-0791: the exit plan (its door afresh every risk.exit_refresh_ms) weighed against the lethal marks (exit_check). A leave
	/// closes the visit as fled and, by recall or door, goes to the end at once; true when it left.</summary>
	bool check_exit(task_context& context, bot_time now);
	/// <summary>The nearest door off this map within risk.exit_door_max_tiles that leads somewhere no worse (bot_brain::refuge_door).</summary>
	std::optional<escape_door> exit_door(const task_context& context) const;
	/// <summary>The exit plan now: the door last looked for, the scroll held and the recall lock as it stands.</summary>
	exit_plan current_exit(const task_context& context, bot_time now) const;
	/// <summary>The leave by recall scroll (reads_leaving_recall: a risk leave whatever the depth, else a deep map with
	/// deep_recall_on_leave): reads it once and waits for the teleport; true while it waits. A risk leave whose plan is a door skips it.</summary>
	bool recall_before_ending(task_context& context, bot_time now);
	/// <summary>A risk leave's run through the nearest exit door, once: first when the plan is the door (the quicker), else the fallback
	/// of a recall not read (none held, the lock too long). True while the run goes on: until another map, the walk ends, or
	/// risk.exit_door_seconds.</summary>
	bool door_before_ending(task_context& context, bot_time now);

	/// <summary>A monster left alone: until when, and whether one hitting the bot may be fought before then.</summary>
	struct ignore_entry
	{
		bot_time until_ms = 0;
		bool attacker_overrides = false;
		bot_time cooldown_until_ms = 0;   // until then a monster that hits it does not override the entry while another stands next to it (HH-0736)
		bool overrun_noted = false;       // left on fight_overrun: reported and thought about once while the entry lasts (HH-0736)
		std::uint32_t life = 0;   // seen_entity.life: a reused id (another monster) is not left alone
	};
	/// <summary>Time spent fighting a monster on earlier picks, for the life of its id it was.</summary>
	struct fought_time
	{
		std::uint32_t life = 0;
		bot_time ms = 0;
	};

	bool m_defend = false;
	bool m_cornered = false;                            // a defence with no flight leg to take: fights what hits it whatever the odds (HH-0712)
	leg_bounds m_walk_bounds;                           // a defence's walks away keep their distance from these (HH-0712)
	std::uint16_t m_zone_hitter_noted = 0;              // the hitter in a danger zone it last thought about taking (HH-0712)
	std::optional<bot_time> m_wrap_since_ms;            // when it first saw it should wrap up
	std::optional<bot_time> m_chaser_noticed_ms;        // wrapping up, when something first attacked it (notice_chaser)
	bot_time m_chaser_late_ms = 0;                      // a slip's wait from then before it answers (0: on time)
	// Hitters (HH-0703)
	std::uint16_t m_rejected_hitter = 0;                // the last scan's hitter it would not take (0: none), and why
	std::string_view m_rejected_why;
	bool m_rejected_judged = false;                     // the rejection was of the hitter itself, not a give-up (counts_as_unbeatable)
	std::string_view m_scan_held;                       // why the last scan took nothing at all (too hurt, out of mana); empty otherwise
	bot_time m_next_hitter_log_ms = 0;
	bool m_travel_answer = false;                       // a hit on the way to the spot is answered: hitters only, then the route again
	std::optional<bot_time> m_travel_hit_since_ms;      // an HP fall on the way with no hitter in view yet: kept for hunt.travel_hit_grace_ms

	// Travel (HH-0669)
	int m_depth = 0;
	bool m_leaving = false;                             // check_leave said so: wraps up as on a stop
	bot_time m_next_drain_check_ms = 0;
	std::optional<bot_time> m_visit_since_ms;          // the open visit's start
	std::uint64_t m_visit_exp = 0;                      // total exp then
	int m_visit_kills = 0;                              // m_kill_count then
	std::uint64_t m_visit_gold = 0;                     // gold then (the balance detector, HH-0735)
	int m_visit_potions = 0;                            // health potions held then
	bool m_visit_found_prey = false;
	std::optional<std::uint64_t> m_death_exp;          // total exp when a death in the visit was first seen (before its loss)
	bool m_recall_tried = false;                        // the leaving recall is tried once
	std::optional<bot_time> m_recall_try_since_ms;      // the leaving recall's first try, which escape.recall_try_max_ms bounds
	std::optional<bot_time> m_recall_sent_ms;
	int m_recall_placements = 0;
	// Exit discipline (HH-0791)
	std::optional<escape_door> m_exit_door;             // the exit plan's door, looked for every risk.exit_refresh_ms
	bot_time m_next_exit_door_ms = 0;
	bool m_risk_leave = false;                          // check_exit's leave: the planned way first (the door when quicker, else the
	                                                    // recall at any depth), the other its fallback
	bot_time m_door_leave_since_ms = 0;                 // the exit door run's start (risk.exit_door_seconds)
	exit_plan m_exit_plan;                              // the plan it left by
	bool m_door_leave_tried = false;                    // the exit door run is started once
	std::string m_door_leave_from;                      // the map that run left from, while it runs
	std::map<std::uint16_t, fought_time> m_fought_ms;   // npc id -> time spent fighting it on earlier picks
	std::map<int, std::pair<int, int>> m_damage_record; // npc config -> (killed, left because its hits did nothing), this hunt
	bot_time m_too_fast_rest_until_ms = 0;              // no new target until then after the server refused swings as too fast
	bot_time m_next_weapon_check_ms = 0;
	std::optional<bot_time> m_mana_wait_since_ms;       // a caster out of mana waiting for its MP between fights (HH-0687)
	bool m_mana_wait_over = false;                      // that wait reached its limit: it hunts with its weapon until the MP is back
	bool m_hit_pending = false;                         // hit during a walk, answered when it ends
	int m_damage_seen = 0;                              // the target's damage_taken at the last landed hit
	int m_zero_hits = 0;                                // landed hits in a row that did no damage

	hunting_spot m_spot;
	bool m_gate_dropped = false;       // no prey gate this visit (see the constructor)
	std::vector<danger_zone> m_zones;
	std::vector<int> m_zone_configs;   // the monsters of the zones: never targeted, wherever they wander
	std::string m_route_dangers_map;       // the map refresh_route_dangers last ran on: another map refreshes at once
	bot_time m_route_dangers_ms = 0;       // when refresh_route_dangers last ran
	std::string m_map;                 // the map the kills and loot below belong to
	route_walker m_route;
	phase m_phase = phase::starting;
	bot_time m_duration_ms = 0;
	bot_time m_end_ms = 0;
	int m_seen_deaths = 0;
	bot_time m_pause_until_ms = 0;
	bot_time m_next_scan_ms = 0;
	bot_time m_dawdle_ms = 0;           // HH-0688: a slow reaction's stand after the loot before the next scan (0: none)
	bot_time m_prey_seen_ms = 0;        // the last time it had a target (or arrived)
	std::optional<bot_time> m_hurt_since_ms;   // when scan first found it too hurt for prey, this run
	std::optional<bot_time> m_idle_since_ms;   // between fights since (no target, no hit); cleared on an engage or a hit
	std::map<std::uint16_t, ignore_entry> m_ignored;   // npc id -> left alone until
	// Detours and lost prey (HH-0700)
	std::vector<lost_place> m_lost_places;             // where targets went out of sight before a swing: no prey near them for a while
	std::vector<bot_time> m_losses;                    // when targets were lost out of sight with no swing (loss_loop)
	std::map<std::uint16_t, std::pair<std::uint32_t, bool>> m_detour_slips;   // npc id -> (its life, a slip chases it): rolled once a monster
	// Leash and crowd (HH-0740)
	bool m_arrived = false;                            // within hunt.leash_tiles of the spot this visit: the leash holds from then on
	bool m_recentre = false;                           // repeated losses out of sight: the next roam goes to the spot's centre
	bot_time m_next_arrival_check_ms = 0;
	// The present (HH-0792)
	place_expectation m_expected;                      // what it expected about the spot when the hunt began
	bool m_present_looked = false;                     // the arrival's look at the present is done (once a hunt)

	// The target
	std::uint16_t m_target = 0;
	int m_target_config = -1;
	std::uint32_t m_target_life = 0;
	tile_pos m_target_tile;                       // where the target was last seen (a lost place)
	bot_time m_target_picked_ms = 0;              // a death of its id from before this is another monster's (ids are reused)
	bot_time m_target_since_ms = 0;               // the current approach's start
	std::optional<tile_pos> m_walk_target_tile;   // where the target stood when the approach walk was planned
	bot_time m_next_replan_ms = 0;
	double m_expected_kill_s = 0.0;               // score_target's seconds to kill, for fight_overrun
	double m_expected_risk = 0.0;                 // score_target's risk, for judge_critical (HH-0771)
	critical_slip m_critical_slip;                // this target's critical slip (HH-0771)
	critical_ledger m_critical_ledger;            // the charges less the criticals not yet answered (kept across targets)
	std::string_view m_critical_why;              // why the last swing was a critical
	int m_criticals = 0;                          // criticals at this target
	std::optional<bot_time> m_first_swing_ms;
	std::optional<bot_time> m_last_swing_ms;
	int m_swings = 0;                             // swings and releases at the target
	int m_casts = 0;                              // of them, releases (a kill with any is a kill by spell)
	int m_dry_swings = 0;
	int m_hits_seen = 0;
	int m_swings_at_hit = 0;                      // its swings when the target's damage entries last rose (own_landed_hit)
	int m_hits_at_pick = 0;                      // its damage entries when it was picked: more since than own swings is a player
	int m_pick_hits = 0;                          // HH-0755: the target's damage entries and damage when it was picked, never moved
	int m_pick_damage = 0;
	int m_dry_limit = 0;                          // HH-0755: the dry give-up follow_target_hits last applied
	std::array<int, static_cast<std::size_t>(cast_outcome::abandoned) + 1> m_target_casts{};   // HH-0755: its cast outcomes since the pick
	int m_refused_at_pick = 0;                    // HH-0755: motions_refused when it was picked
	std::optional<bot_time> m_extra_since_ms;     // damage beyond its own swings (a spell, an arrow): a player sign run
	std::optional<bot_time> m_extra_last_ms;
	int m_idle_hp = 0;                             // HP at the last idle check: a fall means something hits it
	int m_too_fast_at_pick = 0;                    // the navigator's too_fast run when it was picked
	bool m_noted_joiner = false;                   // the "fights on, struck first" line was logged for this target
	int m_last_hp = 0;
	int m_damage_taken = 0;
	int m_hits_taken = 0;

	// Magic (HH-0668)
	spell_caster m_caster;
	bool m_by_spell = false;          // the target is fought by spell
	std::optional<bot_time> m_shield_cast_ms;   // HH-0748: when its last defence shield was released (the notice of it is a moment behind)
	bool m_shield_pending = false;    // the cast out is a defence shield (its outcome counts toward m_shield_unconfirmed)
	int m_shield_unconfirmed = 0;     // shield casts on this target no mana fall confirmed (magic.shield_retry_max)
	bool m_cast_at_target = false;    // the cast out is aimed at the target (else a heal or shield on itself)
	std::uint64_t m_trace_owner = 0;  // this task's token with the brain's cast trace (cast_tracker::new_owner)
	bool m_cast_traced = false;      // the cast released is followed by the brain's cast trace, which its answer is owed to
	std::optional<tile_pos> m_offset_aim;   // HH-0748: the cast out is an area cast at this ground tile (id 0), the target in its square, the caster out of it
	int m_offset_reach = 1;                 // the area reach of that spell
	int m_cast_distance = 1;          // drawn per target
	int m_interrupts_in_row = 0;
	int m_cut_off_run = 0;            // the same run for casting_cut_off (HH-0763), which the kite's step back does not reset
	int m_precast_step_backs = 0;     // HH-0739: steps back for a clear precast on this target, all its casts (magic.precast_step_back_max)
	int m_no_attack_exits = 0;        // HH-0739: walks off a no-attack tile on this target; one past magic.no_attack_exit_max gives it up
	int m_spell_roll_cast = -1;       // HH-0688: the release (m_casts) the slip below was rolled for: one roll a cast, -1 none yet
	int m_weaker_casts = 0;           // releases, this one included, that go out with a weaker spell than the best (a slip's run)

	// The pit (HH-0748 step 5)
	/// <summary>A pit monster: the life of its id (a reused id is another monster), its kind, and whether a tag cast went at it.</summary>
	struct pit_member
	{
		std::uint32_t life = 0;
		int config_id = -1;
		bool tagged = false;
	};
	/// <summary>One pit's state; active only while the phase is pit (update clears a pit another rule took the phase from).</summary>
	struct pit_run
	{
		bool active = false;
		bot_time since_ms = 0;
		bot_time idle_since_ms = 0;                  // a member last came or attacked, or the last tag (next_pit_step's idle_ms)
		std::map<std::uint16_t, pit_member> members;
		int gap = 4;                                 // the gap it keeps: pit_gap for this caster, less a short-gap slip (pit_slip_gap)
		int kind_gap = 4;                            // pit_gap unslipped: which kinds may join (pit_kind_ok); a slip never ends a pit on a valid joiner
		int max_pack = 2;
		pit_cast_book cast;                          // the held area cast and the cast counts (bot_pit.h)
		pit_slips slips;                             // its intelligence slips, rolled as it started (HH-0748 step 8)
		tile_pos aim_tile;                           // where the held cast is aimed
		int aim_count = 0;                           // monsters in the square at the aim now
		bool shield_tried = false;
		bool tag_logged = false;
		int tags = 0;
		int kills = 0;
		int walks = 0;
		int walk_fails = 0;
	};
	pit_run m_pit;
	bot_time m_pit_retry_ms = 0;      // no new pit before this (pit_retry_seconds after an early end or a bail)
	std::uint16_t m_pit_refused_target = 0;   // the target whose pit refusal was last logged (once a target)

	// Packs (HH-0686)
	bot_time m_back_off_ready_ms = 0;                  // no back-off before this (back_off_cooldown_ms)
	std::optional<bot_time> m_crowded_since_ms;        // the crowd episode's start: its late slip is rolled then
	std::optional<bot_time> m_crowd_quiet_ms;          // since when the crowd is gone (the episode ends closing_memory_ms later)
	std::optional<bot_time> m_pack_quiet_ms;           // the same for the pack episode
	bot_time m_back_off_wait_ms = 0;                   // the late slip's wait from the crowd episode's start (0: on time)
	std::optional<bot_time> m_hold_until_ms;           // at the back-off tile: waits for the target until then
	std::optional<bot_time> m_packed_since_ms;         // the pack episode's start: its missed-closer slip is rolled then
	int m_missed_closers = 0;
	bool m_missed_noted = false;
	bot_time m_wary_until_ms = 0;                      // after a break-off: no new target until then
	bool m_leave_after_flight = false;                 // disengage_leave_count reached: leaves once the walk away is done
	std::vector<bot_time> m_disengages;                // break-offs in the last disengage_window_seconds
	std::array<int, 5> m_adjacent_samples{};           // seconds sampled in fights with 0, 1, 2, 3 and 4+ attackers next to it
	int m_summary_max_adjacent = 0;
	int m_fight_max_adjacent = 0;
	int m_back_off_count = 0;
	int m_disengage_count = 0;
	int m_pack_rejects = 0;
	bot_time m_next_sample_ms = 0;
	bot_time m_next_summary_ms = 0;
	bot_time m_next_reject_log_ms = 0;
	// Box-ins (HH-0697)
	std::optional<bot_time> m_box_since_ms;            // the box-in episode's start: its late slip is rolled then
	std::optional<bot_time> m_boxed_since_ms;          // no free side since (HH-0736): the recall rule's clock
	bool m_boxed_recalled = false;                     // the recall went out this episode
	bot_time m_boxed_retry_ms = 0;                     // a refused read is tried again after the escape's leg_retry_ms
	std::optional<bot_time> m_box_quiet_ms;            // since when the ring is open again (the episode ends closing_memory_ms later)
	bot_time m_box_wait_ms = 0;                        // the late slip's wait from the episode's start (0: on time)
	bot_time m_box_retry_ms = 0;                       // no walk out before this, after one could not start
	bool m_box_closed = false;                         // the episode reached no free side: any side that opens is walked through
	bool m_box_repicked = false;                       // boxed in, the fight's target was checked against break_out_target once
	bool m_box_counted = false;                        // the episode's first walk out was counted (box_in_flight_counts)
	std::optional<bot_time> m_ring_walk_since_ms;      // a walk out of a ring holds the scan off from then (ring_walk_holds) ...
	std::uint32_t m_ring_walk_serial = 0;              // ... while this navigator task, the walk-out, runs
	bool m_ring_walk_stalled = false;                  // the last walk-out confirmed no step in ring_walk_stall_ms: no leave for another
	std::vector<pack_npc> m_pack;                      // pack_of's tick: the pack, and the tick and tile it was read at
	bool m_pack_read = false;
	bot_time m_pack_ms = 0;
	tile_pos m_pack_self;
	bool m_visit_boxed = false;                        // a ring closed (or nearly) round it in the open visit: a bad end when it cost HP (HH-0730)
	int m_visit_arrival_hp = 0;                         // its HP when the visit opened: a hurt arrival is no loss
	int m_visit_min_hp = 0;                           // the least HP it had in the open visit (travel.bad_end_hp_share)
	int m_visit_breaks = 0;                            // packs it broke off from in the open visit (travel.bad_end_pack_breaks)

	// Hostile units (HH-0695)
	bool m_hazard_walk = false;                        // walking out of a hostile unit's zone (check_hazard)
	bool m_flight_pending = false;                     // a counted flight's walk runs (count_flight_if_walked)
	std::uint32_t m_flight_serial = 0;                 // its navigator task serial
	bot_time m_hazard_retry_ms = 0;                    // no new try to walk out before this, after one could not start

	// Loot
	std::vector<own_kill> m_kills;
	std::vector<tile_pos> m_loot_skipped;   // tiles whose top item it chose to leave (or could not reach)
	std::vector<left_drop> m_left_drops;    // items it judged not worth taking, not judged (nor logged) again for loot.left_memory_seconds (HH-0734)
	std::vector<left_drop> m_gold_failed;   // free gold it could not reach or was refused, passed over for loot.free_gold_retry_seconds (HH-0768)
	std::optional<tile_pos> m_loot_tile;
	bot_time m_loot_tile_since_ms = 0;
	std::optional<int> m_obtained_before;   // character.items_obtained when a pickup run started
	int m_cannot_carry_before = 0;

	// This hunt's totals, for its last line
	int m_kill_count = 0;
	int m_item_count = 0;
	bot_time m_started_ms = 0;
	std::optional<bot_time> m_ending_since_ms;
};

} // namespace hb::bot_host
