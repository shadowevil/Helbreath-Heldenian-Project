// bot_tasks.h: what a bot does while it is in the game: one task at a time (wander until HH-0655's behaviours), and the walk into a
// building that ends its visit (d-149).

#pragma once

#include "bot_config.h"
#include "bot_navigator.h"
#include "bot_routes.h"
#include "bot_session.h"
#include "bot_survival.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

class bot_brain;

/// <summary>What a task works with: its bot's session, the world, the settings, the bot's home town, its brain and the game's rules.</summary>
/// <tags>bot task, context</tags>
struct task_context
{
	bot_session& session;
	const navigation_world& world;
	const bot_config& config;
	const std::string& home_town;   // lowercase town map (aresden or elvine)
	std::mt19937& random;
	bot_brain& brain;
	const game_data& data;
};

/// <summary>How a task's tick ended.</summary>
enum class task_result : std::uint8_t
{
	running,
	finished,
	failed,   // failure() says why
};

/// <summary>One thing a bot does in the game, run one tick at a time while its session is in_game.</summary>
/// <tags>bot task, behaviour, scheduler</tags>
/// <remarks>A task gives the navigator its walks and doors and reads its status. request_stop() asks it to end at its next safe point
/// (a leaving bot finishes its task first, d-149); a task that cannot stop early just finishes as it would. While the bot is dead the
/// task should wait, and after a restart (session().deaths() moved) plan again from where the bot now is. Bots should look like
/// players (user, 2026-12-06): vary every timing and choice, never inside the server's real-client limits.</remarks>
class bot_task
{
public:
	virtual ~bot_task() = default;

	virtual std::string_view name() const = 0;
	/// <summary>Where in its work the task is, for the logs (a fault report names it).</summary>
	virtual std::string_view phase_name() const = 0;
	virtual task_result update(task_context& context, bot_time now) = 0;
	/// <summary>Whether a hit now should hand the bot back to this task (to answer it), during the session's logout wait too, instead
	/// of only restarting the wait.</summary>
	virtual bool answers_hit(const bot_session& /*session*/, bot_time /*now*/) const { return false; }
	/// <summary>Whether a hostile unit's zone pressing the bot during the session's logout wait should hand it back to this task to step
	/// out first (HH-0695).</summary>
	virtual bool leaves_hazard(const bot_session& /*session*/) const { return false; }
	/// <summary>Whether the bot is in a fight now (closing in, swinging, looting): a player spends no stat points then (HH-0665).</summary>
	virtual bool busy_fighting() const { return false; }
	/// <summary>Whether the task has a request out whose answer it waits for (an errand's sale, purchase or withdrawal): no exploit probe
	/// starts then, so the answer cannot land in a probe's read-back window (HH-0761).</summary>
	virtual bool awaiting_reply() const { return false; }
	/// <summary>The task is dropped before it ended (an escape takes over, a fault, the session ended): it books what it has open
	/// (HH-0669: a hunt's visit; losing_fight, an escape took over, is a bad end). Never sends anything.</summary>
	virtual void abandon(task_context& /*context*/, bot_time /*now*/, bool /*losing_fight*/) {}
	void request_stop() { m_stop_requested = true; }
	const std::string& failure() const { return m_failure; }

protected:
	bool m_stop_requested = false;
	std::string m_failure;
};

/// <summary>The larger of the x and y distances: the steps between two tiles, diagonals counted as one.</summary>
int chebyshev(tile_pos a, tile_pos b);
/// <summary>A random whole number in [low, high]; low when high is below it.</summary>
int random_between(std::mt19937& random, int low, int high);
/// <summary>True with the given probability.</summary>
bool chance(std::mt19937& random, double probability);
/// <summary>One of the items at random; the list must not be empty.</summary>
template <typename item_type>
const item_type& pick_one(std::mt19937& random, const std::vector<item_type>& items)
{
	return items[static_cast<std::size_t>(random_between(random, 0, static_cast<int>(items.size()) - 1))];
}
/// <summary>Whether a bot standing on from could walk to tile and stand there: walkable, no door tile, nobody on it, no path
/// failed to reach it lately (navigator::goal_failed_recently), same region.</summary>
bool standable(const map_grid& grid, const navigator& nav, tile_pos from, tile_pos tile);

/// <summary>Whether a monster next to the bot swung at it within memory_ms (escape.attacker_memory_ms; hunt_task::attacks_me over the
/// NPCs in view).</summary>
bool monster_attacks_me(const bot_session& session, bot_time now, bot_time memory_ms);

/// <summary>Whether any NPC in view hit the bot at self within memory_ms (HH-0694): one next to it that swung at its tile, or one from any
/// range whose attack entry named its tile (hit_me_lately), a shot from afar included.</summary>
bool npc_hits_me(const world_view& view, tile_pos self, bot_time now, bot_time memory_ms);

/// <summary>Answers a monster that hits a bot on a walking task (HH-0665: wander_task, civil_right_task; modelled on logout_task's HH-0664
/// answer, which keeps its own and shares only monster_attacks_me): when HP fell since the
/// last check and something attacks it (under_attack: a monster next to it, or any NPC that hit it from range within
/// escape.attacker_memory_ms, HH-0693), the walk is cancelled and a defence (hunt_task::defend) runs: it fights back when
/// the attacker is prey it can beat, else walks away from it (a ranged attacker, a war unit or one too strong is only walked away
/// from). At most max_answers a task, so a bot never stands under attack for long.</summary>
/// <tags>bot task, defence, hit</tags>
class hit_answer
{
public:
	enum class result : std::uint8_t
	{
		none,        // nothing to answer: the task goes on
		defending,   // a defence runs: the task waits
		done,        // a defence just ended: the task starts again from where the bot stands
	};

	/// <summary>Takes the HP now as the baseline (at the task's start).</summary>
	void reset(const bot_session& session);
	/// <summary>Runs or starts a defence; call every tick the bot is alive. A death drops a running defence. A defence it starts walks
	/// nowhere walk_bounds refuses (an escape's later flight legs, HH-0712); cornered (an escape with no flight leg, HH-0712 part 2), it
	/// fights what hits it whatever the odds (hunt_task::defend) and is not counted against max_answers (the escape bounds it by
	/// escape_limit_ms).</summary>
	result update(task_context& context, std::string_view task, bot_time now, const leg_bounds& walk_bounds = {}, bool cornered = false);
	bool active() const { return m_defence != nullptr; }
	/// <summary>Whether a cornered defence runs now.</summary>
	bool cornered() const { return m_defence != nullptr && m_cornered; }

private:
	static constexpr int max_answers = 12;

	std::unique_ptr<bot_task> m_defence;
	bool m_cornered = false;
	int m_checked_hp = 0;
	int m_seen_deaths = 0;
	int m_answers = 0;
};

/// <summary>The listed logout buildings of a town (bots.json logout.town_buildings), lowercase, barracks never; empty when the town has none.</summary>
/// <tags>logout, buildings</tags>
std::vector<std::string> town_buildings(const bot_config& config, std::string_view town);

/// <summary>The task a bot in the game takes next (the scheduler asks when it has none): the brain decides (bot_brain::next_task).</summary>
/// <tags>bot task, behaviour selection</tags>
std::unique_ptr<bot_task> choose_task(task_context& context, bool leaving);

/// <summary>The placeholder behaviour: goes to the home town, then walks about it with pauses between legs, for a random time from
/// bots.json's wander section. A leg goes near a listed building's entrance, near another player, or to a random tile (weighted);
/// some legs stop part way for a moment; some pauses run long. A stop request ends it when the current leg (or door) is over. A monster
/// that hits it is answered first (hit_answer), then it walks on.</summary>
/// <tags>bot task, wander</tags>
class wander_task : public bot_task
{
public:
	/// <summary>A wander of a random length from bots.json, or of duration_ms when given (the 60 s after a fault).</summary>
	explicit wander_task(task_context& context, std::optional<bot_time> duration_ms = std::nullopt);

	std::string_view name() const override { return "wander"; }
	std::string_view phase_name() const override;
	task_result update(task_context& context, bot_time now) override;
	bool busy_fighting() const override { return m_hits.active(); }

private:
	enum class phase : std::uint8_t
	{
		starting,
		travel,   // to the home town
		pause,
		leg,
	};

	/// <summary>Goes (back) to the home town, forgetting the current leg.</summary>
	void travel_home(const std::string& town);

	task_result update_travel(task_context& context, bot_time now);
	task_result update_pause(task_context& context, bot_time now);
	task_result update_leg(task_context& context, bot_time now);
	void start_leg(task_context& context, bot_time now);
	/// <summary>Stands for a while: usually pause_min..pause_max seconds, sometimes long; short is a stop mid-leg.</summary>
	void pause(task_context& context, bot_time now, bool short_stop = false);
	/// <summary>Where the next leg goes; nullopt when no tile was found.</summary>
	std::optional<tile_pos> pick_leg_tile(task_context& context) const;
	std::optional<tile_pos> tile_near_building(task_context& context, const map_grid& grid, tile_pos from) const;
	std::optional<tile_pos> tile_near_player(task_context& context, const map_grid& grid, tile_pos from) const;
	std::optional<tile_pos> random_tile(task_context& context, const map_grid& grid, tile_pos from) const;

	phase m_phase = phase::starting;
	route_walker m_route;
	bot_time m_duration_ms = 0;
	bot_time m_end_ms = 0;
	bot_time m_pause_until_ms = 0;
	std::optional<tile_pos> m_resume;            // the current leg's goal, kept so a leg stopped part way carries on to it
	std::optional<bot_time> m_stop_at_ms;   // when the current leg stops part way
	int m_seen_deaths = 0;
	int m_leg_failures = 0;   // in a row
	int m_legs = 0;
	hit_answer m_hits;
};

/// <summary>The end of a visit (d-149): to a listed building of the home town (the farm's count), through its door, a few steps in off
/// the door strip, then the session's logout (untouched for the idle time, again after any HP drop).</summary>
/// <tags>bot task, logout, building</tags>
/// <remarks>Buildings are entered from their parent maps (the town, its farm). On a parent map the bot goes to the nearest building by
/// path, now and then another not much farther (players differ); elsewhere it first travels to the parent map with the shortest
/// route. A building whose door fails (no path, refused, timeout) is struck off and the next tried; after max_building_failures, or
/// past task_timeout_seconds, the bot logs out where it stands and the line is a report candidate. A bot already inside a listed
/// building stays there. A death (or a death during the wait, which cancels the logout) starts again from the respawn map without
/// counting as a building failure. A hit on the way or during the wait (the population hands it back, answers_hit) by an NPC, next to
/// it or from range (HH-0694), is answered first (HH-0664): a defence (hunt_task::defend) fights back at the attacker when it can beat it, else walks away from it, then the
/// task starts again from where the bot is; at most max_hit_answers times a visit, so it never stands still under attack for long.
/// It never starts the logout's wait inside a hostile unit's zone (HH-0695, step_out_first). The task never finishes by itself: the session ends.</remarks>
class logout_task : public bot_task
{
public:
	explicit logout_task(task_context& context);

	std::string_view name() const override { return "logout"; }
	std::string_view phase_name() const override;
	task_result update(task_context& context, bot_time now) override;
	/// <summary>Any NPC hit it within escape.attacker_memory_ms, next to it or from range (HH-0694), and it has answers left this visit
	/// (poison spends none).</summary>
	bool answers_hit(const bot_session& session, bot_time now) const override
	{
		const navigator& nav = session.navigation();
		return m_hit_answers < max_hit_answers && npc_hits_me(nav.view(), nav.position(), now, m_attacker_memory_ms);
	}
	/// <summary>A hostile unit's zone presses it during the wait, and it has answers left this visit (step_out_first spends one).</summary>
	bool leaves_hazard(const bot_session& session) const override;
	bool busy_fighting() const override { return m_defence != nullptr; }

private:
	enum class phase : std::uint8_t
	{
		starting,
		travel,       // to a parent map
		door,         // through the chosen building's door
		walk_off,     // a few steps in from the door strip
		poison_wait,  // inside, waiting for the poison to pass: the client refuses a logout while poisoned (HH-0666); bounded by the timeout
		logging_out,  // the session is standing out its idle time
	};

	/// <summary>Starts (again) from wherever the bot is: stays in a listed building, picks one on this map, else travels to a parent map.</summary>
	void begin(task_context& context, bot_time now);
	void update_travel(task_context& context, bot_time now);
	void update_door(task_context& context, bot_time now);
	void update_walk_off(task_context& context);
	/// <summary>The listed buildings not struck off whose door is on map.</summary>
	std::vector<std::string> buildings_on(task_context& context, const std::string& map) const;
	/// <summary>The map with a listed building's door the bot reaches by the shortest route (the town and its neighbours are looked at).</summary>
	std::optional<std::string> nearest_parent_map(task_context& context) const;
	/// <summary>Chooses a building on the bot's map by path length and starts through its door; falls back when none can be walked to.</summary>
	void choose_building(task_context& context, bot_time now);
	void building_failed(task_context& context, bot_time now, const std::string& why);
	void start_walk_off(task_context& context);
	/// <summary>Whether a hostile unit's zone presses the bot (HH-0695): then a defence walks it out first and the logout starts over from
	/// where that ends, spending one of the max_hit_answers, so a bot that cannot get out still logs out in the end.</summary>
	bool step_out_first(task_context& context);
	void settle(task_context& context);
	/// <summary>Logs out where the bot stands: a report candidate.</summary>
	void fall_back(task_context& context, const std::string& why);
	/// <summary>Whether HP fell since the last check (the check moves on).</summary>
	bool hit_since_check(const task_context& context);
	/// <summary>Stops whatever it was doing and starts a defence against what hits it.</summary>
	void answer_hit(task_context& context);

	static constexpr int max_hit_answers = 12;

	phase m_phase = phase::starting;
	route_walker m_route;
	std::vector<std::string> m_listed;   // the home town's buildings
	std::set<std::string> m_struck;      // buildings that failed on this visit
	std::string m_target;                // the building being walked to
	int m_failures = 0;
	int m_seen_deaths = 0;
	std::optional<bot_time> m_started_ms;   // when the walk to a building began (again after a death)
	int m_checked_hp = 0;
	std::unique_ptr<bot_task> m_defence;    // answering a hit; the logout goes on after it
	int m_hit_answers = 0;
	bot_time m_attacker_memory_ms = 0;      // escape.attacker_memory_ms, for answers_hit (no context there)
	int m_closing_buffer = 0;               // hazard.closing_buffer_tiles, for leaves_hazard (no context there)
};

} // namespace hb::bot_host
