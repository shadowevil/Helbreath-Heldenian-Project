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

	int rejected_total() const;
	/// <summary>"too_fast 1, blocked_entity 2" for the reasons that occurred; "none" when nothing was refused.</summary>
	std::string rejected_text() const;
};

/// <summary>Movement settings from bots.json.</summary>
struct navigator_settings
{
	std::uint32_t step_interval_ms = 560;     // walk slide time; never below the honest minimum (action_timing.h, 532 ms)
	std::uint32_t task_timeout_ms = 300000;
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
	std::uint32_t last_action_ms() const { return m_last_action_ms; }

	/// <summary>ResponseInitData: the bot is on a map (after login or a teleport).</summary>
	void on_init_data(const char* data, std::size_t size);
	/// <summary>ResponseMotion: a reply to a CommandMotion.</summary>
	void on_motion_reply(const char* data, std::size_t size);
	void on_teleport_approved();
	void on_teleport_rejected(int reason);
	/// <summary>EntityUpdates and DynamicObject go straight to the view.</summary>
	world_view& view() { return m_view; }

	/// <summary>Runs the task: sends the next step, the teleport, and checks the timeouts.</summary>
	void update(std::uint32_t now);

private:
	enum class task_kind : std::uint8_t
	{
		none,
		walk,
		door,
	};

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
	void step(std::uint32_t now);
	bool plan(std::uint32_t now);
	void send_step(std::uint32_t now, tile_pos next);
	void send_teleport_auth(std::uint32_t now);
	void send_teleport(std::uint32_t now);
	void on_move_confirm(const char* data, std::size_t size, std::uint32_t now);
	void on_motion_reject(const char* data, std::size_t size, std::uint32_t now);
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
	std::uint32_t m_task_started_ms = 0;
	std::uint32_t m_phase_since_ms = 0;
	std::uint32_t m_retry_at_ms = 0;   // no-path retry
	int m_failed_plans = 0;
	int m_consecutive_rejects = 0;
	int m_consecutive_too_fast = 0;
	motion_stats m_task_stats;
	motion_stats m_total_stats;

	// The request in flight
	bool m_pending = false;
	std::uint16_t m_pending_seq = 0;
	tile_pos m_pending_target;
	std::uint32_t m_pending_sent_ms = 0;
	std::uint16_t m_next_seq = 1;

	// A teleport asked for (auth sent) and not yet answered by init data, a refusal or a timeout; outlives a cancelled task
	bool m_teleport_in_flight = false;
	std::uint32_t m_teleport_since_ms = 0;
	std::uint32_t m_next_step_ms = 0;
	std::uint32_t m_last_action_ms = 0;
};

} // namespace hb::bot_host
