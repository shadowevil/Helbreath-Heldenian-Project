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
/// sociable bot, never twice running) and logout (when the scheduler sends the bot home). Each choice is one line on the brain log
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
	/// <summary>A hunt at the spot choose_spot picks; nullptr (logged) when no spot is reachable.</summary>
	std::unique_ptr<bot_task> make_hunt(task_context& context, double wander_score);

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
};

} // namespace hb::bot_host
