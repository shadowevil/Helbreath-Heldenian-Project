// bot_navigator.h: walking and doors for one bot: tasks (walk to a tile, go through a door) run against the server's motion and
// teleport protocol.

#pragma once

#include "bot_map.h"
#include "bot_path.h"
#include "bot_world_db.h"
#include "bot_world_view.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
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
	int steps_sent = 0;
	int steps_confirmed = 0;
	std::array<int, 8> rejected{};   // by hb::shared::action::motion_reject reason (0..7)
	int stale_replies = 0;          // replies to a request no longer waited on (after a timeout)
	int plans = 0;                  // A* searches that found a path
	int teleports = 0;
	int swings_sent = 0;            // Attack motions
	int pickups_sent = 0;           // GetItem motions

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

/// <summary>Movement settings from bots.json.</summary>
struct navigator_settings
{
	bot_time step_interval_ms = 560;     // walk slide time; never below the honest minimum (action_timing.h, 532 ms)
	bot_time task_timeout_ms = 300000;
};

/// <summary>The world the navigators plan on, and the one path finder they share (its search buffers are a map's size; every
/// session runs on the main thread, so one is enough).</summary>
struct navigation_world
{
	map_cache& maps;
	const world_data& world;
	path_finder& finder;
};

/// <summary>One bot's position, its view of the map, and the walk or door task it is running.</summary>
/// <tags>navigation, walking, teleport, a star, motion</tags>
/// <remarks>Protocol (research HH-0653, verified in source):
///   - A step is CommandMotion Move from the tile the bot stands on; one request is in flight at a time and the next is sent no sooner
///     than step_interval_ms after the previous one (the server charges a walk 505 ms and lets the budget run at most 1 s ahead,
///     action_state.h). Every reject carries the server's tile, which the bot adopts; blocked tiles are marked and the path re-planned;
///     too_fast waits wait_ms (at least 600 ms).
///   - A door: walk onto a source tile of a map_teleport_locations row leading to the destination, send RequestTeleportAuth, and 150 ms
///     after TeleportApproved send RequestTeleport (Confirm). The server answers with ResponseInitData: on the destination map the task
///     is done; on the same map (a declined teleport) it failed. The bot never moves between the auth and the teleport (the approval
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

	navigator(const navigation_world& world, const navigator_settings& settings, std::string owner, send_function send);

	/// <summary>Starts walking to (x, y) on map, replacing any task. False (and failed) when the bot is not on that map or the tile cannot
	/// be reached over the terrain; false while a teleport is in flight (a running door task is left as it is).</summary>
	bool walk_to(const std::string& map, int x, int y);

	/// <summary>Starts walking to the nearest door of the current map that leads to dest_map, then through it. False (and failed) when
	/// this map has no reachable one; false while a teleport is in flight (a running door task is left as it is).</summary>
	bool go_through_door(const std::string& dest_map);

	/// <summary>Stops the running task (failed, "cancelled"); a step or teleport already sent is still answered, and busy() says so.</summary>
	void cancel();

	/// <summary>Swings once (CommandMotion Attack, attack_type 1, the plain swing) at the NPC or player target_id standing on target,
	/// from the bot's tile and facing it; a running walk is cancelled first. The next motion waits at least interval_ms, never less than
	/// the bare swing time (calc::swing_time(0), 624 ms). Sent only when nothing is in flight and the last motion's time has passed.</summary>
	motion_result attack(std::uint16_t target_id, tile_pos target, bot_time interval_ms);

	/// <summary>Picks up the top item of the bot's own tile (CommandMotion GetItem) facing as it last moved; a running walk is
	/// cancelled first. The next motion waits at least interval_ms, never less than the GetItem animation (4 frames of 75 ms).</summary>
	motion_result pick_up(bot_time interval_ms);

	/// <summary>Whether a swing or pickup sent now would go out: nothing in flight and the last motion's time has passed.</summary>
	bool motion_ready(bot_time now) const;
	/// <summary>The bot's facing (1..8), as its last step or swing left it.</summary>
	int facing() const { return m_dir; }
	/// <summary>too_fast refusals since the last confirmed motion: a hunt backs off its swings on them (the server disconnects past
	/// ten in a clump), as a walk fails past max_consecutive_too_fast.</summary>
	int consecutive_too_fast() const { return m_consecutive_too_fast; }

	task_status status() const { return m_status; }
	const std::string& failure() const { return m_failure; }
	/// <summary>The counts of the current (or last) task.</summary>
	const motion_stats& task_stats() const { return m_task_stats; }
	/// <summary>The counts of every task since the session started.</summary>
	const motion_stats& total_stats() const { return m_total_stats; }

	bool on_map() const { return m_grid != nullptr; }
	const std::string& map_name() const { return m_map_name; }
	tile_pos position() const { return m_pos; }
	/// <summary>Whether a step or teleport is still waiting on the server.</summary>
	bool busy() const;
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
	bool start_task(task_kind kind);
	void log_start() const;
	/// <summary>Fails the task unless some goal is in the bot's static region; false then.</summary>
	bool check_reachable();
	void finish(task_status status, const std::string& why = {});
	void step(bot_time now);
	bool plan(bot_time now);
	void send_step(bot_time now, tile_pos next);
	/// <summary>The checks a one-off motion shares: sent is returned when it may go out (a running walk is cancelled then).</summary>
	motion_result prepare_motion(bot_time now);
	/// <summary>Records a request just sent: in flight, and the next motion no sooner than interval_ms from now.</summary>
	void note_sent(motion_kind kind, std::uint16_t seq, tile_pos target, bot_time now, bot_time interval_ms);
	void send_teleport_auth(bot_time now);
	void send_teleport(bot_time now);
	void on_move_confirm(const char* data, std::size_t size, bot_time now);
	void on_motion_reject(const char* data, std::size_t size, bot_time now);
	/// <summary>Adds one to a counter of both the task's and the session's stats.</summary>
	void count(int motion_stats::* field);
	std::string task_text() const;

	navigation_world m_world;
	navigator_settings m_settings;
	std::string m_owner;   // the account, for the log
	send_function m_send;
	world_view m_view;

	// Where the bot is
	const map_grid* m_grid = nullptr;
	std::string m_map_name;
	tile_pos m_pos;

	// The task
	task_kind m_kind = task_kind::none;
	task_status m_status = task_status::none;
	std::string m_failure;
	std::vector<tile_pos> m_goals;   // walk: one tile; door: the doorway's source tiles
	std::string m_dest_map;          // door only
	door_phase m_door_phase = door_phase::walking;
	std::vector<tile_pos> m_path;    // steps still to take, the next first
	std::size_t m_path_next = 0;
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
	int m_dir = 5;   // facing: south until a step or swing turns it
	bot_time m_pending_sent_ms = 0;
	std::uint16_t m_next_seq = 1;

	// A teleport asked for (auth sent) and not yet answered by init data, a refusal or a timeout; outlives a cancelled task
	bool m_teleport_in_flight = false;
	bot_time m_teleport_since_ms = 0;
	bot_time m_next_step_ms = 0;
	bot_time m_last_action_ms = 0;
};

} // namespace hb::bot_host
