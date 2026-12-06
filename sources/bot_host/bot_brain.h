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

/// <summary>A bot's brain: lives as long as the run, across its sessions; the scheduler asks it for the next task.</summary>
/// <tags>brain, planner, knowledge</tags>
/// <remarks>B1 knows two goals: wander (the placeholder behaviour) and logout (when the scheduler sends the bot home). Each choice is
/// one line on the brain log when brain.decision_log is set. The brain file is read at login, written once the character is known
/// (its build may have been inferred), every save_interval while online, and at logout. The build comes from the file, else from an
/// existing character's stats, else from the personality.</remarks>
class bot_brain
{
public:
	static constexpr bot_time save_interval_ms = 5 * 60 * 1000;

	bot_brain(std::string account, int account_number, const bot_config& config, const game_data& data, std::filesystem::path knowledge_dir);

	/// <summary>Before a login: reads the brain file (a fresh start when it is missing or corrupt) and counts a session.</summary>
	void on_login();
	/// <summary>Every tick while the session is in the game: the first time the character is known, settles the build and logs the
	/// character; then saves the brain file when it is due.</summary>
	void update(const bot_session& session, bot_time now);
	/// <summary>When the session ended (logged out or failed): logs the character and writes the brain file.</summary>
	void on_logout(const bot_session& session, bot_time now);

	/// <summary>The next task, logged as a decision: logout when leaving, else wander.</summary>
	std::unique_ptr<bot_task> next_task(task_context& context, bool leaving);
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

	const bot_config& m_config;
	const game_data& m_data;
	std::filesystem::path m_knowledge_dir;
	bot_knowledge m_knowledge;
	bool m_character_known = false;
	std::optional<bot_time> m_play_mark_ms;     // play time is added to the knowledge up to here
	bot_time m_next_save_ms = 0;
	std::optional<std::uint64_t> m_start_exp;
};

} // namespace hb::bot_host
