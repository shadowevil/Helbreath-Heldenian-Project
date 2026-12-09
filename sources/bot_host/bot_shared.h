// bot_shared.h: shared learning (HH-0699, d-186; plan .claude/design/plans/hh-0699-shared-learning.md): one pool per faction of what the
// bots learned (spots, deaths, hazards, box-ins, door legs), fading on the pool's own clock, and the store that keeps each pool in
// <config>/<shared.dir>/<faction>.json. P1 is the store and the file; the bots write to it from P2 and read from it from P3.

#pragma once

#include "bot_config.h"
#include "bot_intelligence.h"
#include "bot_knowledge.h"
#include "bot_planner.h"
#include "bot_routes.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace hb::bot_host
{

/// <summary>One bot's part of a spot record, so a reader can take its own part out (nothing counted twice).</summary>
/// <tags>shared learning, spot</tags>
struct spot_reporter
{
	std::string bot;       // account name
	double seconds = 0.0;
	double exp = 0.0;
	double bad_ends = 0.0;
	double clock = 0.0;    // pool clock of its last report; the sums above are faded to it
	bool operator==(const spot_reporter&) const = default;
};

/// <summary>What the reporters folded out of a full list added up to.</summary>
/// <tags>shared learning, spot</tags>
struct spot_sums
{
	double seconds = 0.0;
	double exp = 0.0;
	double bad_ends = 0.0;
	bool operator==(const spot_sums&) const = default;
};

/// <summary>A faction's time at one hunting spot, for one level band and build.</summary>
/// <tags>shared learning, spot</tags>
/// <remarks>Every sum is faded to clock, the pool clock of the last report: its value now is sum x exp(-(now - clock) / spot memory).</remarks>
struct spot_lore
{
	std::string key;       // the spot key (bot_brain spot_view::key)
	int band = 0;          // level / shared.level_band_width
	build_kind build = build_kind::warrior;
	double seconds = 0.0;
	double exp = 0.0;
	double kills = 0.0;
	double deaths = 0.0;
	double flights = 0.0;
	double bad_ends = 0.0;
	double clock = 0.0;
	std::vector<spot_reporter> reporters;   // at most shared.max_reporters, the oldest folded into others
	spot_sums others;
	bool operator==(const spot_lore&) const = default;
};

/// <summary>A bot of the faction died here.</summary>
/// <tags>shared learning, death</tags>
struct death_lore
{
	std::string map;
	int x = 0;
	int y = 0;
	int killer_config = -1;   // the killer's npc config id, -1 when not a monster
	int band = 0;
	double clock = 0.0;
	std::string bot;
	bool operator==(const death_lore&) const = default;
};

/// <summary>A hostile unit (war unit, guard) seen here, with the true radius of its zone.</summary>
/// <tags>shared learning, hazard</tags>
struct hazard_lore
{
	std::string map;
	int x = 0;
	int y = 0;
	int config_id = 0;
	int radius = 0;
	double clock = 0.0;
	std::string bot;
	bool operator==(const hazard_lore&) const = default;
};

/// <summary>A bot of the faction was boxed in here (HH-0687) while hunting the spot.</summary>
/// <tags>shared learning, box-in</tags>
struct box_in_lore
{
	std::string map;
	int x = 0;
	int y = 0;
	std::string spot;
	double clock = 0.0;
	std::string bot;
	bool operator==(const box_in_lore&) const = default;
};

/// <summary>The time a map-to-map leg takes: from going through a door of from to standing on dest ("william:&lt;hall&gt;&gt;&lt;dest&gt;"
/// for a William teleport).</summary>
/// <tags>shared learning, route, leg</tags>
/// <remarks>mean_seconds is a moving average over about shared.leg_window_samples legs and does not fade; samples, deaths and failures
/// are faded to clock with the leg memory.</remarks>
struct leg_lore
{
	std::string from;
	std::string dest;
	double mean_seconds = 0.0;
	double samples = 0.0;
	double deaths = 0.0;
	double failures = 0.0;
	double clock = 0.0;
	bool operator==(const leg_lore&) const = default;
};

/// <summary>One finished visit to a spot, as add_visit takes it.</summary>
/// <tags>shared learning, spot</tags>
struct spot_visit
{
	double seconds = 0.0;
	double exp = 0.0;
	double kills = 0.0;
	double deaths = 0.0;
	double bad_end = 0.0;   // the visit's bad end as the bot's own record counts it (0..1)
};

/// <summary>Record counts, for logs and checks.</summary>
struct shared_counts
{
	std::size_t spots = 0;
	std::size_t deaths = 0;
	std::size_t hazards = 0;
	std::size_t box_ins = 0;
	std::size_t legs = 0;
	bool operator==(const shared_counts&) const = default;
};

/// <summary>One faction's shared learning: its records and who hunts where right now. Main thread only, like spot_catalogue.</summary>
/// <tags>shared learning, pool, fading</tags>
/// <remarks>
/// - The clock is the pool's own: seconds hosts have run, saved in the file, so downtime fades nothing. The store sets it every tick.
/// - Every record fades as exp(-(clock - record clock) / memory), each kind with its own memory from bots.json. A write fades the record
///   to now first, then adds, so old reports weigh less than new ones.
/// - prune() drops records faded under shared.min_weight, then the lowest weight past each kind's cap.
/// - Occupancy (spot key to the bots there) is live only, never saved.
/// </remarks>
class shared_pool
{
public:
	shared_pool(std::string faction, const shared_settings& settings);

	const std::string& faction() const { return m_faction; }
	double clock() const { return m_clock; }
	/// <summary>Moves the clock to seconds; it never goes back.</summary>
	void set_clock(double seconds);
	/// <summary>The level band: level / shared.level_band_width.</summary>
	int band_of(int level) const;
	/// <summary>exp(-age / memory_seconds), age = clock() - record_clock (0 when the record is newer).</summary>
	double weight(double record_clock, double memory_seconds) const;
	double spot_memory() const;
	double danger_memory() const;
	double hazard_memory() const;
	double box_in_memory() const;
	double leg_memory() const;
	/// <summary>shared.max_leg_seconds: a leg that took longer is dropped, and a death this long after a door is not the leg's.</summary>
	double max_leg_seconds() const { return m_settings.max_leg_seconds; }

	// Writes (HH-0699 P2)
	/// <summary>A finished visit: its time, exp, kills, deaths and whether it ended badly, into the spot's record for the band and build
	/// and the bot's reporter entry.</summary>
	void add_visit(const std::string& spot, int level, build_kind build, const std::string& bot, const spot_visit& visit);
	/// <summary>A flight from the spot (a route flee or an escape's bad end).</summary>
	void add_flight(const std::string& spot, int level, build_kind build, const std::string& bot);
	/// <summary>A death or box-in charged to a spot outside a visit (a death on the way out, a ring round a bot that just left): deaths and
	/// bad ends on the record and the bot's reporter entry, no time.</summary>
	void add_spot_charge(const std::string& spot, int level, build_kind build, const std::string& bot, double deaths, double bad_ends);
	void add_death(const std::string& map, int x, int y, int killer_config, int level, const std::string& bot);
	/// <summary>A sighting; the same unit (map and config) seen again within its radius refreshes the record instead of adding one.</summary>
	void add_hazard(const std::string& map, int x, int y, int config_id, int radius, const std::string& bot);
	/// <summary>A box-in; the same spot and tile again refreshes the record.</summary>
	void add_box_in(const std::string& map, int x, int y, const std::string& spot, const std::string& bot);
	/// <summary>A leg's time; dropped when over shared.max_leg_seconds.</summary>
	void add_leg(const std::string& from, const std::string& dest, double seconds);
	/// <summary>A death on the leg: deaths + 1, no time.</summary>
	void add_leg_death(const std::string& from, const std::string& dest);
	/// <summary>A failed door: failures + 1 and a sample of shared.failed_leg_seconds.</summary>
	void add_leg_failure(const std::string& from, const std::string& dest);
	/// <summary>The bot hunts the spot now (any spot it held before is let go).</summary>
	void occupy(const std::string& spot, int bot);
	void vacate(int bot);

	// Reads (HH-0699 P3, P4)
	const spot_lore* find_spot(const std::string& spot, int band, build_kind build) const;
	const leg_lore* find_leg(std::string_view from, std::string_view dest) const;
	/// <summary>The faded weights of the deaths on map within radius tiles (Chebyshev) of x, y.</summary>
	double death_weight_near(const std::string& map, int x, int y, int radius) const;
	/// <summary>The faded weights of the hazards on map whose zone (radius + extra) reaches x, y.</summary>
	double hazard_weight_near(const std::string& map, int x, int y, int extra) const;
	/// <summary>The faded weights of the box-ins at the spot.</summary>
	double box_in_weight(const std::string& spot) const;
	/// <summary>Bots hunting the spot now.</summary>
	int occupants(const std::string& spot) const;
	/// <summary>Bots hunting the spot now, not counting bot number except_bot (a reader is not its own crowd).</summary>
	int occupants(const std::string& spot, int except_bot) const;
	/// <summary>The settings the pool was made with (bots.json "shared").</summary>
	const shared_settings& settings() const { return m_settings; }
	const std::map<std::tuple<std::string, int, build_kind>, spot_lore>& spots() const { return m_spots; }
	const std::vector<death_lore>& deaths() const { return m_deaths; }
	const std::vector<hazard_lore>& hazards() const { return m_hazards; }
	const std::vector<box_in_lore>& box_ins() const { return m_box_ins; }
	const std::map<std::pair<std::string, std::string>, leg_lore>& legs() const { return m_legs; }
	shared_counts counts() const;

	// Upkeep and the file
	/// <summary>Drops records under shared.min_weight, then the lowest weights past each cap. Marks the pool changed when it dropped any.</summary>
	void prune();
	bool dirty() const { return m_dirty; }
	void mark_clean() { m_dirty = false; }
	/// <summary>Empties the records (occupancy stays, it is live).</summary>
	void clear();
	/// <summary>The file's text: {version, faction, saved_at_unix, pool_clock, spots, deaths, hazards, box_ins, legs}, compact.</summary>
	std::string to_file_text(std::int64_t saved_at_unix) const;
	/// <summary>Replaces the records and the clock with the file's; throws std::exception (the pool emptied) when the text is not a
	/// pool file of this version and faction, or holds a number that is not finite or a tile, band or radius that is not a whole number.
	/// Whole numbers are clamped (tiles 0..1023, radius 0..64, band 0..1000), record clocks to the pool clock (at most 1e10 s); an
	/// over-long reporter list is folded; the caps apply.</summary>
	void from_file_text(const std::string& text);

	static constexpr int file_version = 1;
	/// <summary>A bigger file is refused unread and never saved. A pool at the default caps measured 3.0 MB; the caps' ranges keep the
	/// largest a bots.json allows under this (checked by --brain-check).</summary>
	static constexpr std::uintmax_t max_file_bytes = 8u * 1024u * 1024u;

private:
	/// <summary>Fades the spot's sums to now and returns it, made when missing.</summary>
	spot_lore& touch_spot(const std::string& spot, int level, build_kind build);
	/// <summary>Fades the bot's reporter entry to now and returns it, made when missing (the oldest folded into others when full).</summary>
	spot_reporter& touch_reporter(spot_lore& lore, const std::string& bot);
	/// <summary>Keeps the newest keep reporters and folds the rest into others, faded from their clocks to the record's (one sort).</summary>
	void fold_reporters(spot_lore& lore, std::size_t keep) const;
	leg_lore& touch_leg(const std::string& from, const std::string& dest);
	void add_leg_sample(leg_lore& leg, double seconds);

	std::string m_faction;
	const shared_settings& m_settings;
	double m_clock = 0.0;
	bool m_dirty = false;
	std::map<std::tuple<std::string, int, build_kind>, spot_lore> m_spots;
	std::vector<death_lore> m_deaths;
	std::vector<hazard_lore> m_hazards;
	std::vector<box_in_lore> m_box_ins;
	std::map<std::pair<std::string, std::string>, leg_lore> m_legs;
	std::map<int, std::string> m_occupied;   // bot number -> the spot it hunts now (live only)
};

/// <summary>Both factions' pools and their files, owned by bot_population for a wave run (--once never makes one).</summary>
/// <tags>shared learning, persistence, lock file</tags>
/// <remarks>
/// - Files: &lt;dir&gt;/aresden.json and elvine.json, written whole to .tmp and renamed over (as bot_knowledge::save does).
/// - A file that does not parse, holds another version or faction, or is over shared_pool::max_file_bytes is moved to
///   .corrupt-&lt;unix&gt; with a report candidate, and its pool starts empty. Only a host holding the lock moves it.
/// - A file that is there but cannot be read (not a regular file, a sharing lock, an antivirus scan), or cannot be moved aside, is never
///   written over: the host lets that faction's lock go, runs the pool read-only and tries again every save_seconds. Only a good load,
///   no file at all, or a bad file moved aside makes a faction writable.
/// - Lock: &lt;faction&gt;.json.lock holds {token, started_unix, heartbeat_unix, pid}. The heartbeat is rewritten every save_seconds; a
///   lock not refreshed for lock_stale_seconds is taken over, and so is one whose process is gone, at once (process_alive, bot_platform.h;
///   HH-0744: a host the recycle killed never releases its lock). The pid check assumes the shared folder is local to one machine: never
///   point two machines' hosts at one shared.dir. A lock with no pid (written before HH-0744), or a pid that is not a whole number, is
///   judged by its heartbeat alone. A lock that cannot be opened counts as live; one that opens but does not parse is stale only when its
///   file is older than lock_stale_seconds. A host that finds a live lock runs that pool read-only (it learns in
///   memory, never writes the file) and tries again every save_seconds; on taking the lock then it reloads the file. A lock found holding
///   another token at a refresh makes the pool read-only. The lock is removed at the end, if still its own. C++20 has no exclusive
///   create, so the lock is written, renamed into place and read back; two hosts starting in the same instant can both believe they hold
///   it until the first refresh. Lock .tmp files older than lock_stale_seconds are removed at start.
/// - Time comes in from the caller (update's run seconds and unix time), so a check can run hours in an instant.
/// </remarks>
class shared_store
{
public:
	static constexpr std::array<std::string_view, 2> factions{"aresden", "elvine"};

	/// <summary>Takes each faction's lock and loads its file.</summary>
	shared_store(const shared_settings& settings, std::filesystem::path dir, std::int64_t unix_now);
	~shared_store();
	shared_store(const shared_store&) = delete;
	shared_store& operator=(const shared_store&) = delete;

	/// <summary>The faction's pool; nullptr for any other name (so a side never invents a file).</summary>
	shared_pool* pool(std::string_view faction);
	const shared_pool* pool(std::string_view faction) const;
	/// <summary>Whether the faction's file is another host's (a live lock): the pool is never saved.</summary>
	bool read_only(std::string_view faction) const;
	const std::filesystem::path& dir() const { return m_dir; }

	/// <summary>Each tick: every pool's clock to its loaded clock + run_seconds; every save_seconds the locks are refreshed (or tried
	/// again), the pools pruned and one changed pool saved (HH-0713: the one tried longest ago, so a save never stalls the tick for
	/// both files; with both changed each is saved every second upkeep). Never throws.</summary>
	void update(double run_seconds, std::int64_t unix_now);
	/// <summary>Prunes and saves every pool it holds the lock for, changed or not (the end of a run). Never throws.</summary>
	void save_all(std::int64_t unix_now);
	/// <summary>Removes the locks still its own; the destructor does it too. Never throws.</summary>
	void release();

private:
	struct faction_file
	{
		std::unique_ptr<shared_pool> pool;
		std::filesystem::path file;
		std::filesystem::path lock;
		double base_clock = 0.0;    // the clock the file held at load
		bool locked = false;        // this host holds the lock
		bool io_warned = false;     // a lock I/O failure was warned about (once, until the lock works again)
		bool load_warned = false;   // a file it could not read was warned about (once, until a load works)
		bool oversize_warned = false;   // a save over max_file_bytes was refused and reported (once, until a save works)
		bool maybe_locked = false;  // its lock was written but could not be read back: removed at the end if it carries this host's token
		std::uint64_t tried_upkeep = 0;   // the upkeep that last tried to save it (0: none yet)
	};

	/// <summary>How a try for the lock ended.</summary>
	enum class lock_attempt
	{
		taken,
		live,      // another host's live lock (or a fresh one that does not parse)
		failed,    // the lock could not be read or written (I/O)
	};

	faction_file* find(std::string_view faction);
	const faction_file* find(std::string_view faction) const;
	/// <summary>Takes the lock when there is none, or it is stale, or its own.</summary>
	lock_attempt try_lock(faction_file& entry, std::int64_t unix_now);
	/// <summary>Rewrites the lock with a new heartbeat; false (now read-only, warned) when the lock holds another token.</summary>
	bool refresh_lock(faction_file& entry, std::int64_t unix_now);
	/// <summary>Writes the lock file with this host's token through .tmp and a rename; false when that failed.</summary>
	bool write_lock(const faction_file& entry, std::int64_t unix_now) const;
	/// <summary>Removes the lock if still its own and stops writing the pool.</summary>
	void drop_lock(faction_file& entry) const;
	/// <summary>Tries for the lock and, when taken (or always with load_unlocked, at start), reads the file; a file it cannot read
	/// safely lets the lock go again. A lock I/O failure is warned about once.</summary>
	void lock_and_load(faction_file& entry, std::int64_t unix_now, bool load_unlocked);
	/// <summary>Reads the faction's file into its pool (empty when missing; moved aside when bad and the lock is ours). False when the
	/// file is there but could not be read or moved aside: this host must not write it.</summary>
	bool load(faction_file& entry, std::int64_t unix_now);
	/// <summary>Removes lock .tmp files left by a host that died mid-write (older than lock_stale_seconds).</summary>
	void remove_stale_lock_temporaries() const;
	/// <summary>Writes the pool through .tmp and a rename; false (logged, still changed) when that failed.</summary>
	bool save(faction_file& entry, std::int64_t unix_now);
	void upkeep(std::int64_t unix_now, bool every_pool);

	const shared_settings& m_settings;
	std::filesystem::path m_dir;
	std::string m_token;                  // this host's lock token: its start time and a random number
	std::int64_t m_started_unix = 0;
	double m_run_seconds = 0.0;
	double m_next_upkeep_seconds = 0.0;   // run seconds of the next refresh, prune and save
	std::uint64_t m_upkeeps = 0;          // upkeeps run so far (the final save counts as one)
	std::vector<faction_file> m_files;
};

/// <summary>The four shared mistakes a slip can make when a bot reads its pool (HH-0707, d-182): one extra wits slip draw a choice.</summary>
/// <tags>shared learning, intelligence, mistakes</tags>
struct shared_mistakes
{
	bool wrong_band = false;
	int band_shift = 0;          // bands away it reads (either side), when wrong_band
	bool lucky_report = false;   // trusts the pooled exp rate as if every reporter had agreed
	bool warning_ignored = false;   // reads no pooled danger and no hazard
	bool crowd_follow = false;   // takes a crowd for a sign of a good spot
	/// <summary>Whether any of the four mistakes is made.</summary>
	bool any() const { return wrong_band || lucky_report || warning_ignored || crowd_follow; }
	bool operator==(const shared_mistakes&) const = default;
};

/// <summary>Who reads a pool, and what it gets wrong this time.</summary>
/// <tags>shared learning, pool, reader</tags>
struct shared_reader
{
	const shared_pool* pool = nullptr;
	std::string bot;             // account name: its own reporter entry and deaths are left out
	int number = 0;              // account number: it is not its own crowd
	int level = 1;
	build_kind build = build_kind::warrior;
	double curiosity = 0.3;
	double caution = 0.5;
	shared_mistakes mistakes;
};

/// <summary>What the pool says of one spot, for one reader (read_shared_spot).</summary>
/// <tags>shared learning, spot, ranking</tags>
struct shared_spot_read
{
	double seconds = 0.0;          // others' pooled time there (faded, band weighted, the reader's own part out)
	double exp_rate = 0.0;         // their exp per hour (0 with no time)
	int reporters = 0;             // distinct others who hunted there (folded ones count as one)
	double support = 0.0;          // min(1, reporters / shared.min_support); 1 on a lucky report
	double trust = 0.0;            // shared_weight x support x (1 - curiosity x curiosity_discount); 0 under min_shared_seconds
	double effective_seconds = 0.0;   // the time the pooled rate counts as in the blend: min(seconds x trust, max_shared_seconds)
	double deaths = 0.0;           // others' deaths near the spot, faded and band weighted
	double hazards = 0.0;          // hostile units reported within their zone of the spot, faded
	double bad_ends = 0.0;         // pooled bad ends and flights, as bad ends, x the danger trust, shared_bad_end_weight and evidence
	double map_seconds = 0.0;      // HH-0772: others' pooled time on the spot's whole map, the reader's bands (shared_map_seconds)
	double evidence = 1.0;         // HH-0772: the share of the pooled bad ends counted (bad_end_evidence of map_seconds)
	double danger = 1.0;           // the score's danger factor
	int others = 0;                // other bots hunting it now
	double crowd = 1.0;            // the score's crowd factor
	bool operator==(const shared_spot_read&) const = default;
};

/// <summary>What the pool says of a spot for this reader (HH-0707): the pooled exp rate with its trust, the danger and the crowd. Pure; main
/// thread. The reader's own reporter entry is taken out of the spot's records (nothing counts twice), and its own deaths are left out (its
/// brain file has them). reach_tiles is travel.spot_reach_tiles: a death within it of the spot counts there.</summary>
/// <tags>shared learning, spot, ranking</tags>
/// <remarks>Accepted approximations: pooled flights have no reporter entry, so the reader's own cannot be taken out (they weigh shared_flight_weight of a
/// bad end); a death feeds both the near-spot danger factor and the pooled bad ends, by the plan's design; an own entry folded into others
/// (more than max_reporters reporters) cannot be subtracted.</remarks>
/// <remarks>HH-0772: the pooled bad ends count bad_end_evidence of the pooled seconds on the spot's map. map_seconds is that time when the
/// caller has it (rank_spots reads shared_map_seconds once a ranking); nullopt computes it for this one read.</remarks>
shared_spot_read read_shared_spot(const shared_reader& reader, const hunting_spot& spot, int reach_tiles,
	std::optional<double> map_seconds = std::nullopt);

/// <summary>Others' pooled seconds per map for a reader (HH-0772): every spot record of its build in its band and the bands either side
/// (neighbour_band_weight), faded to now, its own reporter entry taken out, summed by the map of the spot's key.</summary>
/// <tags>shared learning, spot, ranking</tags>
std::map<std::string, double, std::less<>> shared_map_seconds(const shared_reader& reader);

/// <summary>The share of a spot's pooled bad ends counted (HH-0772): S / (S + shared.bad_end_confidence_seconds), S the pooled seconds on its
/// map; 1 when the key is 0. A thin sample shrinks, a well-measured map keeps nearly all of its weight.</summary>
/// <tags>shared learning, spot, ranking, bad end</tags>
double bad_end_evidence(const shared_settings& settings, double map_seconds);

/// <summary>The prior with the pooled rate blended in: (prior x P + rate x S) / (P + S), P = prior_weight_seconds and S the read's
/// effective_seconds. The prior unchanged when S is 0.</summary>
/// <tags>shared learning, spot, ranking</tags>
double blend_shared_prior(double prior, const shared_spot_read& read, double prior_weight_seconds);

/// <summary>One slip draw (wits::slips) and, on a slip, the kinds: wits::count of up to 4, drawn without repeats. A wrong band is wits::grow(1,
/// max_band_shift) bands either way. Draws nothing at intelligence 1.</summary>
/// <tags>shared learning, intelligence, mistakes</tags>
shared_mistakes draw_shared_mistakes(const wits& wit, std::mt19937& random, int max_band_shift);

/// <summary>One line for each mistake made, e.g. "reads the pool 2 bands above: the wrong level band"; empty for none.</summary>
/// <tags>shared learning, intelligence, mistakes</tags>
std::vector<std::string> shared_mistake_texts(const shared_mistakes& mistakes);

/// <summary>What one door leg costs once the pool's time for it is blended in (HH-0708): the static door cost with no sample or death, else
/// (door x P + learned x n) / (P + n), P = shared.leg_prior_samples. A faded death counts as a sample of shared.failed_leg_seconds (as a failed
/// door does), so n = samples + deaths, the mean is over both, and learned = that mean / shared.leg_seconds_per_cost + the
/// share of deaths in n x shared.leg_death_cost (a rate, so a busy door is not dearer for its traffic). Rounded and never under the static door cost: learned legs only make a door dearer. Pure.</summary>
/// <tags>shared learning, route, leg</tags>
int blend_leg_cost(const shared_settings& settings, double mean_seconds, double samples, double deaths, int base);

/// <summary>The faction's learned step costs for find_map_route and map_route_cost (HH-0708): a door leg (and a William teleport, from
/// "william:&lt;hall&gt;") costs blend_leg_cost of its faded record (only the door part: the monster-map surcharge stays whole), and a map
/// passed through (not the goal) with fresh hostile-unit
/// sightings costs shared.hazard_map_cost x min(1, their faded weights) more. Empty (every step static) when the pool holds no leg and no
/// hazard. The provider reads the pool as it is and caches each map's hazards: build one for each planning, never keep it. Pure; main thread.</summary>
/// <remarks>Legs keep no reporter list (one mean, sample count, deaths and failures a door), so a bot's own legs cannot be taken out of what it
/// reads, and need not be: it keeps no leg record of its own, so each leg is counted once, in the pool.</remarks>
/// <tags>shared learning, route, leg, hazard</tags>
edge_cost_fn shared_edge_costs(const shared_pool& pool);

/// <summary>One bot's feed into its faction's pool (HH-0699 P2): what its brain and tasks saw, as the pool's records. Main thread only.</summary>
/// <tags>shared learning, pool, reporter, leg</tags>
/// <remarks>
/// - It holds the pool of the bot's faction (nullptr: every call does nothing) and the level and build the bot has now, which key a spot's
///   record. A pool change (a citizenship) lets the bot go from the old pool's occupancy first and drops the open leg.
/// - Legs: route_walker reports a door onto another map (leg_started) and how it ended (leg_arrived, leg_failed, leg_dropped when the
///   walker's door task was replaced); one leg is open at a time. A death within shared.max_leg_seconds of the door, on either map of
///   it, is the leg's (leg_died, deaths + 1, no time). A leg arriving on a map other than its dest is dropped.
/// - A William teleport is a leg of its own: from "william:&lt;hall&gt;" to the dest map, timed from the task's start.
/// </remarks>
class shared_reporter
{
public:
	shared_reporter(std::string bot, int number) : m_bot(std::move(bot)), m_number(number) {}

	/// <summary>The faction's pool for the bot now (nullptr for none); the same pool again changes nothing.</summary>
	void set_pool(shared_pool* pool);
	/// <summary>The bot's level and build now: they key the spot records it reports (level / shared.level_band_width, build).</summary>
	void set_player(int level, build_kind build);
	shared_pool* pool() const { return m_pool; }
	/// <summary>The bot's account name, for its thoughts.</summary>
	const std::string& account() const { return m_bot; }

	/// <summary>A finished visit; the bot lets the spot go.</summary>
	void visit(const std::string& spot, const spot_visit& visit);
	/// <summary>The bot ran from a fight at the spot (an escape's flight, a route flee): a flight on the record, no time, no reporter entry.</summary>
	void flight(const std::string& spot);
	/// <summary>A death or ring charged to a spot outside a visit.</summary>
	void spot_charge(const std::string& spot, double deaths, double bad_ends);
	/// <summary>The bot died at map (x, y) to killer_config (-1: no monster) at level; it lets go of its spot. Map names are kept lowercase.</summary>
	void death(const std::string& map, int x, int y, int killer_config, int level);
	/// <summary>The bot first saw a hostile unit of config_id at map (x, y), its zone radius tiles (the true radius).</summary>
	void hazard(const std::string& map, int x, int y, int config_id, int radius);
	/// <summary>The bot was ringed in at map (x, y) while hunting spot.</summary>
	void box_in(const std::string& map, int x, int y, const std::string& spot);
	/// <summary>The bot hunts the spot now.</summary>
	void occupy(const std::string& spot);
	void vacate();
	/// <summary>What this bot reads of its pool (HH-0707): its name and number (so it takes its own part out), level, build, curiosity and
	/// caution. A reader with no pool reads nothing.</summary>
	shared_reader reader(double curiosity, double caution) const;

	/// <summary>A door onto another map is taken (at now_ms of the bot's clock).</summary>
	void leg_started(const std::string& from, const std::string& dest, std::int64_t now_ms);
	/// <summary>The door task is done and the bot stands on map: the leg's time when that is its dest, else dropped.</summary>
	void leg_arrived(const std::string& map, std::int64_t now_ms);
	/// <summary>The door task failed (the terrain's failure, not a hostile unit's hold).</summary>
	void leg_failed();
	/// <summary>The door task was replaced by another walk: no sample.</summary>
	void leg_dropped() { m_leg.reset(); }
	/// <summary>The bot died on map: the open leg takes a death when the door was at most shared.max_leg_seconds ago and map is one end of it.</summary>
	void leg_died(const std::string& map, std::int64_t now_ms);
	/// <summary>A William teleport to dest from hall, seconds from the task's start to the landing.</summary>
	void william_leg(const std::string& hall, const std::string& dest, double seconds);
	bool leg_open() const { return m_leg.has_value(); }

private:
	struct open_leg
	{
		std::string from;
		std::string dest;
		std::int64_t started_ms = 0;
	};

	std::string m_bot;
	int m_number = 0;
	shared_pool* m_pool = nullptr;
	int m_level = 1;
	build_kind m_build = build_kind::warrior;
	std::optional<open_leg> m_leg;
};

} // namespace hb::bot_host
