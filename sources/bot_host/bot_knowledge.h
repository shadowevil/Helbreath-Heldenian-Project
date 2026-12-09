// bot_knowledge.h: what a bot is and what it has learned (HH-0663): its personality and build, dealt from its account number and
// brain.seed, and its knowledge file game/server/bots/brains/<account>.json, kept across sessions and runs. HH-0665 adds the stat plan,
// what it spent and the citizenship.

#pragma once

#include "bot_config.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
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

	static constexpr int count = 6;
	/// <summary>The stats as members, in packet order: str, vit, dex, intel, mag, chr.</summary>
	static constexpr std::array<int stat_block::*, count> fields{&stat_block::str, &stat_block::vit, &stat_block::dex, &stat_block::intel,
		&stat_block::mag, &stat_block::chr};

	int total() const { return str + vit + dex + intel + mag + chr; }
	/// <summary>A stat by its packet-order index (0 str .. 5 chr).</summary>
	int value(int index) const { return this->*fields[static_cast<std::size_t>(index)]; }
	int& value(int index) { return this->*fields[static_cast<std::size_t>(index)]; }
	stat_block operator+(const stat_block& other) const;
	bool operator==(const stat_block&) const = default;
	/// <summary>"str 14 vit 13 dex 13 int 10 mag 10 chr 10".</summary>
	std::string describe() const;
};

/// <summary>The short name of a stat by its packet-order index: str, vit, dex, int, mag, chr; "?" outside 0..5.</summary>
std::string_view stat_name(int index);
/// <summary>The packet-order index of a stat's short name; nullopt for any other text.</summary>
std::optional<int> parse_stat(std::string_view name);

/// <summary>One milestone of a stat plan: raise a stat to a value (the STR a weapon needs, the INT a spell needs).</summary>
/// <tags>brain, build, stats</tags>
struct stat_goal
{
	int stat = 0;    // packet-order index
	int value = 0;
	bool operator==(const stat_goal&) const = default;
};

/// <summary>How a bot spends its level-up points (HH-0665): a share for each stat and the milestones it chases first, chosen once from
/// its build and personality and kept in its brain file, as the points it spent cannot be taken back.</summary>
/// <tags>brain, build, stats, stat plan</tags>
/// <remarks>Made by make_stat_plan, spent by allocate_points (bot_stat_plan.h). A weight of 0 is a stat the plan leaves alone until
/// every planned stat is at the server's cap.</remarks>
struct stat_plan
{
	static constexpr int current_version = 1;

	int version = current_version;
	build_kind build = build_kind::warrior;
	stat_block weights;             // each stat's share, not its value
	std::vector<stat_goal> goals;   // in the order they are chased

	bool operator==(const stat_plan&) const = default;
	/// <summary>One line for the logs: build, the weights as STR:VIT:DEX:INT:MAG:CHR and the milestones.</summary>
	std::string describe() const;
};

/// <summary>What the plan has spent: the points by stat and the requests the server took or refused, across sessions.</summary>
/// <tags>brain, stats, stat plan, persistence</tags>
struct stat_progress
{
	stat_block spent;   // points added by the plan's requests, by stat
	int batches = 0;    // requests the server took
	int refused = 0;    // requests it refused or never answered
	bool operator==(const stat_progress&) const = default;
};

/// <summary>The bot's citizenship as it knows it (HH-0665): the town it joined and when, and its refused requests with the time it may
/// ask again.</summary>
/// <tags>brain, citizenship, persistence</tags>
struct citizenship_record
{
	std::string location;            // the character's location once a citizen (aresden, elvine, a hunter mode); empty before
	int joined_level = 0;            // 0: found a citizen already, the level it joined at is not known
	std::int64_t joined_unix = 0;
	int refusals = 0;                // refused or unanswered requests in a row
	std::int64_t retry_after_unix = 0;   // no request before this (system clock seconds)
	bool operator==(const citizenship_record&) const = default;
};

/// <summary>What the bot's town errands came to over its life (HH-0667), in the brain file as "errands"; a file without it starts at 0.</summary>
/// <tags>brain, errands, persistence</tags>
struct errand_record
{
	int errands = 0;                  // errands finished
	std::int64_t sold_gold = 0;       // gold the shops paid
	std::int64_t spent_gold = 0;      // gold spent on purchases and repairs
	std::int64_t banked_gold = 0;     // gold deposited less gold withdrawn
	std::int64_t last_unix = 0;       // when the last errand ended (system clock seconds)
	bool operator==(const errand_record&) const = default;
};

/// <summary>splitmix64: a fixed, portable 64-bit mixer (the same numbers on every compiler); advances state.</summary>
std::uint64_t next_mix(std::uint64_t& state);
/// <summary>A number in [0, 1) from the mixer's top 53 bits.</summary>
double next_unit(std::uint64_t& state);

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
	double intelligence = 1.0;   // HH-0688: drawn after every older trait, so adding it dealt none of them anew; 1 makes no deliberate mistake
	double aggression = 0.5;     // HH-0672: drawn after intelligence, for the same reason; how readily it picks a fight with a player
	bool road_stamina_potions = false;   // HH-0718 (d-190): drawn last; drinks a revitalizing potion on a long road when its SP runs low

	static personality from_seed(int account_number, const brain_settings& settings);
	bool operator==(const personality&) const = default;
	/// <summary>One line for the logs: build and traits.</summary>
	std::string describe() const;
};

/// <summary>What a bot measured at one hunting spot (HH-0669): time there, the exp, kills, deaths and potions it came to, faded past
/// travel.learn_window_seconds (bot_spots.h learn_visit), and the visits made. cell_x, cell_y: the spot's corner (a spawn area's, or a
/// random map's cell).</summary>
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
	int visits = 0;                // an optional key: older files read 0
	std::int64_t last_unix = 0;    // the last visit's end (system clock), for whoever reads the file
	double bad_ends = 0.0;         // visits that ended in a death, a flight or a drop, faded with the rest; an optional key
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

/// <summary>One death and where it happened (HH-0666): spot choice and target scores weigh it, less as play time passes
/// (bot_survival.h death memory).</summary>
/// <tags>brain, knowledge, death</tags>
struct death_record
{
	std::string map;
	int x = 0;
	int y = 0;
	std::string killer;          // the Killed notify's NPC key (npc.giant_ant.name) or a player's name
	int level = 0;
	double play_seconds = 0.0;   // the bot's play time when it died: danger decays over play, not wall time
	int killer_config = -1;      // the killer's npc_configs id; -1 a player or not known
	std::int64_t unix_time = 0;  // when it died (system clock), for whoever reads the file
	bool operator==(const death_record&) const = default;
};

/// <summary>What a bot remembers of one player it fought (HH-0672): the attacks it took from them, its deaths to them and its kills of
/// them, each faded by e every pvp.grudge_memory_hours of play since play_seconds (bot_pvp.h fade_grudge), like the death memory.</summary>
/// <tags>brain, knowledge, pvp, grudge</tags>
struct grudge_record
{
	std::string name;            // the player's character name as the server shows it
	double attacks = 0.0;        // fights they started on it
	double kills = 0.0;          // its deaths to them
	double wins = 0.0;           // its kills of them
	double play_seconds = 0.0;   // the bot's play time when the counts above were last faded
	std::int64_t unix_time = 0;  // the last event (system clock), for whoever reads the file
	bool operator==(const grudge_record&) const = default;
};

/// <summary>One bot's brain file: build, personality, play totals and its learned records, versioned.</summary>
/// <tags>brain, knowledge, persistence</tags>
/// <remarks>Written whole to &lt;account&gt;.json.tmp and renamed over &lt;account&gt;.json, so a crash leaves the old file or the new
/// one. A missing file starts fresh; one that does not parse, or has another version, is renamed to .corrupt (a report candidate) and
/// the bot starts fresh. The personality is dealt again on every load (bots.json may have changed its ranges); the build once chosen
/// stays, because the character's stats were spent by it; so does the stat plan. The stat plan, its progress and the citizenship are
/// optional keys: an older file without them still loads (file_version is unchanged).</remarks>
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
	const std::vector<spot_stats>& spots() const { return m_spots; }
	std::vector<monster_stats>& monsters() { return m_monsters; }
	/// <summary>What it learned of a monster type; nullptr when it never killed one.</summary>
	const monster_stats* monster(int config_id) const;
	/// <summary>Folds one kill into the monster's record (created on its first kill): swings it took and the average damage of the
	/// hits it took, as moving averages that weigh the last ten kills most. A kill by spell (swings 0, by_spell) teaches the hits taken
	/// only: casts and swings take different times (HH-0668).</summary>
	void learn_kill(int config_id, int swings, double damage_per_hit_taken, bool was_hit, bool by_spell = false);
	std::vector<death_record>& deaths() { return m_deaths; }
	const std::vector<death_record>& deaths() const { return m_deaths; }

	/// <summary>The stat plan once chosen (HH-0665); nullopt before the first, or when the file had none.</summary>
	const std::optional<stat_plan>& plan() const { return m_plan; }
	void set_plan(stat_plan plan) { m_plan = std::move(plan); }
	stat_progress& progress() { return m_progress; }
	const stat_progress& progress() const { return m_progress; }
	citizenship_record& citizenship() { return m_citizenship; }
	const citizenship_record& citizenship() const { return m_citizenship; }
	errand_record& errands() { return m_errands; }
	const errand_record& errands() const { return m_errands; }
	/// <summary>The players it fought (HH-0672), in the brain file as "grudges"; a file without it starts with none.</summary>
	std::vector<grudge_record>& grudges() { return m_grudges; }
	const std::vector<grudge_record>& grudges() const { return m_grudges; }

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
	std::optional<stat_plan> m_plan;
	stat_progress m_progress;
	citizenship_record m_citizenship;
	errand_record m_errands;
	std::vector<grudge_record> m_grudges;
};

} // namespace hb::bot_host
