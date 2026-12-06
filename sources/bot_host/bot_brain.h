// bot_brain.h: one bot's brain (HH-0655, B1 skeleton): its knowledge and personality, what it decides to do next, and its brain file
// kept up to date while it plays.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_knowledge.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>

namespace hb::bot_host
{

class bot_session;
class bot_task;
class game_data;
struct task_context;

/// <summary>What the bot's hunts came to this session, for the progress CSV and the logs.</summary>
/// <tags>brain, hunt, statistics</tags>
struct hunt_counters
{
	int kills = 0;
	int items = 0;            // items picked up from its own kills
	int courtesy_skips = 0;   // monsters left because a player had them
	int items_left = 0;       // own drops judge_item left on the ground
};

/// <summary>A bot's brain: lives as long as the run, across its sessions; the scheduler asks it for the next task.</summary>
/// <tags>brain, planner, knowledge</tags>
/// <remarks>Goals: hunt (B2, on the starter maps, at a spot chosen by bot_planner choose_spot), wander (now and then, more for a
/// sociable bot, never twice running), civil right (B3: join the home town at level 5, make_civil_right) and logout (when the scheduler
/// sends the bot home). Stat points are spent beside the tasks (update_stats). Each choice is one line on the brain log
/// when brain.decision_log is set. The brain file is read at login, written once the character is known (its build may have been
/// inferred), every save_interval while online, and at logout. The build comes from the file, else from an existing character's
/// stats, else from the personality.</remarks>
class bot_brain
{
public:
	static constexpr bot_time save_interval_ms = 5 * 60 * 1000;
	static constexpr bot_time no_spot_warning_ms = 10 * 60 * 1000;

	bot_brain(std::string account, int account_number, const bot_config& config, const game_data& data, std::filesystem::path knowledge_dir);

	/// <summary>Before a login: reads the brain file (a fresh start when it is missing or corrupt) and counts a session.</summary>
	void on_login();
	/// <summary>Every tick while the session is in the game: the first time the character is known, settles the build and logs the
	/// character; then saves the brain file when it is due.</summary>
	void update(const bot_session& session, bot_time now);
	/// <summary>When the session ended (logged out or failed): logs the character and writes the brain file.</summary>
	void on_logout(const bot_session& session, bot_time now);

	/// <summary>The next task, logged as a decision: logout when leaving, else a hunt (or now and then a wander).</summary>
	std::unique_ptr<bot_task> next_task(task_context& context, bool leaving);

	/// <summary>A kill of its own: counted, and folded into what it knows of the monster.</summary>
	void note_kill(int config_id, int swings, int damage_taken, int hits_taken);
	void note_items(int picked_up, int left);
	void note_courtesy() { ++m_counters.courtesy_skips; }
	const hunt_counters& counters() const { return m_counters; }
	/// <summary>The short wander a bot does after a fault dropped its task (HH-0663 isolation), logged as a decision.</summary>
	std::unique_ptr<bot_task> recovery_task(task_context& context, bot_time duration_ms);

	/// <summary>Every tick in the game (HH-0665): spends level-up points by the stat plan, a batch at a time, the way a player opens the
	/// stat window after a level-up or a login; then follows the request until the stats show it, a refusal or a timeout.</summary>
	/// <remarks>
	/// - When: a batch is due spend_after_level_up_ms after a level-up, spend_after_login_ms when it finds points waiting (a login, the
	///   older bots' backlog), spend_between_batches_ms after a batch the pool outlasted; each stretched by the pause trait. Due while it
	///   fights (fighting), is dead or was hit in the last quiet_after_hit_ms, it waits, but never past max_unspent_ms.
	/// - What: batch_points of the pool, allocate_points by the plan, within the server's max_stat_value; one LevelUpSettings.
	/// - The answer: taken when the stats equal the stats before plus the batch (SettingSuccess alone is not proof: angelic pendants send
	///   it too, item_manager.cpp); refused on SettingFailed or no change within stat_answer_timeout_ms, then it backs off, and after
	///   max_stat_refusals in a session spends nothing more until the next (a report candidate).
	/// </remarks>
	void update_stats(bot_session& session, bool fighting, bot_time now);
	/// <summary>A citizenship request refused or unanswered (civil_right_task): counted in the brain file, logged as a report candidate,
	/// and no new request before a back-off of citizenship_backoff_s doubling with each refusal in a row (at most a day).</summary>
	void note_citizenship_refused(const task_context& context, std::string_view why);
	/// <summary>A city hall trip that could not be made: no new one this session for trip_backoff_ms.</summary>
	void note_citizenship_trip_failed(std::string_view why);

	static constexpr bot_time spend_after_level_up_min_ms = 4000;
	static constexpr bot_time spend_after_level_up_max_ms = 40000;
	static constexpr bot_time spend_after_login_min_ms = 15000;
	static constexpr bot_time spend_after_login_max_ms = 90000;
	static constexpr bot_time spend_between_batches_min_ms = 4000;
	static constexpr bot_time spend_between_batches_max_ms = 15000;
	static constexpr bot_time quiet_after_hit_ms = 8000;
	static constexpr bot_time max_unspent_ms = 6 * 60 * 1000;
	static constexpr bot_time stat_answer_timeout_ms = 10000;
	static constexpr bot_time stat_refusal_backoff_ms = 60000;
	static constexpr int max_stat_refusals = 3;
	static constexpr std::int64_t citizenship_backoff_s = 10 * 60;
	static constexpr std::int64_t citizenship_backoff_max_s = 24 * 60 * 60;
	static constexpr bot_time trip_backoff_ms = 10 * 60 * 1000;
	static constexpr int traveller_soon_level = 15;   // from here a traveller goes to join at its next choice (exp stops at 19)

	/// <summary>The build creation spends by: the file's, else the personality's.</summary>
	build_kind build() const { return m_knowledge.build(); }
	const bot_knowledge& knowledge() const { return m_knowledge; }
	/// <summary>The character's total exp when it was first known this session (for exp per hour); nullopt before.</summary>
	std::optional<std::uint64_t> session_start_exp() const { return m_start_exp; }

private:
	void on_character_known(const bot_session& session, bot_time now);
	void note(const bot_session& session, bot_time now);
	/// <summary>One line on the brain log: the goal scores of a choice (the chosen first) and the bot's state.</summary>
	void log_decision(const task_context& context, std::string_view scores) const;
	/// <summary>A hunt at the spot choose_spot picks, on the maps the bot's side may hunt (maps_for_side); nullptr (logged) when no spot
	/// is reachable. note joins the decision line (why no city hall trip).</summary>
	std::unique_ptr<bot_task> make_hunt(task_context& context, double wander_score, std::string_view note);
	/// <summary>A city hall trip when the bot would join (wants_citizenship), is not backing off, and the draw says now: a traveller near
	/// the level 19 cap always goes, one already in its home town or farm mostly, any other often. nullptr otherwise; note says why
	/// for the decision line.</summary>
	std::unique_ptr<bot_task> make_civil_right(task_context& context, std::string& note);
	/// <summary>The stat plan of the bot's build: the file's, else a new one (logged).</summary>
	const stat_plan& settle_plan();
	/// <summary>Records the citizenship the character shows, once it differs from the file's: logged, and the file saved at once.</summary>
	void record_citizenship(const bot_session& session);
	/// <summary>Follows a stat request out: taken, refused or timed out.</summary>
	void follow_stat_request(const bot_session& session, bot_time now);
	/// <summary>Sends the next batch by the plan; logged.</summary>
	void send_stat_batch(bot_session& session, bot_time now);
	/// <summary>A delay low..high stretched by the pause trait.</summary>
	bot_time paced(bot_time low, bot_time high);

	/// <summary>A stat request out: what it added and the character before it.</summary>
	struct stat_request
	{
		stat_block added;
		stat_block before;
		int failed_before = 0;
		bot_time sent_ms = 0;
	};

	const bot_config& m_config;
	const game_data& m_data;
	std::filesystem::path m_knowledge_dir;
	bot_knowledge m_knowledge;
	bool m_character_known = false;
	std::optional<bot_time> m_play_mark_ms;     // play time is added to the knowledge up to here
	bot_time m_next_save_ms = 0;
	std::optional<std::uint64_t> m_start_exp;
	hunt_counters m_counters;
	bool m_last_was_wander = false;
	bot_time m_next_no_spot_warning_ms = 0;

	// Stat spending and citizenship (HH-0665); reset at each login, the brain outlives its sessions
	int m_account_number = 0;
	std::mt19937 m_random;
	std::optional<stat_request> m_stat_request;
	std::optional<bot_time> m_spend_at_ms;        // when the next batch is due
	std::optional<bot_time> m_unspent_since_ms;   // when the pool was first seen with points
	int m_seen_level = 0;
	bool m_was_traveller = false;                 // the character was a traveller when it became known this session
	bool m_odd_location_warned = false;           // the "neither NONE nor a town" line was logged this session
	int m_stat_refusals = 0;                      // this session
	bot_time m_civil_trip_after_ms = 0;           // no city hall trip before this (a failed trip)
};

} // namespace hb::bot_host
