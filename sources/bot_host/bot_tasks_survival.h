// bot_tasks_survival.h: running and resting (HH-0666): the escape from a fight it is losing (flee, recall, rest) and a rest between
// fights or before a logout.

#pragma once

#include "bot_magic.h"
#include "bot_planner.h"
#include "bot_survival.h"
#include "bot_tasks.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>Escape or rest. An escape walks away from what hits it, reads a recall scroll once untouched for the server's 10 s, then
/// rests where the recall put it; a rest moves off from monsters near it, then stands until its HP is back.</summary>
/// <tags>bot task, survival, escape, recall, rest</tags>
/// <remarks>
/// - Flee: legs of flee_distance tiles or more away from the attacker (walk_away_tiles), out of the danger zones, while hits keep
///   coming, at most max_flee_legs. The attacker is any NPC that hit it within escape.attacker_memory_ms, from any range (HH-0693: a war unit
///   of the other town shoots from 3 tiles and is no prey); with none seen, the nearest monster; with none near while hits come, any
///   way off (flee_from). A hit while it waits for the recall lock starts another leg: the lock never runs out under hits. Every starter monster acts once in 1.0-2.1 s (npc_configs action_time) against the bot's 0.56 s
///   step, so a few legs break contact. The first leg runs any way off; every later one (a run-again and a run out of a break-out
///   too) ends no closer to the escape's threat nor to its start than the tile it stands on (flight_leg_bounds, HH-0712). With no leg
///   to take (danger zones, walls, or only tiles back toward the threat) it does not stand under the hits: the defence (hit_answer,
///   its walks away held to the same bounds) fights back what it can beat, and once too hurt for a defence the break-out fights the
///   weakest next to it (breaks_out), while it waits out the recall lock.
/// - Recall: the server refuses a recall within 10 s of an attack or spell hit (poison does not count, item_manager.cpp; reactions.cpp
///   record_damage_time), so it waits that out (with a human's extra moment) after its last hit; then survival_guard::use_recall. The
///   teleport arrives as init data (session.placements() moves): a traveller lands on default, a citizen of level 80 or less on its
///   farm, above that in its town. A refusal (kept scroll, notice.recall.restricted) waits again, at most max_recall_tries. With no
///   scroll a mage that knows the recall spell (magic.recall_spell, its hands free, the MP for it) casts it (HH-0668: precast, frames,
///   release; a cast cut off by a hit waits the lock out again); else it rests where the flight ended, unless a monster in view stands within
///   escape.rest_safe_tiles of it: then it first walks toward its town by the doors (haven; HH-0738, d-193), at most
///   escape.rest_haven_seconds, and a shop within reach ends its rest at once (rested).
/// - A mage with free hands heals by spell while it rests (heal_to_cast), standing still for each cast.
/// - Rest: off from any monster within rest_clearance tiles first (settle legs), combat mode off, then stand, now and then a step or
///   two. No settle leg or step takes a tile closer to the escape's threat (where the last attacker it fled or was hit by stood, else
///   the escape's start; escape_threat, on that map only) than the tile it stands on when it picks (HH-0704: one walked back onto the
///   attacker); with no such tile it stays put. A plain rest has a threat only once something hits it. Then it stands until HP
///   reaches the rest share (the logout share for a logout's rest, and no poison). Its HP must rise between checks progress_check_ms
///   apart (two regeneration ticks of 15 s): after max_stalls checks without, it gives up (hunger 0 stops all regeneration until it
///   eats, regen_manager.cpp). Bounded by rest_limit_ms (logout_rest_limit_ms before a logout) from the first
///   rest's start. A monster hitting it is answered (hit_answer), then it settles again; but under escape.rest_defend_min_share of its
///   maximum HP an escape never stands and defends: it runs again (run_again).
/// - Boxed in (HH-0697): no free side of the 8 round it (navigator::free_sides), a leg that took no step under the hits (the navigator
///   fails a flight with no first step at once), or its legs spent while still hit. It breaks out: it swings at the attacker next to it
///   with the least HP left (bot_pack break_out_scores) and runs once a side opens (more free than when it began, or its target died or
///   left); it recalls instead once the recall lock runs out. A leg that walked no step is no contact broken.
/// - Cornered (no flight leg, waiting out the recall lock): a monster hitting it is answered (hit_answer) rather than stood under; the
///   defence is a cornered one (HH-0712 part 2: a mage stood 15 s under an ogre it judged too risky, casting nothing), which fights what
///   hits it whatever the odds, the zone or its HP, casting when it casts. A flight leg is looked for again every escape.leg_retry_ms and
///   ends that defence when one starts. A new escape replaces this one only after may_escape_again (it broke contact and rested; never
///   within escape.escape_cooldown_ms).
/// - No waiting to regenerate (HH-0728, d-193): a rest (not a logout's) ends after escape.rest_max_seconds ("rest cap"); the brain then starts
///   no rest for escape.rest_pause_seconds (note_rest_capped), so the planner restocks or hunts on. A rest of idle.log_seconds or more logs
///   one "idle rest" line (note_idle). With no potion, a shop whose first door is within escape.rest_shop_tiles is a trip, not a rest.
/// - A death ends it (the restart heals). A stop request ends a plain rest at once and an escape once it settles or rests (the flight
///   and recall finish first: they are the way out); a logout's rest finishes (it is bounded by logout_rest_limit_ms).
/// </remarks>
class survival_task : public bot_task
{
public:
	enum class mode : std::uint8_t
	{
		escape,        // flee, recall, rest
		rest,          // between fights
		logout_rest,   // before a logout: until the logout share and no poison
	};

	survival_task(task_context& context, mode kind, std::string reason);

	std::string_view name() const override { return m_mode == mode::escape ? "escape" : "rest"; }
	std::string_view phase_name() const override;
	task_result update(task_context& context, bot_time now) override;
	bool busy_fighting() const override { return m_phase == phase::flee || m_phase == phase::door || m_phase == phase::break_out || m_hits.active(); }
	/// <summary>Whether it is running now (starting, fleeing, running for a door, breaking out or recalling); a stop request waits until it settles or rests.</summary>
	bool running_away() const
	{
		return m_phase == phase::starting || m_phase == phase::flee || m_phase == phase::break_out || m_phase == phase::recall
			|| m_phase == phase::door;
	}
	/// <summary>Whether the escape got away: a flight leg that took a step (HH-0697: a leg boxed in walks none), a recall taken, or a door run through (HH-0773).</summary>
	bool broke_contact() const { return m_legs_walked > 0 || m_recalled || m_door_through; }
	/// <summary>When its rest began, while it rests; nullopt otherwise.</summary>
	std::optional<bot_time> resting_since() const { return m_phase == phase::rest ? m_rest_started_ms : std::nullopt; }

	static constexpr int flee_distance = 9;
	static constexpr int max_flee_legs = 6;
	static constexpr int max_recall_tries = 3;
	static constexpr int rest_clearance = 7;
	static constexpr int max_settle_legs = 3;
	static constexpr int max_stalls = 2;
	static constexpr bot_time recall_answer_ms = 5000;
	static constexpr bot_time escape_limit_ms = 3 * 60 * 1000;   // flee and recall, before it rests anyway
	static constexpr bot_time rest_limit_ms = 8 * 60 * 1000;
	static constexpr bot_time logout_rest_limit_ms = 3 * 60 * 1000;
	static constexpr bot_time progress_check_ms = 35000;
	static constexpr bot_time hit_memory_ms = 2500;              // a hit this recent keeps it fleeing

private:
	enum class phase : std::uint8_t
	{
		starting,
		flee,
		break_out,   // boxed in (HH-0697): fights the attacker next to it with the least HP left until a side opens
		recall,
		haven,       // no recall, a rest site not safe (HH-0738): walks toward its town by the doors before it rests
		door,        // cannot recall now (HH-0773): runs through a near door (the server's door takes no damage lock)
		settle,
		rest,
		done,
	};

	void begin(task_context& context, bot_time now);
	/// <summary>Notes when an attack (not poison) last hurt it.</summary>
	void track_hits(const task_context& context, bot_time now);
	/// <summary>Whether an attack hurt it within hit_memory_ms (the escape's start counts as one; a refused recall does not).</summary>
	bool hit_lately(bot_time now) const;
	/// <summary>One flight leg away from what hits it (flee_from); false when no leg could start. Boxed in, the next try waits
	/// escape.leg_retry_ms.</summary>
	bool flee_leg(task_context& context, bot_time now);
	void update_flee(task_context& context, bot_time now);
	/// <summary>HH-0773: when it cannot recall now (no scroll or spell, or the damage lock up), starts a run through the nearest door within
	/// escape.door_flight_max_tiles that leads somewhere no worse (bot_brain::refuge_door): never back to a map it ran from, nor past its map
	/// out-hit limit, and after the first run only from a map shallower than the last run's. False when there is none or a run failed.
	/// The fallback of a hunt's planned exit (HH-0791: hunt_task leaves by recall or door before contact); it runs only for an escape that
	/// came anyway.</summary>
	bool start_door_flight(task_context& context, bot_time now);
	/// <summary>Drives the run (judge_door_run): through the door it rests on the far side as after a haven walk; the recall turned due, it
	/// recalls; a run that ended, outlasted escape.door_flight_seconds or took no step in escape.door_flight_stall_ms goes back to the flight legs.</summary>
	void update_door(task_context& context, bot_time now);
	/// <summary>Whether it holds a scroll or may cast the spell and the recall may go now (recall_due).</summary>
	bool recall_ready(const task_context& context, bot_time now) const;
	/// <summary>Boxed in (HH-0697): a free side opened, it runs through it (a flight leg, at once); the recall lock ran out, it recalls;
	/// else it swings at the attacker next to it with the least HP left (break_out_scores; a slip takes another, wits::worse_pick), chosen
	/// again when that one dies or leaves, or takes no damage in hunt_task::max_dry_swings swings (break_out_after_dry). Bounded by
	/// escape_limit_ms.</summary>
	void update_break_out(task_context& context, bot_time now);
	/// <summary>Starts the break-out from where it stands (no leg spent): its free sides now are the bar a side opening must pass. no_leg:
	/// no leg to take while too hurt for a defence (HH-0712), which is no box-in (not counted, no bad end for the spot).</summary>
	void start_break_out(task_context& context, bot_time now, bool no_leg = false);
	/// <summary>Whether a break-out has something to strike: a monster next to it (break_out_target). A guard or boss alone next to it
	/// is not one; the old path (recall, defence, rest) takes it then.</summary>
	bool break_out_possible(const task_context& context, bot_time now) const;
	/// <summary>The wait after its last hit before a recall: the lock (escape.recall_lock_ms) and a human's extra moment.</summary>
	bot_time recall_wait(task_context& context) const;
	/// <summary>Whether the recall may go out now (HH-0732): the wait since its last hit is over, and for a scroll the guard's lock (a hit
	/// of any task, a refusal) is down too. While it is not, the escape runs on or fights back (update_recall) and does not choose it.</summary>
	bool recall_due(const task_context& context, bot_time now, bool scroll) const;
	/// <summary>Leaves the break-out for a flight leg now (why goes to the thought stream).</summary>
	void run_from_break_out(task_context& context, bot_time now, std::string_view why);
	void update_recall(task_context& context, bot_time now);
	/// <summary>A leg off from the nearest monster within rest_clearance (or out of a danger zone), or the rest when none is near, the
	/// legs are spent or no leg keeps its distance from the escape's threat (escape_threat, keeps_distance; HH-0704).</summary>
	void settle(task_context& context, bot_time now);
	void update_settle(task_context& context, bot_time now);
	/// <summary>Starts the walk toward its town (HH-0738, d-193) when an escape with no recall stands where a monster in view is within
	/// escape.rest_safe_tiles; false when none is wanted (already tried, recalled, safe, or in its town).</summary>
	bool start_haven(task_context& context, bot_time now);
	/// <summary>The walk toward the town's door: ends at the town, a map change, a failed route or escape.rest_haven_seconds, then it settles.
	/// Hit again, it runs (a fresh set of flight legs).</summary>
	void update_haven(task_context& context, bot_time now);
	/// <summary>Runs from what hits it again, with a fresh set of flight legs, when hit under escape.rest_defend_min_share of its HP, fewer
	/// than escape.rest_reflee_max runs so far and neither time limit up (rest_hit_wants_run); true when a leg started. With no leg (or no
	/// runs left) it returns false and the defence answers as before.</summary>
	bool run_again(task_context& context, bot_time now);
	void start_rest(task_context& context, bot_time now);
	void update_rest(task_context& context, bot_time now);
	/// <summary>The nearest monster (prey) within reach tiles; nullopt when none.</summary>
	std::optional<tile_pos> nearest_monster(const task_context& context, int reach) const;
	/// <summary>Walks to one of tiles away from away_from, min_from or more steps, none of them closer to what bounds holds than it
	/// stands (leg_bounds: a settle leg the threat, a flight leg after the first the threat and the escape's start, flight_leg_bounds);
	/// false when none could start. The first walk that starts wins, in order: a tile out of the danger zones a full min_from off whose
	/// straight line keeps clear of the monsters it would meet (shunned_monsters, flight_leg_passes; HH-0738); any tile out of the danger
	/// zones, min_from lowered as walk_away_tiles does; from inside a hostile unit's zone its tiles too, bounds or not (HH-0695); for a
	/// flight leg (flight), from inside a danger zone its tiles too (HH-0712: middleland's zones left bots no tile at all, and they stood
	/// under the hits).</summary>
	bool walk_away(task_context& context, tile_pos away_from, int min_from, const leg_bounds& bounds = {}, bool flight = false);
	/// <summary>The monsters in view an escape's walk keeps clear of (HH-0738): each (bosses included) that looks for targets and stands
	/// farther off than it looks (the ones already on it are what the leg runs from), its radius that range capped by
	/// escape.leg_shun_max_tiles; and each lethal mark of the threat memory (HH-0788) where it is predicted to be, out of view or walking on
	/// (predicted_tile, risk.predict_max_steps), by the same rule.</summary>
	std::vector<leg_shun> shunned_monsters(const task_context& context) const;
	/// <summary>Notes the attacker's tile its rest walks keep their distance from; on another map than the noted tiles the escape's start
	/// is dropped (HH-0704 review).</summary>
	void note_fled_from(const navigator& nav, tile_pos attacker);
	/// <summary>The threat its rest walks keep their distance from (escape_threat); nullopt off the map the tiles were noted on.</summary>
	std::optional<tile_pos> rest_threat(const navigator& nav) const;
	/// <summary>The escape's start, on the map it began on only (HH-0712: later flight legs keep their distance from it).</summary>
	std::optional<tile_pos> start_here(const navigator& nav) const;
	/// <summary>The bounds of a flight leg or an escape defence's walk now (flight_leg_bounds): the attacker read this tick, else the
	/// escape's start, never an attacker tile noted legs ago (HH-0712 review).</summary>
	leg_bounds leg_bounds_now(const navigator& nav, std::optional<tile_pos> attacker) const;
	/// <summary>Whether the rest's goal is met: the HP share, and for a logout no poison.</summary>
	bool rested(const task_context& context, bot_time now) const;
	mutable bot_time m_heal_check_ms = 0;     // heal_way_now is read at most every 2 s
	mutable bool m_heal_shop = false;
	void finish(task_context& context, bot_time now, std::string_view why);
	/// <summary>An escape's rest that gave up (time up, HP not coming back) ends without the HP it fled for: asks the thought stream
	/// whether it should have got away another way (HH-0698). Nothing for a rest that is not an escape's.</summary>
	void ask_failed_escape(const task_context& context, bot_time now, std::string_view why) const;
	/// <summary>Drives a cast out (the recall spell, a heal): its release starts the recall's answer wait; a recall that went nowhere
	/// before its release spent a try (max_recall_tries, then it settles) and waits the recall lock out again. Every outcome goes to the brain.</summary>
	void update_cast(task_context& context, bot_time now);
	/// <summary>Whether it would cast the recall spell (no scroll): it knows it, recall_spell is on, it has the MP (held items are
	/// released before the cast, spell_caster::free_hands).</summary>
	bool can_cast_recall(const task_context& context) const;

	mode m_mode;
	std::string m_reason;
	phase m_phase = phase::starting;
	std::vector<danger_zone> m_zones;
	int m_seen_deaths = 0;
	int m_checked_hp = 0;
	std::optional<bot_time> m_last_hit_ms;      // the recall lock's start: a hit, or a refused recall (wait it out again)
	std::optional<bot_time> m_last_damage_ms;   // a real hit only (hit_lately)
	bot_time m_started_ms = 0;
	int m_flee_legs = 0;                         // legs started, all runs (the questions)
	int m_round_legs = 0;                        // of the run now (max_flee_legs, the leg bounds); a run again from a rest starts a new one
	int m_reflees = 0;                           // runs again from a rest or haven walk (escape.rest_reflee_max)
	int m_legs_walked = 0;                       // of them, legs that took a step (broke_contact)
	bool m_leg_open = false;                     // a leg's walk runs: counted in m_legs_walked when it ends having stepped
	bot_time m_next_leg_try_ms = 0;              // no tile to flee to: no leg is tried before this (escape.leg_retry_ms)
	bool m_no_leg = false;                       // the last leg search found no tile (thought once); cleared when a leg starts
	bool m_no_leg_fight_noted = false;           // the thought that it fights out with no leg and too hurt, once an escape
	// Break-out (HH-0697)
	std::uint16_t m_break_target = 0;            // the attacker it swings at, 0 before the choice
	int m_break_swings = 0;
	int m_break_dry = 0;                         // swings at the target since its damage_taken last rose (hunt_task::max_dry_swings)
	int m_break_damage_seen = 0;                 // the target's damage_taken then
	std::uint16_t m_break_skip = 0;              // the target left dry: the next choice passes it over (break_out_after_dry)
	int m_break_free = 0;                        // free sides when it began (the lowest since): more than that is a side opened
	int m_break_outs = 0;                        // times it was boxed in this escape
	bool m_break_no_leg = false;                 // this break-out is for want of a leg, not a box-in (HH-0712): it runs once a leg turns up
	int m_settle_legs = 0;
	// What its rest walks keep their distance from (HH-0704, escape_threat); both cleared by a recall, and meaningless off m_threat_map
	std::optional<tile_pos> m_escape_start;      // where an escape began; nullopt for a plain rest
	std::optional<tile_pos> m_fled_from;         // where the last attacker stood when last read (last_attacker: its tile then)
	std::string m_threat_map;                    // the map both tiles are on
	// Recall
	std::optional<bot_time> m_recall_sent_ms;
	bot_time m_recall_wait_ms = 0;               // escape.recall_lock_ms and a human's extra moment, from the last hit or try (recall_wait)
	int m_recall_tries = 0;
	int m_placements_before = 0;
	int m_refused_before = 0;
	int m_restricted_before = 0;
	bool m_recalled = false;
	// Door run (HH-0773)
	std::string m_door_dest;
	std::vector<std::string> m_door_ran_from;    // every map a run left from this escape, the run now's last: never a run's destination
	std::optional<int> m_door_last_depth;        // the last run's map's doors from home: a later run only from a shallower map
	bot_time m_door_started_ms = 0;
	bot_time m_door_step_ms = 0;                 // the run's start or its last step (escape.door_flight_stall_ms)
	tile_pos m_door_tile;                        // where it stood then
	bool m_door_failed = false;                  // a run that went nowhere: none again this escape
	bool m_door_through = false;                 // a run got through (broke_contact)
	// Haven (HH-0738)
	route_walker m_haven;
	bool m_haven_tried = false;                  // once an escape
	std::string m_haven_map;                     // the map it began on: another one ends the walk
	bot_time m_haven_started_ms = 0;
	// The last tick's state before a death, for the escape's question (about once a second)
	survival_view m_last_view;
	bool m_last_attacked = false;
	bot_time m_next_view_ms = 0;
	// Rest
	std::optional<bot_time> m_rest_started_ms;   // the first rest's start: a defence and a settle again do not restart the limit
	bot_time m_next_check_ms = 0;
	bot_time m_next_shuffle_ms = 0;
	int m_check_hp = 0;
	int m_stalls = 0;
	int m_hp_at_rest = 0;
	hit_answer m_hits;
	spell_caster m_caster;   // the recall spell or a heal (HH-0668)
};

} // namespace hb::bot_host
