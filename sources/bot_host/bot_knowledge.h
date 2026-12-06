// bot_knowledge.h: what a bot is and what it has learned (HH-0663): its personality and build, dealt from its account number and
// brain.seed, and its knowledge file game/server/bots/brains/<account>.json, kept across sessions and runs.

#pragma once

#include "bot_config.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>How a bot spends its stat points (HH-0655 plan section 4); chosen once, since stats cannot be reset.</summary>
/// <tags>brain, build, stats</tags>
enum class build_kind : std::uint8_t
{
	warrior,   // STR, DEX, VIT: melee
	mage,      // INT, MAG, a little VIT: spells
};

std::string_view build_name(build_kind build);
std::optional<build_kind> parse_build(std::string_view name);

/// <summary>The six stats in the order the creation and level-up packets carry them.</summary>
/// <tags>stats, creation</tags>
struct stat_block
{
	int str = 0;
	int vit = 0;
	int dex = 0;
	int intel = 0;
	int mag = 0;
	int chr = 0;

	int total() const { return str + vit + dex + intel + mag + chr; }
	bool operator==(const stat_block&) const = default;
};

/// <summary>The build an existing character's stats show: a mage when INT + MAG beats STR + DEX, else a warrior.</summary>
/// <tags>brain, build, inference</tags>
build_kind infer_build(const stat_block& stats);

/// <summary>The creation stats for a build: every stat at base, then the points one at a time to the stat furthest below its share of
/// the build's ratio (warrior STR:DEX:VIT 4:3:3, mage INT:MAG:VIT 4:4:2), never past base + max_creation_stat; points the build's stats
/// cannot take go to the others. The total is always base * 6 + points, what the server expects (login_server.cpp).</summary>
/// <tags>brain, build, character creation</tags>
/// <remarks>Each result infers back to its own build (infer_build). Points above 6 * max_creation_stat cannot be placed; the caller
/// refuses such rules first.</remarks>
stat_block creation_stats(build_kind build, int base, int max_creation_stat, int points);

/// <summary>A bot's character traits, each drawn once in its bots.json range; together with the build they steer every choice.</summary>
/// <tags>brain, personality</tags>
/// <remarks>Dealt by from_seed() from (account number, brain.seed) through a fixed mixer, never std::hash or the std distributions,
/// so an account gets the same personality on every run and on Windows and Linux alike.</remarks>
struct personality
{
	build_kind build = build_kind::warrior;
	double caution = 0.5;
	double sociability = 0.5;
	double chattiness = 0.3;
	double greed = 0.5;
	double curiosity = 0.3;
	double session_minutes = 90.0;
	double pause_scale = 1.0;

	static personality from_seed(int account_number, const brain_settings& settings);
	bool operator==(const personality&) const = default;
	/// <summary>One line for the logs: build and traits.</summary>
	std::string describe() const;
};

/// <summary>What a bot learned about one hunting spot (filled from HH-0655 B7; empty until then).</summary>
/// <tags>brain, knowledge, hunting spot</tags>
struct spot_stats
{
	std::string map;
	int cell_x = 0;
	int cell_y = 0;
	double seconds = 0.0;
	double kills = 0.0;
	double exp = 0.0;
	double deaths = 0.0;
	double damage_taken = 0.0;
	double potions_used = 0.0;
};

/// <summary>What a bot learned about one monster type (filled from B2).</summary>
/// <tags>brain, knowledge, monster</tags>
struct monster_stats
{
	int config_id = 0;
	double damage_per_hit = 0.0;
	double swings_to_kill = 0.0;
	double exp_seen = 0.0;
	int samples = 0;
};

/// <summary>One death and where it happened (filled from B4).</summary>
/// <tags>brain, knowledge, death</tags>
struct death_record
{
	std::string map;
	int x = 0;
	int y = 0;
	std::string killer;
	int level = 0;
	double play_seconds = 0.0;   // the bot's play time when it died: danger decays over play, not wall time
};

/// <summary>One bot's brain file: build, personality, play totals and its learned records, versioned.</summary>
/// <tags>brain, knowledge, persistence</tags>
/// <remarks>Written whole to &lt;account&gt;.json.tmp and renamed over &lt;account&gt;.json, so a crash leaves the old file or the new
/// one. A missing file starts fresh; one that does not parse, or has another version, is renamed to .corrupt (a report candidate) and
/// the bot starts fresh. The personality is dealt again on every load (bots.json may have changed its ranges); the build once chosen
/// stays, because the character's stats were spent by it.</remarks>
class bot_knowledge
{
public:
	static constexpr int file_version = 1;

	bot_knowledge(std::string account, int account_number, const brain_settings& settings);

	/// <summary>Reads the bot's file from dir; false when it started fresh (missing or corrupt, logged).</summary>
	bool load(const std::filesystem::path& dir);
	/// <summary>Writes the file to dir through a temporary file; false (logged) when it could not.</summary>
	bool save(const std::filesystem::path& dir) const;

	const std::string& account() const { return m_account; }
	const personality& traits() const { return m_traits; }
	/// <summary>The build the bot plays: the one recorded, else its personality's until a character shows otherwise.</summary>
	build_kind build() const { return m_build.value_or(m_traits.build); }
	bool build_known() const { return m_build.has_value(); }
	void set_build(build_kind build) { m_build = build; }

	int sessions() const { return m_sessions; }
	double play_seconds() const { return m_play_seconds; }
	void begin_session() { ++m_sessions; }
	void add_play_seconds(double seconds) { m_play_seconds += seconds; }
	/// <summary>The character as it was last seen, written to the file for whoever reads it.</summary>
	void note_character(const std::string& name, int level, std::uint32_t exp, const std::string& map);

	std::vector<spot_stats>& spots() { return m_spots; }
	std::vector<monster_stats>& monsters() { return m_monsters; }
	/// <summary>What it learned of a monster type; nullptr when it never killed one.</summary>
	const monster_stats* monster(int config_id) const;
	/// <summary>Folds one kill into the monster's record (created on its first kill): swings it took and the average damage of the
	/// hits it took, as moving averages that weigh the last ten kills most.</summary>
	void learn_kill(int config_id, int swings, double damage_per_hit_taken, bool was_hit);
	std::vector<death_record>& deaths() { return m_deaths; }

private:
	std::filesystem::path file_in(const std::filesystem::path& dir) const;
	void reset();

	std::string m_account;
	personality m_traits;
	std::optional<build_kind> m_build;
	int m_sessions = 0;
	double m_play_seconds = 0.0;
	std::string m_character;
	int m_level = 0;
	std::uint32_t m_exp = 0;
	std::string m_map;
	std::vector<spot_stats> m_spots;
	std::vector<monster_stats> m_monsters;
	std::vector<death_record> m_deaths;
};

} // namespace hb::bot_host
