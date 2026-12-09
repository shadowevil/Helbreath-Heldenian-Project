// bot_navigator.h: walking and doors for one bot: tasks (walk to a tile, go through a door) run against the server's motion and
// teleport protocol.

#pragma once

#include "bot_gait.h"
#include "bot_intelligence.h"
#include "bot_map.h"
#include "bot_path.h"
#include "bot_planner.h"
#include "bot_world_db.h"
#include "bot_world_view.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>How a navigation task stands.</summary>
enum class task_status : std::uint8_t
{
	none,      // no task was given yet
	running,
	done,
	failed,    // failure() says why
};

/// <summary>What the motion requests of a task (or of a whole session) came to.</summary>
/// <tags>navigation, statistics, motion reject</tags>
struct motion_stats
{
	int steps_sent = 0;             // walks and runs
	int runs_sent = 0;              // steps sent as Run
	int runs_walked = 0;            // runs the server walked at 0 SP (confirmed at no cost with no SP left): paced as walks
	int steps_confirmed = 0;
	std::array<int, 8> rejected{};   // by hb::shared::action::motion_reject reason (0..7)
	int stale_replies = 0;          // replies to a request no longer waited on (after a timeout)
	int plans = 0;                  // A* searches that found a path
	int teleports = 0;
	int swings_sent = 0;            // Attack motions
	int pickups_sent = 0;           // GetItem motions
	int precasts_sent = 0;          // Magic motions (HH-0668)

	int rejected_total() const;
	/// <summary>"too_fast 1, blocked_entity 2" for the reasons that occurred; "none" when nothing was refused.</summary>
	std::string rejected_text() const;
};

/// <summary>What became of a one-off motion (a swing, a pickup).</summary>
enum class motion_result : std::uint8_t
{
	sent,
	busy,        // a step, swing, pickup or teleport is still waiting on the server
	not_ready,   // the previous motion's time has not passed yet
	no_map,
};

/// <summary>The shape of a wrong turn (HH-0688), from bots.json wander.detour_*: the angle off the way, the side and the draws.</summary>
struct detour_shape
{
	double min_degrees = 45.0;
	double max_degrees = 135.0;
	double left_chance = 0.5;
	int tries = 8;
};

/// <summary>Movement settings from bots.json (movement_settings, range-checked on load).</summary>
struct navigator_settings
{
	bot_time step_interval_ms = 560;       // walk slide time; never below the honest minimum (action_timing.h: 532 ms, frozen 661)
	bot_time run_step_interval_ms = 312;   // run slide time; never below the honest minimum (296 ms, frozen 364)
	bot_time task_timeout_ms = 300000;
	bot_time failed_goal_memory_ms = 120000;
	bot_time hazard_refusal_ms = 30000;    // hazard.through_zone_refusal_ms: refuse_goals' hold (HH-0695)
	int max_door_waits = 30;               // hazard.max_door_waits: route_walker's doors held by a hostile unit in a row before a trip fails
	std::size_t plan_expansions = 60000;
	std::size_t retry_plan_expansions = 4000;
	int no_path_tries = 15;
	int detour_min_tiles = 6;    // HH-0688: how far off its way a wrong turn takes it, wander.leg_min_tiles .. leg_max_tiles (a wander
	int detour_max_tiles = 25;   // leg's worth); only a walk longer than detour_max_tiles takes one
	double detour_slip_mild = 1.0;    // HH-0754: a slip strays up to detour_max_tiles times this for a bright bot ...
	double detour_slip_gross = 2.0;   // ... and times this for a new player (wander.wrong_turn_slip_mild, _gross)
	detour_shape detour;
};

/// <summary>A wrong turn's waypoint (HH-0688): a walkable tile length tiles from from, off to one side of the line to goal (the angle
/// and side drawn by shape), in from's static region so the walk can always go on to the goal; never a door or teleport tile, nor one
/// avoid marks (a hunt's danger zones). nullopt when shape.tries draws find none.</summary>
/// <tags>navigation, intelligence, mistakes</tags>
std::optional<tile_pos> detour_waypoint(const map_grid& grid, tile_pos from, tile_pos goal, int length, const detour_shape& shape,
	const tile_filter& avoid, std::mt19937& random);

/// <summary>How far a walk goes round its route dangers (HH-0773, travel.route_shun_*).</summary>
struct route_shun_rules
{
	std::size_t expansions = 20000;   // the search round them stops past this many tiles ...
	double area_factor = 1.0;         // ... or past this x the longest way round taken, squared (a short walk gives up soon)
	double max_stretch = 1.8;         // a way round longer than the shortest way x this ...
	int slack_tiles = 20;             // ... plus this many tiles is not taken
	bot_time fail_memory_ms = 60000;  // a goal with no way round is walked plain this long, the areas unchanged, without searching again
	bool drop_tiers = true;           // with no way round them all, round them without the sightings, then the spawn areas alone
};

/// <summary>What plan_round made of a path (HH-0773).</summary>
struct route_round
{
	bool crossed = false;                          // the path enters a zone that holds neither start nor a goal
	std::optional<std::vector<tile_pos>> steps;    // the way round those zones; nullopt: none within the rules (walk plain)
	std::vector<danger_zone> zones;                // the zones it rounds (zones_to_round)
	int tier = 0;                                  // plan_round_tiers: 0 every zone, 1 sightings dropped, 2 spawn areas alone
	int searches = 0;                              // the searches round them it ran
};

/// <summary>The longest way round a walk takes when its shortest way is plain_steps long (x max_stretch + slack_tiles), and the search cap
/// for it (expansions, or area_factor x that squared when less).</summary>
/// <tags>navigation, danger, route</tags>
double round_longest(std::size_t plain_steps, const route_shun_rules& rules);
std::size_t round_cap(double longest, const route_shun_rules& rules);

/// <summary>The zones on map a walk from start to goals goes round: every one holding neither start nor a goal (the zone the bot stands
/// in, or must reach, is walked through; the others are still rounded).</summary>
/// <tags>navigation, danger, route</tags>
std::vector<danger_zone> zones_to_round(const std::vector<danger_zone>& zones, std::string_view map, tile_pos start, std::span<const tile_pos> goals);

/// <summary>HH-0773: when plain (the shortest path from start to goals) enters a zone zones_to_round keeps, the way round them all: a
/// search with them blocked too, at most rules.expansions tiles (fewer for a short walk: area_factor x the longest way taken, squared), and only when it is no longer than plain x max_stretch + slack_tiles.
/// Crossed false when plain enters none (walk it); crossed with no steps when no way round is within the rules (walk plain, never
/// stand still).</summary>
/// <tags>navigation, danger, route</tags>
route_round plan_round(path_finder& finder, const map_grid& grid, std::string_view map, tile_pos start, std::span<const tile_pos> goals,
	const tile_filter& blocked, const std::vector<danger_zone>& zones, const std::vector<tile_pos>& plain, const route_shun_rules& rules);

/// <summary>HH-0773 (live 04:53-05:18: sightings and death squares walled walks in, and they crossed 2ndmiddle's middle plain): plan_round
/// round every zone; with no way round them within the rules and drop_tiers, round them again without the sightings (zone_kind::sighting),
/// then the spawn areas alone (deaths dropped too), each tier only when it drops a zone. first_tier starts there (a tier a walk to the same
/// goal found lately). The first tier that rounds decides; crossed with no steps when none rounds (a tier whose zones plain no longer
/// enters included: walk plain).</summary>
/// <tags>navigation, danger, route</tags>
route_round plan_round_tiers(path_finder& finder, const map_grid& grid, std::string_view map, tile_pos start, std::span<const tile_pos> goals,
	const tile_filter& blocked, const std::vector<danger_zone>& zones, const std::vector<tile_pos>& plain, const route_shun_rules& rules,
	bool drop_tiers, int first_tier = 0);

/// <summary>The tier a walk starts plan_round_tiers at from the tier a walk to the same goal rounded at lately: never past 1, so the deaths
/// are tried again once the sightings that walled them in are gone (at most one search more than the tier remembered).</summary>
/// <tags>navigation, danger, route</tags>
int start_tier_for(int remembered);

/// <summary>Whether plan_round_tiers drops zone at tier: a sighting from tier 1, a death from tier 2; a spawn area never.</summary>
/// <tags>navigation, danger, route</tags>
bool dropped_in_tier(const danger_zone& zone, int tier);

class spot_catalogue;

/// <summary>The world the navigators plan on, the one path finder they share (its search buffers are a map's size; every session runs
/// on the main thread, so one is enough) and the hunting-spot catalogue the brains choose from (HH-0669).</summary>
struct navigation_world
{
	map_cache& maps;
	const world_data& world;
	path_finder& finder;
	spot_catalogue& spots;
};

/// <summary>One bot's position, its view of the map, and the walk or door task it is running.</summary>
/// <tags>navigation, walking, teleport, a star, motion</tags>
/// <remarks>Protocol (research HH-0653, verified in source):
///   - A step is CommandMotion Move (a walk) or Run from the tile the bot stands on, the gait chosen step by step (bot_gait.h,
///     HH-0675). One request is in flight at a time and the next is sent no sooner than the step's interval after the previous one:
///     step_interval_ms for a walk, run_step_interval_ms for a run, each raised to the honest minimum for the bot's frozen state (the
///     server charges 95% of it and lets the budget run at most 1 s ahead, action_state.h). A run costs 1 SP unless firm stamina is on;
///     at 0 SP the server walks it and confirms it with stamina_cost 0 (action_pipeline.cpp), so a run confirmed at no cost with no SP
///     left is paced as a walk (with SP left it was a firm-stamina run), and the bot sends no run while it knows its SP is 0. Every reject carries the server's tile, which the bot adopts; blocked
///     tiles are marked and the path re-planned; too_fast waits wait_ms (at least 600 ms).
///   - A walk goal no path reached is remembered (failed_goals, failed_goal_memory_ms) and refused at once until its time runs out.
///   - A door: walk onto a source tile of a map_teleport_locations row leading to the destination, send RequestTeleportAuth, and 150 ms
///     after TeleportApproved send RequestTeleport (Confirm). The server answers with ResponseInitData: on the destination map the task
///     is done; on the same map (a declined teleport) it failed. A door onto the same map (dglv2's, HH-0762) is the same exchange; the
///     server's init data names this map either way, so it is done only when the bot was moved off its tile into the door's landing
///     region (get_empty_position may shift the landing tile). The bot never moves between the auth and the teleport (the approval
///     is bound to its tile, action_state.h take_teleport_approval).
///   - ResponseInitData, asked for or not, resets the map, the position and the view and drops any reply still awaited.
///   - Swings and pickups (HH-0664) share the one motion channel with the steps: the same seq, one request in flight, the same
///     bad_origin adoption and too_fast wait. The server charges every accepted motion 95% of its honest minimum on one budget
///     timeline (action_pipeline.cpp budget_cost_ms, swings may run 900 ms ahead), so waiting at least that minimum after each
///     motion never builds debt. A refused swing or pickup never marks a tile blocked.
/// Every wait has a timeout, so a task always ends.</remarks>
class navigator
{
public:
	using send_function = std::function<void(const void* data, std::size_t size)>;
	/// <summary>The body as the server last told it (stamina, invisible, frozen), read before each step and each step's confirm.</summary>
	using body_function = std::function<gait_body()>;

	/// <summary>mind is the bot's wits (HH-0688): now and then a long travel or arrive walk takes a wrong turn first (detour_waypoint),
	/// drawn from a stream of its own seeded by mistake_seed. A default wits never does.</summary>
	navigator(const navigation_world& world, const navigator_settings& settings, gait_chooser gait, std::string owner, send_function send,
		body_function body, wits mind = {}, std::uint32_t mistake_seed = 0);

	/// <summary>Starts going to (x, y) on map at pace, replacing any task. False (and failed) when the bot is not on that map or the tile
	/// cannot be reached over the terrain; false, leaving any running task alone, when no path reached the tile lately
	/// (goal_failed_recently), when it lies in a hostile unit's zone and the bot stands in none (HH-0695) or while a teleport is in flight. A wrong turn this walk
	/// takes (HH-0688) never goes by a tile avoid marks. quiet_unreachable (HH-0774): a tile cut off over the terrain (a pocket the caller
	/// merely found an item on) fails at debug level, not as a walk failure at warn level; every other failure is logged as ever.</summary>
	bool walk_to(const std::string& map, int x, int y, travel_pace pace = travel_pace::travel, tile_filter avoid = {},
		bool quiet_unreachable = false);

	/// <summary>Starts going to the nearest door of the current map that leads to dest_map, then through it, by none of its doorway tiles
	/// refused lately (refuse_goals) or inside a hostile unit's zone (HH-0695). False (and failed) when this map has no such reachable one;
	/// false while a teleport is in flight (a running door task is left as it is).</summary>
	bool go_through_door(const std::string& dest_map, travel_pace pace = travel_pace::arrive);

	/// <summary>Starts going to the nearest of doorway's tiles, doors of the current map onto itself (HH-0762, route_walker's region legs),
	/// then through it; done once the server places the bot elsewhere on this map in landing_region (or round it), failed when it stays on
	/// its tile (a declined teleport). Refusals as go_through_door.</summary>
	bool go_through_map_door(const std::vector<tile_pos>& doorway, std::uint32_t landing_region, travel_pace pace = travel_pace::arrive);
	/// <summary>The region the current (or last) door task lands in when it is a door onto this map; 0 for a door to another map or a walk.</summary>
	std::uint32_t door_landing_region() const { return m_landing_region; }

	/// <summary>Whether walk_to refuses this tile of the current map, so pick another: no path reached it within failed_goal_memory_ms, or
	/// it lies in a hostile unit's zone.</summary>
	bool goal_failed_recently(tile_pos tile) const;

	/// <summary>On a step aside from a hostile unit (HH-0695), before cancel(): when the running walk or door task was planned through a
	/// zone (no way round, refuses_after_step_aside), its goals are refused for hazard_refusal_ms, so the task chosen next is not sent the
	/// same way in again. A unit merely closing near a path clear of the zones refuses nothing.</summary>
	void refuse_goals();

	/// <summary>Whether the last walk or door task failed for a hostile unit (every doorway in a zone or refused by refuse_goals), not for
	/// the terrain: a route counts no failure for it (route_walker).</summary>
	bool failed_by_hazard() const { return m_failed_by_hazard; }

	/// <summary>Counts the tasks started: a caller tells by it whether the task it started is still the one running or ended.</summary>
	std::uint32_t task_serial() const { return m_task_serial; }

	/// <summary>hazard.max_door_waits: how many doors in a row a route lets a hostile unit hold before the trip fails.</summary>
	int max_door_waits() const { return m_settings.max_door_waits; }

	/// <summary>The danger zones of the hostile units in view (HH-0695, the brain's every few ticks; a copy is kept). Every walk plans
	/// round them while it neither starts in one nor has every goal in one, and a path clear of them (planned so, or before the unit came
	/// into view) is planned again when a unit moves onto its next step; when no path round them is found it walks the plain way (the
	/// hunt's own checks then walk it out).</summary>
	void set_hazards(const std::vector<hazard_zone>& zones) { m_hazards.assign(zones.begin(), zones.end()); }
	const std::vector<hazard_zone>& hazards() const { return m_hazards; }
	/// <summary>HH-0773: the areas of the current map every walk plans round (plan_round), whatever task set them: a hunt's refused kinds'
	/// spawn areas, its deaths and its sightings, so an escape's flight legs round them too. Kept until the next set or another map. A goal
	/// with no way round is walked plain, and not searched round again for fail_memory_ms while the areas stay as they are; a way round is
	/// planned again round the same zones until they change.</summary>
	void set_route_dangers(std::vector<danger_zone> zones, const route_shun_rules& rules);
	const std::vector<danger_zone>& route_dangers() const { return m_route_dangers; }
	/// <summary>How many searches round the route dangers this navigator ran (plan_round and the replans round the same zones).</summary>
	std::size_t round_searches() const { return m_round_searches; }
	/// <summary>The bot's running habits.</summary>
	const gait_profile& gait_habits() const { return m_gait.profile(); }

	/// <summary>Stops the running task (failed, "cancelled"); a step or teleport already sent is still answered, and busy() says so.</summary>
	void cancel();

	/// <summary>Swings once (CommandMotion Attack with attack_type: 1, the plain swing, unless a critical's type is passed, HH-0771) at the
	/// NPC or player target_id standing on target, from the bot's tile and facing it; a running walk is cancelled first. The next motion
	/// waits at least interval_ms, never less than the bare swing time (calc::swing_time(0), 624 ms). Sent only when nothing is in flight
	/// and the last motion's time has passed.</summary>
	/// <remarks>A critical the server will not allow (no charge, mastery under 100, another weapon class) becomes a plain swing there and
	/// costs nothing (combat_manager.cpp check_attack_type); the swing time does not depend on the type.</remarks>
	motion_result attack(std::uint16_t target_id, tile_pos target, bot_time interval_ms, int attack_type = 1);

	/// <summary>Picks up the top item of the bot's own tile (CommandMotion GetItem) facing as it last moved; a running walk is
	/// cancelled first. The next motion waits at least interval_ms, never less than the GetItem animation (4 frames of 75 ms).</summary>
	motion_result pick_up(bot_time interval_ms);

	/// <summary>Starts a cast (CommandMotion Magic with the spell's id, HH-0668) from the bot's tile, facing aim; a running walk is
	/// cancelled first. The next motion waits cast_frames_ms. Its MotionConfirm opens precast(): one release may follow from this tile.</summary>
	motion_result precast(int magic_id, tile_pos aim);
	/// <summary>An accepted precast not yet used: its spell, tile and map, and when it was sent and confirmed.</summary>
	struct precast_state
	{
		int magic_id = -1;
		tile_pos tile;
		std::string map;
		bot_time sent_ms = 0;
		bot_time confirmed_ms = 0;
	};
	/// <summary>The accepted precast a release may follow; nullopt when none, or when another motion, a teleport or take_precast used it.</summary>
	const std::optional<precast_state>& precast_ready() const { return m_precast; }
	/// <summary>A release went out (or the cast is given up): the precast is used.</summary>
	void take_precast() { m_precast.reset(); m_precast_sent.reset(); }
	/// <summary>A spell release went out now: the server times the next release from it (and from swings, last_attack_ms).</summary>
	void note_release(bot_time now) { m_last_attack_ms = now; }
	/// <summary>When the last swing or spell release went out (both set the server's m_recent_attack_time, which a release must be
	/// 1000 ms past, magic_manager.cpp player_magic_gate); nullopt before either.</summary>
	std::optional<bot_time> last_attack_ms() const { return m_last_attack_ms; }
	/// <summary>Whether a precast is out and not yet answered.</summary>
	bool precast_pending() const { return m_pending && m_pending_kind == motion_kind::precast; }
	/// <summary>The cast's frames the server times (action_timing.h honest minimum for Magic, frozen or not): the release waits this from
	/// the precast.</summary>
	bot_time cast_frames_ms() const;

	/// <summary>Whether a swing or pickup sent now would go out: nothing in flight and the last motion's time has passed.</summary>
	bool motion_ready(bot_time now) const;
	/// <summary>The bot's facing (1..8), as its last step or swing left it.</summary>
	int facing() const { return m_dir; }
	/// <summary>too_fast refusals since the last confirmed motion: a hunt backs off its swings on them (the server disconnects past
	/// ten in a clump), as a walk fails past max_consecutive_too_fast.</summary>
	int consecutive_too_fast() const { return m_consecutive_too_fast; }

	task_status status() const { return m_status; }
	const std::string& failure() const { return m_failure; }
	/// <summary>Whether the last failure was a walk_to(quiet_unreachable) goal cut off over the terrain (logged at debug level, HH-0774).</summary>
	bool failure_quiet() const { return m_quiet_failure; }
	/// <summary>The counts of the current (or last) task.</summary>
	const motion_stats& task_stats() const { return m_task_stats; }
	/// <summary>The counts of every task since the session started.</summary>
	const motion_stats& total_stats() const { return m_total_stats; }

	bool on_map() const { return m_grid != nullptr; }
	/// <summary>The current map's tile grid; nullptr before init data or when its file cannot be read.</summary>
	const map_grid* grid() const { return m_grid; }
	const std::string& map_name() const { return m_map_name; }
	tile_pos position() const { return m_pos; }
	/// <summary>The pace of the current (or last) task: a flight is never cancelled by a hunt's wrap-up (HH-0697).</summary>
	travel_pace pace() const { return m_gait.pace(); }
	/// <summary>The bot's free sides (HH-0697): of the 8 tiles round it, those walkable and not blocked now (an entity, a refusal).
	/// 0 is boxed in.</summary>
	int free_sides(bot_time now) const;
	/// <summary>The running walk fails at its first failed search while it has taken no step ("no first step"), instead of retrying
	/// no_path_tries times (HH-0697: the escape's legs only; it fights its way out). Cleared by the next task.</summary>
	void fail_without_first_step() { m_fail_without_first_step = true; }
	/// <summary>Whether a step or teleport is still waiting on the server.</summary>
	bool busy() const;
	/// <summary>When the last TeleportApproved came, claimed or not; nullopt when none has.</summary>
	std::optional<bot_time> teleport_approved_ms() const { return m_teleport_approved_ms; }
	/// <summary>The steps still to take on the path of the running walk, or of a door's walk to its doorway; 0 with no such task (HH-0718:
	/// how long a road is).</summary>
	std::size_t steps_left() const;
	/// <summary>Whether the running task is a walk (not a door's last phases) that may stand still for a cast: a flight and a sneak never.</summary>
	bool can_hold_steps() const;
	/// <summary>Holds (or frees) the running task's steps (HH-0718): a precast then goes out without cancelling the walk, and the walk goes on
	/// when freed. The task's timeout runs on. False, nothing held, when can_hold_steps is false; ended by any finished task.</summary>
	bool hold_steps(bool hold);
	bool steps_held() const { return m_steps_held; }
	/// <summary>When the bot last moved or teleported (bot clock), 0 before that.</summary>
	bot_time last_action_ms() const { return m_last_action_ms; }

	/// <summary>ResponseInitData: the bot is on a map (after login or a teleport).</summary>
	void on_init_data(const char* data, std::size_t size);
	/// <summary>ResponseMotion: a reply to a CommandMotion.</summary>
	void on_motion_reply(const char* data, std::size_t size);
	void on_teleport_approved();
	void on_teleport_rejected(int reason);
	/// <summary>EntityUpdates and DynamicObject go straight to the view.</summary>
	world_view& view() { return m_view; }
	const world_view& view() const { return m_view; }

	/// <summary>Runs the task: sends the next step, the teleport, and checks the timeouts.</summary>
	void update(bot_time now);

private:
	enum class task_kind : std::uint8_t
	{
		none,
		walk,
		door,
	};

	/// <summary>What the request in flight is, so its refusal is handled as that motion's.</summary>
	enum class motion_kind : std::uint8_t
	{
		step,
		swing,
		pickup,
		precast,
	};
	/// <summary>A motion's name for the logs.</summary>
	static std::string_view motion_kind_name(motion_kind kind);

	enum class door_phase : std::uint8_t
	{
		walking,
		awaiting_auth,
		approved,          // waiting the client's 150 ms before RequestTeleport
		awaiting_arrival,
	};

	/// <summary>False, leaving the current task alone, while a teleport is in flight.</summary>
	bool start_task(task_kind kind, travel_pace pace);
	/// <summary>The door task both go_through_door and go_through_map_door start: to the walkable tiles of doorway, none refused for a
	/// hostile unit and some reachable; landing_region 0 for a door to another map.</summary>
	bool start_door(std::string dest_map, const std::vector<tile_pos>& doorway, std::uint32_t landing_region, travel_pace pace);
	/// <summary>Whether init data on the same map ends a door onto this map: the bot was moved off previous into the landing region.</summary>
	bool landed_through_map_door(tile_pos previous) const;
	/// <summary>Where the door task leads, for the logs: its map, and for a door onto this map its landing region.</summary>
	std::string door_target() const;
	void log_start() const;
	/// <summary>Fails the task unless some goal is in the bot's static region; false then.</summary>
	bool check_reachable();
	void finish(task_status status, const std::string& why = {});
	void step(bot_time now);
	bool plan(bot_time now);
	/// <summary>HH-0773: whether next lies in a zone this task rounds (worked out again only when the route dangers changed).</summary>
	bool enters_round_zone(tile_pos next);
	/// <summary>HH-0773: plain made a way round the route dangers when one is within the rules; remembers a goal with none.</summary>
	void round_route_dangers(std::optional<std::vector<tile_pos>>& steps, const tile_filter& blocked, bot_time now);
	/// <summary>A wrong turn (HH-0688): steps, the planned walk, replaced by a walk to a detour_waypoint and on from it to the goals;
	/// left as it is when either leg finds no path.</summary>
	void take_wrong_turn(std::vector<tile_pos>& steps, const tile_filter& blocked, std::size_t expansions);
	void send_step(bot_time now, tile_pos next);
	/// <summary>The bot's body now; nothing known (0 SP: walks) without a body function.</summary>
	gait_body body() const;
	/// <summary>How long after a step of this gait the next may go: the bots.json interval, never below the honest minimum.</summary>
	bot_time step_interval(gait step_gait, bool frozen) const;
	/// <summary>The checks a one-off motion shares: sent is returned when it may go out (a running walk is cancelled then).</summary>
	motion_result prepare_motion(bot_time now);
	/// <summary>Records a request just sent: in flight, and the next motion no sooner than interval_ms from now.</summary>
	void note_sent(motion_kind kind, std::uint16_t seq, tile_pos target, bot_time now, bot_time interval_ms);
	/// <summary>Records the in-flight request's reply time (a confirm, or a refusal) in the host's performance figures (bot_perf.h).</summary>
	void note_reply_time(bool refused) const;
	void send_teleport_auth(bot_time now);
	void send_teleport(bot_time now);
	void on_move_confirm(const char* data, std::size_t size, bot_time now);
	void on_motion_reject(const char* data, std::size_t size, bot_time now);
	/// <summary>Adds one to a counter of both the task's and the session's stats.</summary>
	void count(int motion_stats::* field);
	std::string task_text() const;

	navigation_world m_world;
	navigator_settings m_settings;
	gait_chooser m_gait;
	std::string m_owner;   // the account, for the log
	send_function m_send;
	body_function m_body;
	wits m_mind;
	std::mt19937 m_mistake_random;
	world_view m_view;
	failed_goals m_failed_goals;
	failed_goals m_hazard_goals;   // goals refused by refuse_goals (hazard_refusal_ms): kept apart from the terrain's failures

	// Where the bot is
	const map_grid* m_grid = nullptr;
	std::string m_map_name;
	tile_pos m_pos;

	// The task
	task_kind m_kind = task_kind::none;
	task_status m_status = task_status::none;
	std::string m_failure;
	std::vector<tile_pos> m_goals;   // walk: one tile; door: the doorway's source tiles
	tile_filter m_detour_avoid;      // walk: tiles a wrong turn never goes by (the caller's danger zones); cleared with each task
	bool m_quiet_unreachable = false;   // walk: a goal cut off over the terrain is no warning (HH-0774); cleared with each task
	bool m_quiet_failure = false;       // the failure was a quiet_unreachable walk's cut-off goal: logged at debug level
	std::string m_dest_map;          // door only
	std::uint32_t m_landing_region = 0;   // a door onto this map (go_through_map_door): the region it lands in; 0 for another map
	door_phase m_door_phase = door_phase::walking;
	std::vector<tile_pos> m_path;    // steps still to take, the next first
	std::size_t m_path_next = 0;
	std::vector<hazard_zone> m_hazards;   // the hostile units' zones (set_hazards); kept across tasks and maps until the next set
	bool m_path_shuns_hazards = false;    // m_path was clear of m_hazards when planned: a unit stepping onto it calls for a new plan
	std::vector<danger_zone> m_route_dangers;   // set_route_dangers; cleared on another map
	route_shun_rules m_route_rules;
	std::uint32_t m_route_version = 0;    // a fingerprint of m_route_dangers: changes with them
	std::uint32_t m_failure_version = 0;  // and of the lasting ones alone (sightings left out): what a remembered failure is keyed by
	std::size_t m_round_plain_steps = 0;  // the shortest way's length when the way round was planned ...
	int m_round_steps_at = 0;             // ... and the steps confirmed then: a replan round the same zones keeps to the same stretch
	bool m_round_failed = false;          // this task found no way round its route dangers: walk plain, search no more; cleared with each task
	std::vector<danger_zone> m_round_zones;   // the zones this task rounds, worked out for m_round_version ...
	std::optional<std::uint32_t> m_round_version;   // ... (nullopt: not yet this task)
	bool m_path_rounded = false;          // m_path goes round m_round_zones: a replan searches round them alone while they stand
	int m_round_tier = 0;                 // the plan_round_tiers tier this task's zones came from: the kinds it dropped stay dropped
	struct round_failure
	{
		std::string map;
		tile_pos goal;
		std::uint32_t version = 0;
		bot_time until_ms = 0;
		int tier = -1;   // -1 no way round (walk plain); else the plan_round_tiers tier that rounded
	};
	std::vector<round_failure> m_round_failures;   // goals with no way round (walked plain) or a tier that rounded, till until_ms
	std::size_t m_round_searches = 0;
	bool m_failed_by_hazard = false;      // failed_by_hazard(); cleared with each task
	bool m_fail_without_first_step = false;   // fail_without_first_step(); cleared with each task
	bool m_steps_held = false;            // hold_steps(); cleared when the task ends or a new one starts
	std::uint32_t m_task_serial = 0;
	bot_time m_task_started_ms = 0;
	bot_time m_phase_since_ms = 0;
	bot_time m_retry_at_ms = 0;   // no-path retry
	int m_failed_plans = 0;
	int m_consecutive_rejects = 0;
	int m_consecutive_too_fast = 0;
	motion_stats m_task_stats;
	motion_stats m_total_stats;

	// The request in flight
	bool m_pending = false;
	motion_kind m_pending_kind = motion_kind::step;
	std::uint16_t m_pending_seq = 0;
	tile_pos m_pending_target;
	int m_pending_dir = 0;
	gait m_pending_gait = gait::walk;   // a step's gait
	int m_dir = 5;   // facing: south until a step or swing turns it
	bot_time m_pending_sent_ms = 0;
	std::chrono::steady_clock::time_point m_pending_sent_at;   // the same moment at the clock's own resolution, for the reply-time figures (HH-0716)
	std::uint16_t m_next_seq = 1;
	std::optional<precast_state> m_precast_sent;   // the precast out, until its confirm opens m_precast
	std::optional<precast_state> m_precast;
	std::optional<bot_time> m_last_attack_ms;   // the last swing or release (the server's release gate)

	// A teleport asked for (auth sent) and not yet answered by init data, a refusal or a timeout; outlives a cancelled task
	bool m_teleport_in_flight = false;
	bot_time m_teleport_since_ms = 0;
	std::optional<bot_time> m_teleport_approved_ms;
	bot_time m_next_step_ms = 0;
	bot_time m_last_action_ms = 0;
};

} // namespace hb::bot_host
