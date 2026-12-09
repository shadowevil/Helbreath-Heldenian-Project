// bot_population.h: the many-bot scheduler (HH-0654, d-149): the online target follows a sine wave, bots log in to meet it, and bots
// over it finish their task and log out inside a building of their home town.

#pragma once

#include "bot_brain.h"
#include "bot_config.h"
#include "bot_exploit.h"
#include "bot_reports.h"
#include "bot_session.h"
#include "bot_shared.h"
#include "bot_tasks.h"
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace hb::bot_host
{

/// <summary>The online target over time: midpoint + amplitude * sin(2 pi t / period) + jitter, held to [min, max] (d-149).</summary>
/// <tags>population, sine wave, jitter</tags>
/// <remarks>midpoint and amplitude come from min and max, so the wave spans them; t is minutes since the start plus phase_minutes.
/// The jitter is a fraction of the amplitude drawn once a minute and held for that minute, so the target does not flicker.</remarks>
class population_wave
{
public:
	population_wave(const population_settings& settings, std::mt19937 random);

	/// <summary>The target elapsed_ms after the start.</summary>
	int target(bot_time elapsed_ms);

private:
	population_settings m_settings;
	std::mt19937 m_random;
	std::int64_t m_jitter_minute = -1;
	double m_jitter = 0.0;
};

/// <summary>The batch currently open under population.login_batch_size (HH-0717): when its first login happened and how many have.</summary>
/// <tags>population, logins, batches</tags>
struct login_batch
{
	bot_time started_ms = 0;
	int count = 0;   // 0: no batch is open
};

/// <summary>Records a login at login_ms in the batch and returns the earliest time the next login may happen (HH-0717).</summary>
/// <tags>population, logins, batches, schedule</tags>
/// <remarks>Pure apart from the batch it updates. A login at or past started_ms + login_batch_minutes (or the first) opens a new batch, so
/// 3 every 5 minutes with spacing s logs in at 0, s, 2s, 5:00, 5:00+s, ... when the target keeps asking. Inside a batch the next login is
/// spacing_factor times the spacing away (the caller draws 0.5 to 1.5 so the bots do not arrive like clockwork; 1.0 is exact), never past
/// the next batch's start; the last login of a batch waits for the next batch's start. Needs login_batch_size above 0.</remarks>
bot_time record_batch_login(const population_settings& settings, login_batch& batch, bot_time login_ms, double spacing_factor);

/// <summary>One bot account the population can log in: its session while it is online and the task it is on.</summary>
/// <tags>population, bot, agent</tags>
struct bot_agent
{
	int number = 0;
	std::string home_town;              // derived from the number: odd aresden, even elvine
	std::mt19937 random;                // seeded per run, so each login wanders differently
	std::unique_ptr<bot_brain> brain;   // lives for the run, across sessions
	std::unique_ptr<bot_session> session;
	std::unique_ptr<bot_task> task;
	std::deque<bot_time> faults;        // exceptions caught in its update over the last hour (HH-0663 isolation)
	bool recovering = false;            // a fault dropped its task: the next one is a short wander
	bool fault_logout = false;          // too many faults: logged out where it stands, asked again if a death cancels it
	bool benched = false;               // too many faults: kept out until its last fault is an hour old
	std::optional<bot_time> next_fault_ms;   // --inject-fault (Debug builds): when the next injected exception is thrown
	bool leaving = false;               // chosen to leave: the current task ends, then the logout task runs
	bool logout_assigned = false;
	std::optional<bot_time> online_since_ms;   // set once the session is in the game
	std::optional<bot_time> leave_at_ms;       // the drain's staggered moment for this bot to start leaving
	std::optional<bot_time> next_task_at_ms;   // backing off after a failed task until then
	bot_time available_at_ms = 0;              // when it may log in again (0: from the start)
	int consecutive_failures = 0;              // failed sessions in a row
	int task_failures = 0;                     // failed tasks in a row, this session
	std::optional<std::chrono::steady_clock::time_point> last_update_at;     // this session's previous in-game update (HH-0716 update gap)
	std::optional<std::chrono::steady_clock::time_point> last_decision_at;   // this session's previous decision (HH-0716 decision gap)
	finder_role finder = finder_role::none;    // an exploit finder's role (HH-0757); none for a regular bot
	bool finder_rejected = false;              // its character did not fit a role it held: never a finder again this run
	bool finder_checked = false;               // this session's character was checked against its role
	std::unique_ptr<probe_runner> probes;      // a finder's probes, for the run
};

/// <summary>Runs every bot of the population on the main thread, one update() per tick.</summary>
/// <tags>population, scheduler, logins, logouts, csv</tags>
/// <remarks>Counting: a bot logging in or in the game and not leaving is "active"; bots log in while active is below the target (at
/// most logins_per_minute, spaced 0.5 to 1.5 times the even spacing so they do not arrive like clockwork) and are chosen to leave
/// while it is above, one every 1 to 6 s, at random among the three longest online (players do not leave in lockstep). A leaving bot still
/// counts as online until it closes. Once a minute a CSV row goes to logs/population_&lt;start&gt;.csv. drain() sets the target to
/// zero and gives every bot its own moment to leave within a minute; force_logout() logs every bot out where it stands. A task that
/// fails is retried after a growing pause; after max_task_failures in a row the bot is sent home (one report-candidate line).
/// Every bot's update runs inside a try/catch (HH-0663): an exception logs the bot, task and phase as a report candidate, drops the
/// task and gives the bot a 60 s wander; a third in an hour logs that bot out where it stands, and one more while it logs out closes
/// its session. The other bots never notice. Every 10 minutes a row per online bot goes to logs/progress_&lt;start&gt;.csv.
/// It owns the faction pools of shared learning (HH-0699, bot_shared.h) when shared.enabled: loaded here, saved when changed every
/// shared.save_seconds and once by finish_shared() at the end of the run. With population.login_batch_size above 0 the logins come in
/// batches instead (record_batch_login), for the ramp and for refills alike, and logins_per_minute is not used.</remarks>
class bot_population
{
public:
	/// <summary>shared_dir: where the faction pool files go (bots.json shared.dir, resolved).</summary>
	bot_population(const session_context& context, const std::filesystem::path& log_dir, const std::filesystem::path& shared_dir);
	/// <summary>Takes its locator back from the report book.</summary>
	~bot_population();
	bot_population(const bot_population&) = delete;
	bot_population& operator=(const bot_population&) = delete;

	/// <summary>The faction pools; nullptr when shared.enabled is off.</summary>
	shared_store* shared() { return m_shared.get(); }
	/// <summary>Saves every pool this host holds and lets its locks go (the end of the run).</summary>
	void finish_shared();

#ifndef NDEBUG
	/// <summary>Debug builds: makes the bot with this account number throw from its update 20 s into each session and every 70 s after
	/// (--inject-fault), to show the isolation at work.</summary>
	void inject_faults(int number) { m_fault_bot = number; }
#endif

	/// <summary>One tick: every session and task, then the force (if any), the logins and leaves for the target, and the CSV row when due.</summary>
	void update();

	/// <summary>Every bot leaves through a building, each starting at a random moment within the next minute; no more logins.</summary>
	void drain(const std::string& why);
	bool draining() const { return m_draining; }
	/// <summary>From now on, every tick, logs every bot out where it stands (logins in flight are abandoned).</summary>
	void force_logout();
	bool forced() const { return m_forced; }
	/// <summary>Whether no bot has a session any more.</summary>
	bool empty() const;
	/// <summary>When drain() was called (bot clock).</summary>
	bot_time drain_started_ms() const { return m_drain_started_ms; }

	/// <summary>The run's totals, for the log at the end.</summary>
	void log_summary() const;

private:
	/// <summary>Where the bot playing account is, for a report (bot_reports.h); nullopt for an account not in this population.</summary>
	std::optional<report_where> locate(std::string_view account) const;

	struct counts
	{
		int logging_in = 0;
		int in_game = 0;     // in the game or standing out the logout, leaving or not
		int leaving = 0;
		int online() const { return logging_in + in_game; }
		int active() const { return logging_in + in_game - leaving; }
	};

	/// <summary>One bot's tick inside the isolation: run_agent, and on_agent_fault for anything it throws.</summary>
	void update_agent(bot_agent& agent, bot_time now);
	void run_agent(bot_agent& agent, bot_time now);
	/// <summary>Counts a decision (a task given to the bot) and the gap since its previous one in the host's performance figures.</summary>
	static void note_decision(bot_agent& agent);
	/// <summary>Handles a caught exception; if the handling throws as well, the session is dropped with no more bookkeeping.
	/// Nothing a bot throws gets past this.</summary>
	void on_agent_fault(bot_agent& agent, bot_time now, const std::string& what);
	void handle_agent_fault(bot_agent& agent, bot_time now, const std::string& what);
	/// <summary>Puts the bot out of the rotation until its last fault is fault_window_ms old, when it has
	/// faults_before_logout faults in the window.</summary>
	void bench_if_faulty(bot_agent& agent, bot_time now);
	/// <summary>Drops the session and resets its per-session state; cannot throw.</summary>
	static void clear_session(bot_agent& agent) noexcept;
	/// <summary>Drops the agent's task, letting it book what it has open first (bot_task::abandon); cannot throw (a throw is logged).
	/// losing_fight: an escape takes over.</summary>
	void drop_task(bot_agent& agent, bot_time now, bool losing_fight = false) noexcept;
#ifndef NDEBUG
	/// <summary>Throws when --inject-fault names this bot and its moment has come (Debug builds only).</summary>
	void maybe_inject_fault(bot_agent& agent, bot_time now);
#endif
	void on_session_end(bot_agent& agent, bot_time now);
	/// <summary>Counts the failure, sets the back-off, and sends the bot home after max_task_failures in a row.</summary>
	void on_task_failed(bot_agent& agent, bot_time now);
	/// <summary>The online bots; held_out skips the finders the wave does not count (exploit.keep_online).</summary>
	counts count(bool held_out = false) const;
	void schedule(bot_time now, int target, const counts& now_counts);
	/// <summary>The agent of account number (one of the population's: accounts.start onward).</summary>
	bot_agent& agent_of(int number);
	/// <summary>Whether the agent is a finder held online outside the wave (exploit.enabled and keep_online, HH-0757).</summary>
	bool held_online(const bot_agent& agent) const;
	/// <summary>Gives the agent a finder role (and its runner), or takes it away with none.</summary>
	void assign_finder(bot_agent& agent, finder_role role);
	/// <summary>Once per session, when the character is known: a finder whose side does not fit its role loses it for the run and the next
	/// account in the pick's order takes it (finder_role_fits, next_finder); the new split is logged.</summary>
	void check_finder(bot_agent& agent, const bot_session& session);
	/// <summary>A finder's probe tick (HH-0757): nothing unless the session's gate is open; an error line once per run when the server did not
	/// allow probes.</summary>
	void run_probes(bot_agent& agent, bot_session& session, bot_time now);
	/// <summary>A finder's pairing tick (HH-0779, bot_exploit_pairing.h): offers it to the pairing (available only where the server allows
	/// probes and while it neither fights, leaves, waits for an answer or a relog, nor runs a probe of its own), narrows its runner to its
	/// pair's probe, and drops its task once its pair has let it go.</summary>
	void pair_finder(bot_agent& agent, bot_session& session, bool fighting, bool awaiting, bot_time now);
	/// <summary>The finders by role, for the log.</summary>
	std::string finder_split() const;
	bool may_log_in(bot_time now);
	void log_in(bot_agent& agent, bot_time now);
	void choose_leaver(bot_time now);
	void write_csv_row(bot_time now, int target, const counts& now_counts);
	/// <summary>A progress row per online bot whose character is known: level, exp, exp per hour, gold, map, deaths, build, and its
	/// hunting (task, kills and kills per hour, items picked up and left, courtesy skips, swings, pickups, too_fast refusals, combat mode,
	/// bag slots used).</summary>
	void write_progress_rows(bot_time now);

	const session_context& m_context;
	std::optional<population_wave> m_wave;     // set in the constructor, once its engine is seeded
	std::unique_ptr<shared_store> m_shared;    // before the agents, so it outlives the brains that will point at it (HH-0699)
	std::vector<std::unique_ptr<bot_agent>> m_agents;
	finder_pick m_finders;                     // the exploit finders' pick (HH-0757); empty when exploit.enabled is off
	std::optional<probe_board> m_probe_board;  // shared by every finder's runner; set when exploit.enabled is on
	bool m_probe_gate_logged = false;          // the run's one "the server did not allow probes" line was written
	invite_board m_invites;                    // party invites by target, shared by every bot (HH-0670)
	std::mt19937 m_random;
	std::deque<bot_time> m_login_times;        // logins of the last minute
	login_batch m_login_batch;                 // the open batch when population.login_batch_size is on (HH-0717)
	bot_time m_next_login_ms = 0;         // the spacing to the next login, drawn afresh each time
	bot_time m_next_leave_ms = 0;         // likewise for choosing the next bot to leave
	bot_time m_started_ms = 0;
	std::optional<std::chrono::steady_clock::time_point> m_last_update_start;   // the previous update() began then (HH-0716)
	bot_time m_next_csv_ms = 0;
	int m_csv_minute = 0;
	std::ofstream m_csv;
	std::ofstream m_progress;
	bot_time m_next_progress_ms = 0;
	std::optional<int> m_fault_bot;            // --inject-fault's account number (set only in Debug builds)
	bool m_draining = false;
	bool m_forced = false;
	bot_time m_drain_started_ms = 0;
	int m_last_target = 0;

	// Totals
	int m_logins = 0;
	int m_entered = 0;
	std::map<std::string, int> m_logouts_inside;    // listed building -> logouts
	std::map<std::string, int> m_logouts_outside;   // any other map -> logouts
	int m_abandoned = 0;                            // logins stopped before the game
	std::map<std::string, int> m_failures;          // session failure reason -> count
	std::map<std::string, int> m_task_failures;     // task name: reason -> count
	int m_deaths = 0;
};

} // namespace hb::bot_host
