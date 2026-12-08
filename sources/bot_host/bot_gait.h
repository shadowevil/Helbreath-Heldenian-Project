// bot_gait.h: run or walk, one step at a time (HH-0675, d-171): bots run as players do and walk only where a player would, and
// the goals no path reached, so a walk is not asked for again and again.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_map.h"
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>Why a bot is going somewhere: decides where it walks instead of running.</summary>
/// <tags>movement, running, gait</tags>
enum class travel_pace : std::uint8_t
{
	travel,     // getting somewhere: runs
	arrive,     // into a door or up to a shop counter: runs, then walks the last step or two
	approach,   // to a tile next to a target: walks the last tile or two, so a short shuffle walks all the way
	stroll,     // idling about town or looking round a room: by the bot's stroll chance its last stroll_walk_max_tiles steps are walked
	sneak,      // creeping up or keeping out of sight: walks (no task hides yet)
	flee,       // getting away: runs even into the stamina reserve, and while invisible
};

/// <summary>A step's motion.</summary>
enum class gait : std::uint8_t
{
	walk,   // CommandMotion Move
	run,    // CommandMotion Run: 1 SP a step
};

/// <summary>"walk" or "run", for the logs.</summary>
std::string_view gait_name(gait value);
/// <summary>"travel", "arrive", ... for the logs.</summary>
std::string_view pace_name(travel_pace pace);

/// <summary>What the server last said about the body: stamina and the two states that change a step.</summary>
/// <tags>movement, stamina, frozen, invisibility</tags>
struct gait_body
{
	int sp = 0;
	int max_sp = 0;           // 0 when not known yet
	bool invisible = false;   // MagicEffectOn Invisibility
	bool frozen = false;      // MagicEffectOn Ice: every step is slower (action_timing.h)
};

/// <summary>One bot's running habits, drawn once from bots.json's movement ranges.</summary>
/// <tags>movement, running, personality</tags>
/// <remarks>Dealt from (account number, brain.seed) through the brain's fixed mixer on a stream of its own, so the personality traits
/// are not re-dealt. Caution leans the stop share up its range by run_stop_caution_weight: a cautious bot keeps more stamina back for
/// a flight.</remarks>
struct gait_profile
{
	double stop_sp_share = 0.15;
	double resume_sp_share = 0.45;
	double stroll_walk_chance = 0.4;

	static gait_profile from_seed(int account_number, int seed, double caution, const movement_settings& settings);
	/// <summary>One line for the logs.</summary>
	std::string describe() const;
};

/// <summary>Chooses each step's gait for one bot (the default ranges, HH-0718 d-190: it runs until its SP is gone, with no tired pause and
/// no walked last steps; the keys below stay tunable): run, unless the bot is out of stamina, invisible, sneaking, tired (below its stop
/// share, until it is back over its resume share), on the end of a walked stroll, or on the last steps of an arrival or approach. A
/// flight runs on any stamina, the reserve included, invisible or not.</summary>
/// <tags>movement, running, stamina, hysteresis</tags>
/// <remarks>At 0 SP the server walks a run (action_pipeline.cpp handle_motion), so the bot sends a walk and paces it as one.</remarks>
class gait_chooser
{
public:
	gait_chooser(const movement_settings& settings, const gait_profile& profile, std::uint32_t seed);

	/// <summary>A new walk or door task: draws how many of its last steps are walked and, for a stroll, whether it is walked at all.</summary>
	void start_task(travel_pace pace);
	/// <summary>The gait of the next step, steps_left steps (this one included) from the goal; updates the tired state from body.</summary>
	gait choose(const gait_body& body, std::size_t steps_left);

	travel_pace pace() const { return m_pace; }
	/// <summary>Below the stop share and not yet back over the resume share.</summary>
	bool tired() const { return m_tired; }
	const gait_profile& profile() const { return m_profile; }

private:
	void update_tired(const gait_body& body);

	count_range m_arrive_walk_steps;
	count_range m_approach_walk_tiles;
	int m_stroll_walk_max_tiles = 0;
	gait_profile m_profile;
	std::mt19937 m_random;
	travel_pace m_pace = travel_pace::travel;
	int m_walk_last = 0;        // this task's walked last steps
	bool m_stroll_walked = false;
	bool m_tired = false;
};

/// <summary>Goal tiles no path reached lately, per map: a walk to one is refused until its time runs out, so callers pick another.</summary>
/// <tags>movement, pathfinding, unreachable goal</tags>
/// <remarks>Bounded: past max_entries the entry closest to running out goes first.</remarks>
class failed_goals
{
public:
	explicit failed_goals(bot_time memory_ms) : m_memory_ms(memory_ms) {}

	/// <summary>Remembers that no path reached tile on map (a no-op when the memory time is 0).</summary>
	void remember(const std::string& map, tile_pos tile, bot_time now);
	/// <summary>Whether tile on map failed within the memory time.</summary>
	bool contains(const std::string& map, tile_pos tile, bot_time now) const;
	std::size_t size() const { return m_entries.size(); }

	static constexpr std::size_t max_entries = 64;   // fixed: a memory bound, not a behaviour

private:
	struct entry
	{
		std::string map;
		tile_pos tile;
		bot_time until_ms = 0;
	};

	bot_time m_memory_ms;
	std::vector<entry> m_entries;
};

} // namespace hb::bot_host
