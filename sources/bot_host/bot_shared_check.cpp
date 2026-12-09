// bot_shared_check.cpp: HH-0699 P1's offline checks (the shared pools: fading, pruning and caps, the file round trip, a bad file, the
// lock and its read-only fallback, and the bots.json keys), run by --brain-check in a scratch folder of the config folder. Notes:
// bot_brain_check.h.

#include "bot_brain_check.h"
#include "bot_platform.h"
#include "bot_routes.h"
#include "bot_shared.h"
#include "bot_spots.h"
#include "bot_sqlite.h"
#include "bot_thoughts.h"
#include "json.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace hb::bot_host
{

/// <summary>Whether a and b agree to within 1e-6 of the larger.</summary>
static bool near_value(double a, double b)
{
	return std::abs(a - b) <= 1e-6 * std::max({1.0, std::abs(a), std::abs(b)});
}

static std::string read_text(const std::filesystem::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

static void write_text(const std::filesystem::path& file, std::string_view text)
{
	std::ofstream out(file, std::ios::binary | std::ios::trunc);
	out << text;
}

/// <summary>Removes every file in the check's own scratch folder, then the folder (it holds nothing else).</summary>
static void empty_scratch(const std::filesystem::path& dir)
{
	std::error_code ec;
	for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
	{
		if (entry.is_regular_file(ec)) std::filesystem::remove(entry.path(), ec);
	}
	std::filesystem::remove(dir, ec);
}

/// <summary>A lock file as another host writes it.</summary>
static void write_other_lock(const std::filesystem::path& lock, std::string_view token, std::int64_t heartbeat_unix)
{
	write_text(lock, std::format("{{\"token\": \"{}\", \"started_unix\": {}, \"heartbeat_unix\": {}}}\n", token, heartbeat_unix, heartbeat_unix));
}

/// <summary>Whether the lock file is there and holds token.</summary>
static bool read_lock_token_is(const std::filesystem::path& lock, std::string_view token)
{
	try
	{
		return nlohmann::json::parse(read_text(lock)).at("token").get<std::string>() == token;
	}
	catch (const std::exception&)
	{
		return false;
	}
}

static void check_pool_fading(check_list& checks)
{
	const shared_settings settings;
	shared_pool pool("aresden", settings);
	pool.add_death("huntzone1", 100, 100, 12, 25, "bot-000001");
	pool.add_visit("huntzone1 100,100", 25, build_kind::warrior, "bot-000001", {100.0, 5000.0, 10.0, 0.0, 0.0});
	pool.set_clock(pool.danger_memory());
	const double after_one_memory = pool.death_weight_near("huntzone1", 102, 98, 3);
	const double out_of_reach = pool.death_weight_near("huntzone1", 110, 100, 3);
	checks.expect(near_value(after_one_memory, std::exp(-1.0)) && out_of_reach == 0.0, "shared pool: a death weighs exp(-1) after one danger "
		"memory on the pool clock, and nothing past the radius asked", std::format("{:.4f}", after_one_memory));

	pool.set_clock(pool.spot_memory());
	pool.add_visit("huntzone1 100,100", 25, build_kind::warrior, "bot-000001", {100.0, 5000.0, 10.0, 1.0, 1.0});
	const spot_lore* lore = pool.find_spot("huntzone1 100,100", pool.band_of(25), build_kind::warrior);
	const double faded = 100.0 * std::exp(-1.0) + 100.0;
	checks.expect(lore && near_value(lore->seconds, faded) && near_value(lore->kills, 10.0 * std::exp(-1.0) + 10.0) && near_value(lore->deaths, 1.0)
		&& lore->bad_ends == 1.0 && lore->reporters.size() == 1 && near_value(lore->reporters[0].seconds, faded) && pool.band_of(25) == 2,
		"shared pool: a second visit one spot memory later adds to the first faded by exp(-1), in the band level / 10 and the bot's reporter "
		"entry", lore ? std::format("{:.2f} s", lore->seconds) : std::string("no record"));

	pool.set_clock(pool.spot_memory() + 0.5);
	pool.set_clock(1.0);
	checks.expect(near_value(pool.clock(), pool.spot_memory() + 0.5), "shared pool: the clock never goes back");

	pool.add_leg("aresden", "huntzone1", 100.0);
	pool.add_leg("aresden", "huntzone1", 200.0);
	pool.add_leg("aresden", "huntzone1", settings.max_leg_seconds + 1.0);
	pool.add_leg_death("aresden", "huntzone1");
	const leg_lore* leg = pool.find_leg("aresden", "huntzone1");
	const bool leg_ok = leg && near_value(leg->mean_seconds, 150.0) && near_value(leg->samples, 2.0) && near_value(leg->deaths, 1.0);
	pool.add_leg_failure("aresden", "huntzone1");
	checks.expect(leg_ok && leg && near_value(leg->failures, 1.0) && near_value(leg->samples, 3.0)
		&& near_value(leg->mean_seconds, 150.0 + (settings.failed_leg_seconds - 150.0) / 3.0), "shared pool: a leg's mean time averages its "
		"samples, one over max_leg_seconds is dropped, a death counts without a time and a failed door is a sample of failed_leg_seconds",
		leg ? std::format("mean {:.1f} s over {:.1f}", leg->mean_seconds, leg->samples) : std::string("no leg"));

	pool.add_hazard("huntzone1", 50, 50, 40, 6, "bot-000001");
	pool.add_hazard("huntzone1", 53, 52, 40, 6, "bot-000002");
	pool.add_hazard("huntzone1", 80, 80, 40, 6, "bot-000002");
	pool.add_box_in("huntzone1", 20, 20, "huntzone1 100,100", "bot-000001");
	pool.add_box_in("huntzone1", 20, 20, "huntzone1 100,100", "bot-000002");
	checks.expect(pool.hazards().size() == 2 && pool.hazards()[0].x == 53 && pool.hazards()[0].bot == "bot-000002" && pool.box_ins().size() == 1
		&& near_value(pool.hazard_weight_near("huntzone1", 58, 52, 0), 1.0) && pool.hazard_weight_near("huntzone1", 60, 52, 0) == 0.0
		&& near_value(pool.box_in_weight("huntzone1 100,100"), 1.0), "shared pool: the same unit seen again within its radius refreshes its "
		"record, one further off is another; a box-in at the same tile refreshes; a zone reaches radius tiles");

	pool.occupy("huntzone1 100,100", 1);
	pool.occupy("huntzone1 100,100", 2);
	pool.occupy("huntzone2 10,10", 2);
	const int moved = pool.occupants("huntzone1 100,100");
	pool.vacate(1);
	checks.expect(moved == 1 && pool.occupants("huntzone1 100,100") == 0 && pool.occupants("huntzone2 10,10") == 1, "shared pool: occupancy holds "
		"one spot per bot, a new one replaces the old, and vacate lets it go");

	shared_pool old("elvine", settings);
	old.add_hazard("middleland", 10, 10, 41, 5, "bot-000002");
	old.add_death("middleland", 10, 10, -1, 40, "bot-000002");
	old.set_clock(old.hazard_memory() * 5.0);   // exp(-5) < min_weight 0.02; the death, at hours of memory, stays
	old.mark_clean();
	old.prune();
	checks.expect(old.hazards().empty() && old.deaths().size() == 1 && old.dirty(), "shared pool: prune drops a record faded under min_weight "
		"(a hazard after five hazard memories) and keeps the rest");
}

static void check_reporter(check_list& checks)
{
	// HH-0699 P2: what a bot's brain and tasks report lands in its faction's pool records
	const shared_settings settings;
	shared_pool pool("aresden", settings);
	shared_reporter alice("bot-000001", 1);
	shared_reporter bob("bot-000002", 2);
	shared_reporter loner("bot-000003", 3);
	loner.set_player(20, build_kind::warrior);
	loner.visit("huntzone1 1,1", {10.0, 1.0, 1.0, 0.0, 0.0});
	loner.death("huntzone1", 1, 1, 5, 20);
	loner.leg_started("a", "b", 0);
	loner.leg_died("a", 1000);
	checks.expect(pool.counts() == shared_counts{} && !pool.dirty() && !loner.leg_open(), "shared reporter: with no pool every report does nothing");

	alice.set_pool(&pool);
	bob.set_pool(&pool);
	alice.set_player(25, build_kind::warrior);
	bob.set_player(27, build_kind::warrior);
	alice.occupy("huntzone1 100,100");
	bob.occupy("huntzone1 100,100");
	const int hunting = pool.occupants("huntzone1 100,100");
	alice.visit("huntzone1 100,100", {600.0, 3000.0, 20.0, 0.0, 0.0});
	bob.visit("huntzone1 100,100", {300.0, 900.0, 5.0, 1.0, 1.0});
	const spot_lore* lore = pool.find_spot("huntzone1 100,100", pool.band_of(25), build_kind::warrior);
	checks.expect(hunting == 2 && pool.occupants("huntzone1 100,100") == 0 && lore && near_value(lore->seconds, 900.0) && near_value(lore->exp, 3900.0)
		&& near_value(lore->kills, 25.0) && near_value(lore->deaths, 1.0) && near_value(lore->bad_ends, 1.0) && lore->reporters.size() == 2,
		"shared reporter: visits of two bots in one band add up with a reporter entry each, and a visit's end lets the bot go from the spot",
		lore ? std::format("{:.0f} s, {:.0f} exp", lore->seconds, lore->exp) : std::string("no record"));

	alice.visit("huntzone2 5,5", {120.0, 0.0, 0.0, 0.0, 0.4});
	alice.flight("huntzone2 5,5");
	alice.spot_charge("huntzone2 5,5", 1.0, 0.6);
	const spot_lore* fled = pool.find_spot("huntzone2 5,5", pool.band_of(25), build_kind::warrior);
	checks.expect(fled && near_value(fled->flights, 1.0) && near_value(fled->deaths, 1.0) && near_value(fled->bad_ends, 1.0)
		&& fled->reporters.size() == 1 && near_value(fled->reporters[0].bad_ends, 1.0) && near_value(fled->reporters[0].seconds, 120.0),
		"shared reporter: a bad end of a part adds its part, a flight counts once on the record, and a death charged outside a visit adds a death "
		"and its bad end to the record and the bot's entry", fled ? std::format("{:.2f} bad ends, {:.0f} flights", fled->bad_ends, fled->flights) : std::string("no record"));

	alice.death("huntzone1", 40, 41, 12, 25);
	alice.hazard("huntzone1", 50, 50, 40, 6);
	bob.hazard("huntzone1", 52, 51, 40, 6);
	alice.box_in("huntzone1", 20, 20, "huntzone1 100,100");
	checks.expect(pool.deaths().size() == 1 && pool.deaths()[0].killer_config == 12 && pool.deaths()[0].band == pool.band_of(25)
		&& pool.deaths()[0].bot == "bot-000001" && pool.hazards().size() == 1 && pool.hazards()[0].bot == "bot-000002" && pool.hazards()[0].radius == 6
		&& pool.box_ins().size() == 1 && pool.box_ins()[0].spot == "huntzone1 100,100",
		"shared reporter: a death, a hazard (the same unit seen again refreshes it) and a box-in land in their records with the reporting bot");

	// Legs: a door timed from the door to the landing, a death on it, a failed door, a replaced door, a wrong landing
	alice.leg_started("aresden", "huntzone1", 10000);
	alice.leg_arrived("huntzone1", 25000);
	alice.leg_started("aresden", "huntzone1", 30000);
	alice.leg_arrived("huntzone1", 65000);
	const leg_lore* leg = pool.find_leg("aresden", "huntzone1");
	const bool timed = leg && near_value(leg->samples, 2.0) && near_value(leg->mean_seconds, 25.0);
	alice.leg_started("aresden", "huntzone1", 70000);
	alice.leg_died("huntzone1", 90000);
	const bool died = leg && near_value(leg->deaths, 1.0) && !alice.leg_open();
	alice.leg_started("aresden", "huntzone1", 100000);
	alice.leg_died("huntzone1", 100000 + static_cast<std::int64_t>(settings.max_leg_seconds * 1000.0) + 1000);
	alice.leg_started("aresden", "huntzone1", 200000);
	alice.leg_died("middleland", 201000);
	const bool unrelated = leg && near_value(leg->deaths, 1.0);
	alice.leg_started("aresden", "huntzone1", 300000);
	alice.leg_dropped();
	alice.leg_arrived("huntzone1", 310000);
	alice.leg_started("aresden", "huntzone1", 320000);
	alice.leg_arrived("middleland", 330000);
	const bool dropped = leg && near_value(leg->samples, 2.0) && !alice.leg_open();
	alice.leg_started("aresden", "huntzone1", 400000);
	alice.leg_failed();
	const bool failed = leg && near_value(leg->failures, 1.0) && near_value(leg->samples, 3.0);
	alice.leg_started("aresden", "aresden", 500000);
	checks.expect(timed && died && unrelated && dropped && failed && !alice.leg_open(), "shared reporter: a leg is timed from its door to its landing, "
		"takes a death on either of its maps within max_leg_seconds (no time), counts a failed door, and drops a replaced door, a wrong landing and "
		"a door onto its own map", leg ? std::format("{:.1f} s over {:.1f}, {:.1f} deaths, {:.1f} failures", leg->mean_seconds, leg->samples, leg->deaths, leg->failures)
		: std::string("no leg"));

	alice.william_leg("Aresden", "HuntZone1", 90.0);
	const leg_lore* teleport = pool.find_leg("william:aresden", "huntzone1");
	checks.expect(teleport && near_value(teleport->mean_seconds, 90.0) && near_value(teleport->samples, 1.0), "shared reporter: a William teleport is a "
		"leg of its own, from the hall to the dest map");

	// A hunt replaced before its visit opened lets the spot go; a death does too, and a bad-ended visit is no flight
	bob.occupy("huntzone3 1,1");
	const int held = pool.occupants("huntzone3 1,1");
	bob.vacate();
	bob.visit("huntzone3 1,1", {50.0, 0.0, 0.0, 0.0, 1.0});
	bob.occupy("huntzone3 1,1");
	bob.death("Huntzone3", 3, 3, -1, 27);
	const spot_lore* ringed = pool.find_spot("huntzone3 1,1", pool.band_of(27), build_kind::warrior);
	checks.expect(held == 1 && pool.occupants("huntzone3 1,1") == 0 && ringed && ringed->flights == 0.0 && pool.deaths().back().map == "huntzone3",
		"shared reporter: a hunt dropped before its visit opened lets its spot go, a death does too, a bad-ended visit adds no flight, and map names "
		"are kept lowercase");

	shared_pool elvine("elvine", settings);
	alice.occupy("huntzone1 100,100");
	alice.set_pool(&elvine);
	alice.set_pool(&elvine);
	alice.visit("huntzone9 1,1", {60.0, 10.0, 1.0, 0.0, 0.0});
	checks.expect(pool.occupants("huntzone1 100,100") == 0 && elvine.counts().spots == 1 && pool.find_spot("huntzone9 1,1", pool.band_of(25), build_kind::warrior) == nullptr,
		"shared reporter: a new pool lets the bot go from the old pool's spot and takes the later reports");
}

static void check_pool_caps(check_list& checks)
{
	shared_settings settings;
	settings.max_deaths = 10;
	settings.max_spot_records = 100;
	settings.max_reporters = 2;
	settings.min_weight = 0.0;
	shared_pool pool("aresden", settings);
	for (int i = 0; i < 15; ++i)
	{
		pool.set_clock(i);
		pool.add_death("huntzone1", i, i, 3, 10, "bot-000001");
	}
	for (int i = 0; i < 105; ++i)
	{
		pool.set_clock(100.0 + i);
		pool.add_visit(std::format("huntzone1 {},0", i), 10, build_kind::mage, "bot-000001", {60.0, 100.0, 1.0, 0.0, false});
	}
	pool.prune();
	bool newest_deaths = pool.deaths().size() == 10;
	for (const death_lore& death : pool.deaths()) newest_deaths = newest_deaths && death.x >= 5;
	checks.expect(newest_deaths && pool.spots().size() == 100 && !pool.find_spot("huntzone1 4,0", 1, build_kind::mage)
		&& pool.find_spot("huntzone1 5,0", 1, build_kind::mage), "shared pool: past a cap (10 deaths, 100 spot records) the oldest, lowest "
		"weight, go first", std::format("{} deaths, {} spots", pool.deaths().size(), pool.spots().size()));

	pool.add_visit("huntzone2 0,0", 10, build_kind::warrior, "bot-000001", {10.0, 1.0, 0.0, 0.0, false});
	pool.set_clock(pool.clock() + 1.0);
	pool.add_visit("huntzone2 0,0", 10, build_kind::warrior, "bot-000002", {20.0, 2.0, 0.0, 0.0, false});
	pool.set_clock(pool.clock() + 1.0);
	pool.add_visit("huntzone2 0,0", 10, build_kind::warrior, "bot-000003", {30.0, 3.0, 0.0, 0.0, true});
	const spot_lore* lore = pool.find_spot("huntzone2 0,0", 1, build_kind::warrior);
	const double fold_fade = std::exp(-2.0 / pool.spot_memory());
	checks.expect(lore && lore->reporters.size() == 2 && lore->reporters[0].bot == "bot-000002" && lore->reporters[1].bot == "bot-000003"
		&& near_value(lore->others.seconds, 10.0 * fold_fade) && near_value(lore->others.exp, 1.0 * fold_fade) && lore->bad_ends == 1.0,
		"shared pool: with max_reporters 2 a third bot folds the oldest reporter into others", lore ? std::format("others {:.3f} s",
		lore->others.seconds) : std::string("no record"));
}

/// <summary>Fills a pool to the default caps (3000 spots of 8 reporters, 2000 deaths, 500 hazards, 500 box-ins, 2000 legs).</summary>
static void fill_pool_to_caps(shared_pool& pool, const shared_settings& settings)
{
	for (int i = 0; i < settings.max_spot_records; ++i)
	{
		for (int bot = 0; bot < settings.max_reporters; ++bot)
		{
			pool.add_visit(std::format("huntzone{} {},{}", i % 7, i % 300, i / 300), 40, build_kind::warrior, std::format("bot-{:06}", bot),
				{600.0, 40000.0, 30.0, 0.0, false});
		}
	}
	for (int i = 0; i < settings.max_deaths; ++i) pool.add_death("huntzone2", i % 300, i / 300, 12, 40, "bot-000001");
	for (int i = 0; i < settings.max_hazards; ++i) pool.add_hazard("middleland", i % 300, (i / 300) * 100, 1000 + i, 8, "bot-000001");
	for (int i = 0; i < settings.max_box_ins; ++i) pool.add_box_in("huntzone3", i % 300, i / 300, "huntzone3 10,10", "bot-000001");
	for (int i = 0; i < settings.max_legs; ++i) pool.add_leg(std::format("map{}", i % 50), std::format("map{}", i / 50 + 50), 60.0);
}

static void check_store_files(check_list& checks, const std::filesystem::path& config_dir)
{
	const std::filesystem::path dir = config_dir / "brain-check-shared";
	empty_scratch(dir);
	const shared_settings settings;
	constexpr std::int64_t start_unix = 1765000000;
	const std::int64_t stale = settings.lock_stale_seconds;
	const std::filesystem::path aresden_file = dir / "aresden.json";
	const std::filesystem::path aresden_lock = dir / "aresden.json.lock";
	const std::filesystem::path elvine_file = dir / "elvine.json";
	const std::filesystem::path elvine_lock = dir / "elvine.json.lock";

	// Round trip, and the clock carried across downtime
	shared_pool expected("aresden", settings);
	{
		shared_store store(settings, dir, start_unix);
		const bool locked = !store.read_only("aresden") && !store.read_only("elvine") && std::filesystem::exists(aresden_lock);
		store.update(50.0, start_unix + 50);
		shared_pool& pool = *store.pool("aresden");
		pool.add_visit("huntzone1 100,100", 31, build_kind::mage, "bot-000001", {300.0, 9000.0, 20.0, 1.0, true});
		pool.add_flight("huntzone1 100,100", 31, build_kind::mage, "bot-000003");
		pool.add_death("huntzone1", 101, 99, 12, 31, "bot-000001");
		pool.add_hazard("huntzone1", 60, 60, 40, 7, "bot-000003");
		pool.add_box_in("huntzone1", 90, 95, "huntzone1 100,100", "bot-000001");
		pool.add_leg("william:cityhall_1>huntzone1", "huntzone1", 42.5);
		expected.from_file_text(pool.to_file_text(start_unix + 50));
		store.save_all(start_unix + 60);
		checks.expect(locked && store.pool("middleland") == nullptr && store.pool("none") == nullptr, "shared store: a fresh folder takes both "
			"factions' locks; any other faction name has no pool");
	}
	const bool locks_gone = !std::filesystem::exists(aresden_lock) && !std::filesystem::exists(elvine_lock);
	{
		shared_store store(settings, dir, start_unix + 1000000);   // a long downtime fades nothing
		const shared_pool& pool = *store.pool("aresden");
		const bool same = pool.spots() == expected.spots() && pool.deaths() == expected.deaths() && pool.hazards() == expected.hazards()
			&& pool.box_ins() == expected.box_ins() && pool.legs() == expected.legs() && near_value(pool.clock(), 50.0);
		checks.expect(same && locks_gone && std::filesystem::exists(elvine_file) && store.pool("elvine")->counts() == shared_counts{}
			&& pool.counts() == shared_counts{1, 1, 1, 1, 1}, "shared store: every record kind, reporters included, and the pool clock survive a "
			"save and a load; both faction files are written (elvine empty) and the locks removed at the end", std::format("clock {:.0f} s",
			pool.clock()));
		store.update(10.0, start_unix + 1000010);
		checks.expect(near_value(store.pool("aresden")->clock(), 60.0) && near_value(store.pool("aresden")->death_weight_near("huntzone1", 101, 99, 0),
			std::exp(-10.0 / store.pool("aresden")->danger_memory())), "shared store: after a restart the clock runs on from the saved clock "
			"(downtime fades nothing)");
	}

	// A bad file and another version are moved aside and the pools start empty
	write_text(aresden_file, "{\"version\": 1, \"faction\": \"aresden\", \"pool_clock\": 5, \"spots\": [{\"key\": ");
	write_text(elvine_file, "{\"version\": 99, \"faction\": \"elvine\", \"pool_clock\": 5}");
	constexpr std::int64_t corrupt_unix = start_unix + 2000000;
	{
		shared_store store(settings, dir, corrupt_unix);
		const std::string aside = std::format(".corrupt-{}", corrupt_unix);
		std::filesystem::path aresden_aside = aresden_file;
		aresden_aside += aside;
		std::filesystem::path elvine_aside = elvine_file;
		elvine_aside += aside;
		checks.expect(store.pool("aresden")->counts() == shared_counts{} && store.pool("elvine")->counts() == shared_counts{}
			&& std::filesystem::exists(aresden_aside) && std::filesystem::exists(elvine_aside) && !std::filesystem::exists(aresden_file)
			&& !std::filesystem::exists(elvine_file), "shared store: a cut-off file and a file of another version go to .corrupt-<unix> and the "
			"pools start empty");
		store.update(50.0, corrupt_unix + 50);
		store.pool("aresden")->add_death("huntzone1", 1, 1, 3, 1, "bot-000001");
		store.save_all(corrupt_unix + 60);
	}

	// A live lock: the second host reads but never writes, and leaves the first host's lock alone
	{
		shared_store first(settings, dir, corrupt_unix + 100);
		const std::string before = read_text(aresden_file);
		{
			shared_store second(settings, dir, corrupt_unix + 101);
			const bool read_only = second.read_only("aresden") && second.read_only("elvine") && second.pool("aresden")->counts().deaths == 1;
			second.pool("aresden")->add_death("huntzone1", 2, 2, 3, 1, "bot-000002");
			second.update(settings.save_seconds, corrupt_unix + 200);
			second.save_all(corrupt_unix + 201);
			second.release();
			checks.expect(read_only && second.read_only("aresden") && read_text(aresden_file) == before && std::filesystem::exists(aresden_lock),
				"shared store: a second host finding a live lock runs read-only: it reads the pool, its saves write nothing and its release leaves "
				"the first host's lock");
		}
		checks.expect(!first.read_only("aresden") && std::filesystem::exists(aresden_lock), "shared store: the first host keeps its lock while "
			"the second runs and leaves");

		// The lock taken by another host: the holder stops writing at its next refresh
		write_other_lock(aresden_lock, "intruder", corrupt_unix + 150);
		first.update(settings.save_seconds, corrupt_unix + 150);
		checks.expect(first.read_only("aresden") && !first.read_only("elvine"), "shared store: a lock found holding another token at a refresh "
			"makes that pool read-only");
	}
	const bool intruder_kept = read_lock_token_is(aresden_lock, "intruder");
	checks.expect(intruder_kept && !std::filesystem::exists(elvine_lock), "shared store: at the end a host removes only the locks still its own");

	// HH-0744: a fresh lock whose process is gone (a host the recycle killed) is taken at once; one whose process runs is live
	constexpr std::uint32_t gone_pid = 4'000'000'001u;   // above every pid_max and every Windows process id seen (as bot_reports_check.cpp)
	write_text(aresden_lock, std::format("{{\"token\": \"killed\", \"started_unix\": {0}, \"heartbeat_unix\": {0}, \"pid\": {1}}}\n",
		corrupt_unix + 500, gone_pid));
	{
		shared_store store(settings, dir, corrupt_unix + 510);
		checks.expect(!process_alive(gone_pid) && !store.read_only("aresden") && !read_lock_token_is(aresden_lock, "killed"),
			"shared store: a lock refreshed 10 s ago whose process is gone is taken at once (the recycle's killed host)");
	}
	write_text(aresden_lock, std::format("{{\"token\": \"running\", \"started_unix\": {0}, \"heartbeat_unix\": {0}, \"pid\": {1}}}\n",
		corrupt_unix + 600, current_process_id()));
	{
		shared_store store(settings, dir, corrupt_unix + 610);
		checks.expect(store.read_only("aresden") && read_lock_token_is(aresden_lock, "running"), "shared store: a fresh lock whose process "
			"still runs is live: the pool runs read-only");
	}
	std::error_code removed;
	std::filesystem::remove(aresden_lock, removed);

	// A stale lock is taken over; a live one is waited out and taken once it goes stale, the file read again
	write_other_lock(aresden_lock, "gone", corrupt_unix + 1000 - stale - 1);
	{
		shared_store store(settings, dir, corrupt_unix + 1000);
		checks.expect(!store.read_only("aresden"), "shared store: a lock not refreshed for lock_stale_seconds is taken over");
	}
	write_other_lock(aresden_lock, "alive", corrupt_unix + 2000);
	{
		shared_store store(settings, dir, corrupt_unix + 2000);
		const bool waits = store.read_only("aresden") && !store.read_only("elvine");
		store.pool("aresden")->add_death("huntzone1", 3, 3, 3, 1, "bot-000004");   // learned while read-only: the reload replaces it
		store.update(settings.save_seconds - 1.0, corrupt_unix + 2000 + stale + 1);
		const bool not_yet = store.read_only("aresden") && store.pool("aresden")->counts().deaths == 2;
		store.update(settings.save_seconds, corrupt_unix + 2000 + stale + 1);
		checks.expect(waits && not_yet && !store.read_only("aresden") && store.pool("aresden")->counts().deaths == 1, "shared store: a live lock "
			"is tried again every save_seconds; once stale it is taken and the pool read again from the file (1 death, not the 2 held in memory)");
	}
	checks.expect(!std::filesystem::exists(aresden_lock) && !std::filesystem::exists(elvine_lock), "shared store: no lock is left behind");

	// A lock that opens but does not parse: live while fresh, taken once its file is older than lock_stale_seconds
	write_text(aresden_lock, "{\"token\": ");
	{
		shared_store store(settings, dir, corrupt_unix + 3000);
		checks.expect(store.read_only("aresden") && !store.read_only("elvine") && std::filesystem::exists(aresden_lock), "shared store: a fresh "
			"lock that does not parse counts as live (perhaps mid-write) and is left alone");
	}
	std::error_code ec;
	std::filesystem::last_write_time(aresden_lock, std::filesystem::file_time_type::clock::now() - std::chrono::seconds(2 * stale), ec);
	{
		shared_store store(settings, dir, corrupt_unix + 3001);
		checks.expect(!ec && !store.read_only("aresden"), "shared store: a lock that does not parse and is older than lock_stale_seconds is taken over");
	}
	// A lock that cannot be read as a file (a folder in its place): never taken, the pool read-only, the folder left alone
	std::filesystem::create_directory(aresden_lock, ec);
	{
		shared_store store(settings, dir, corrupt_unix + 3002);
		store.save_all(corrupt_unix + 3003);
		checks.expect(store.read_only("aresden") && !store.read_only("elvine") && std::filesystem::is_directory(aresden_lock), "shared store: a "
			"lock that cannot be opened counts as live; the pool is read-only and the lock left alone");
	}
	std::filesystem::remove(aresden_lock, ec);

	// A pool file that is there but cannot be read (a folder in its place): never written over, its lock let go
	const std::string kept = read_text(aresden_file);
	std::filesystem::path real_file = aresden_file;
	real_file += ".kept";
	std::filesystem::rename(aresden_file, real_file, ec);
	std::filesystem::create_directory(aresden_file, ec);
	{
		shared_store store(settings, dir, corrupt_unix + 4000);
		store.pool("aresden")->add_death("huntzone1", 4, 4, 3, 1, "bot-000005");
		store.update(settings.save_seconds, corrupt_unix + 4100);
		store.save_all(corrupt_unix + 4101);
		checks.expect(store.read_only("aresden") && !store.read_only("elvine") && std::filesystem::is_directory(aresden_file)
			&& !std::filesystem::exists(aresden_lock), "shared store: a pool file that cannot be read is never written over: the faction's lock "
			"is let go and the pool runs read-only");
	}
	std::filesystem::remove(aresden_file, ec);
	std::filesystem::rename(real_file, aresden_file, ec);
	checks.expect(read_text(aresden_file) == kept, "shared store: the unreadable pool file's content is untouched afterwards");

	// L6: both pools at every cap, saved by upkeep and at the end
	{
		shared_store store(settings, dir, corrupt_unix + 5000);
		store.update(10.0, corrupt_unix + 5010);
		for (const std::string_view faction : shared_store::factions) fill_pool_to_caps(*store.pool(faction), settings);
		std::filesystem::remove(aresden_file, ec);
		std::filesystem::remove(elvine_file, ec);
		const auto timed_ms = [](const auto& action)
		{
			const auto started = std::chrono::steady_clock::now();
			action();
			return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
		};
		const auto first_ms = timed_ms([&] { store.update(settings.save_seconds, corrupt_unix + 5020); });
		const bool one_written = std::filesystem::exists(aresden_file, ec) != std::filesystem::exists(elvine_file, ec);
		const auto second_ms = timed_ms([&] { store.update(2.0 * settings.save_seconds, corrupt_unix + 5140); });
		const bool both_written = std::filesystem::exists(aresden_file, ec) && std::filesystem::exists(elvine_file, ec);
		const auto all_ms = timed_ms([&] { store.save_all(corrupt_unix + 5150); });
		const shared_counts full = store.pool("aresden")->counts();
		const std::uintmax_t size = std::filesystem::file_size(aresden_file, ec);
		checks.expect(!ec && full == shared_counts{3000, 2000, 500, 500, 2000} && store.pool("elvine")->counts() == full
			&& size < shared_pool::max_file_bytes && !store.pool("aresden")->dirty() && !store.pool("elvine")->dirty(), "shared store: a pool at "
			"every cap (3000 spots of 8 reporters, 2000 deaths, 500 hazards, 500 box-ins, 2000 legs) saves under the file size limit",
			std::format("{} bytes each; upkeep saves {} ms then {} ms, save_all {} ms (both factions)", size, first_ms, second_ms, all_ms));
		checks.expect(one_written && both_written, "shared store: with both pools changed an upkeep saves one faction and the next saves the other");
	}

	// A file that will not save (its .tmp path is a folder) is tried once per turn and does not starve the other faction
	{
		std::filesystem::path blocked = aresden_file;
		blocked += ".tmp";
		std::filesystem::create_directory(blocked, ec);
		std::filesystem::remove(elvine_file, ec);
		shared_store store(settings, dir, corrupt_unix + 6000);
		store.pool("aresden")->add_death("huntzone1", 5, 5, 3, 1, "bot-000001");
		store.pool("elvine")->add_death("huntzone1", 6, 6, 3, 1, "bot-000001");
		store.update(settings.save_seconds, corrupt_unix + 6120);
		const bool first_failed = store.pool("aresden")->dirty() && !std::filesystem::exists(elvine_file, ec);
		store.update(2.0 * settings.save_seconds, corrupt_unix + 6240);
		checks.expect(first_failed && std::filesystem::exists(elvine_file, ec) && !store.pool("elvine")->dirty() && store.pool("aresden")->dirty(),
			"shared store: a pool whose file cannot be written stays changed and is tried again, and the next upkeep saves the other faction "
			"instead of trying it again");
		std::filesystem::remove(blocked, ec);
	}
	empty_scratch(dir);
}

/// <summary>Whether from_file_text refuses text and leaves the pool empty.</summary>
static bool refused(shared_pool& pool, const std::string& text)
{
	try
	{
		pool.from_file_text(text);
	}
	catch (const std::exception&)
	{
		return pool.counts() == shared_counts{};
	}
	return false;
}

static void check_pool_file_input(check_list& checks)
{
	const shared_settings settings;
	shared_pool pool("aresden", settings);
	const std::string head = "{\"version\": 1, \"faction\": \"aresden\", \"pool_clock\": 100";
	const bool refuses = refused(pool, "{\"version\": 1, \"pool_clock\": 100}")
		&& refused(pool, "{\"version\": 1, \"faction\": \"aresden\", \"pool_clock\": \"soon\"}")
		&& refused(pool, "{\"version\": 1, \"faction\": \"aresden\", \"pool_clock\": 1e11}")
		&& refused(pool, "{\"version\": 1, \"faction\": \"aresden\"}")
		&& refused(pool, "[1, 2, 3]")
		&& refused(pool, head + ", \"spots\": [5]}")
		&& refused(pool, head + ", \"spots\": {\"a\": 1}}")
		&& refused(pool, head + ", \"deaths\": [{\"map\": \"huntzone1\", \"x\": 1.5, \"y\": 2}]}")
		&& refused(pool, head + ", \"deaths\": [{\"map\": \"huntzone1\", \"x\": \"1\", \"y\": 2}]}")
		&& refused(pool, head + ", \"spots\": [{\"key\": \"k\", \"band\": 1, \"build\": \"warrior\", \"seconds\": 1e999}]}")
		&& refused(pool, head + ", \"legs\": [{\"from\": \"a\", \"dest\": \"b\", \"samples\": \"many\"}]}")
		&& refused(pool, head + ", \"hazards\": [{\"map\": \"middleland\", \"x\": 1, \"y\": 1}]}");
	checks.expect(refuses, "shared pool file: a missing faction or pool_clock, a pool_clock that is text or past 1e10, a root that is not an "
		"object, a spot that is not an object, a list that is an object, a tile that is fractional or text, a non-finite amount, a text "
		"amount and a hazard with no config_id are all refused, the pool left empty");

	std::string reporters;
	for (int i = 0; i < 20; ++i) reporters += std::format("{}{{\"bot\": \"bot-{:06}\", \"seconds\": 10, \"clock\": {}}}", i == 0 ? "" : ", ", i, i);
	const std::string clamped = head + ", \"hazards\": [{\"map\": \"middleland\", \"x\": 5000, \"y\": -3, \"config_id\": 40, \"radius\": 1000000, "
		"\"clock\": 500}], \"deaths\": [{\"map\": \"huntzone1\", \"x\": 1, \"y\": 1, \"band\": 99999999999}], \"spots\": [{\"key\": \"k\", "
		"\"band\": 1, \"build\": \"mage\", \"seconds\": 200, \"clock\": 100, \"reporters\": [" + reporters + "]}]}";
	bool loaded = true;
	try
	{
		pool.from_file_text(clamped);
	}
	catch (const std::exception&)
	{
		loaded = false;
	}
	const hazard_lore* hazard = pool.hazards().empty() ? nullptr : &pool.hazards().front();
	const spot_lore* lore = pool.find_spot("k", 1, build_kind::mage);
	double folded = 0.0;
	for (int i = 0; i < 12; ++i) folded += 10.0 * std::exp(-(100.0 - i) / pool.spot_memory());
	checks.expect(loaded && hazard && hazard->x == 1023 && hazard->y == 0 && hazard->radius == 64 && hazard->clock == 100.0
		&& pool.deaths().size() == 1 && pool.deaths().front().band == 1000 && lore && lore->reporters.size() == 8
		&& lore->reporters.front().bot == "bot-000019" && near_value(lore->others.seconds, folded), "shared pool file: a huge radius, tile and band "
		"are clamped (64, 0..1023, 1000), a clock past the pool's is brought back, and 20 reporters fold to the newest 8 with the rest in others",
		lore ? std::format("others {:.3f} s", lore->others.seconds) : std::string("no spot"));
}

static void check_pool_text_round_trip(check_list& checks)
{
	// HH-0713: the file text is written straight into a string; what it holds must read back the same, names included
	shared_settings settings;
	settings.min_weight = 0.0;
	settings.max_reporters = 2;   // the third reporter of the busy spot folds the oldest into others, so every sum is non-zero
	shared_pool pool("aresden", settings);
	const std::string quoted = "he said \"go\" \\ back\\slash /\"";
	const std::string controls = std::string("tab\there\nline\rfeed\bback\fform") + '\x01' + "x" + '\x1f' + "y";
	const std::string unicode = "Zo\xC3\xAB \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E \xF0\x9F\x98\x80 caf\xC3\xA9";   // e-diaeresis, Japanese, an emoji, e-acute
	const std::string odd_key = quoted + "|" + unicode + "|" + controls;
	pool.set_clock(1.0 / 3.0);
	pool.add_visit(odd_key, 40, build_kind::mage, quoted, {1.0 / 7.0, 40000.0 / 3.0, 2.0 / 9.0, 0.1 + 0.2, true});
	pool.set_clock(12345.678901234567);
	pool.add_visit(odd_key, 40, build_kind::mage, unicode, {100.0, 1e20, 0.0, 1e-9, false});   // a whole number, a huge one and a tiny one
	pool.add_visit(odd_key, 40, build_kind::mage, controls, {1234567.891, 0.0, 3.0, 0.0, true});
	pool.add_visit("plain 1,1", 5, build_kind::warrior, "bot-000001", {600.0, 40000.0, 30.0, 0.0, false});
	pool.add_flight("plain 1,1", 5, build_kind::warrior, "bot-000002");
	pool.add_visit("tiny", 5, build_kind::warrior, "bot-000001", {1e-300, 5e-324, 0.0, 0.0, false});   // 5e-324 is a denormal
	pool.set_clock(98765.4321);
	pool.add_death(quoted, 1023, 0, -1, 40, unicode);
	pool.add_death("huntzone1", 0, 1023, 123456, 40, controls);
	pool.add_hazard(unicode, 7, 8, 1000000, 64, quoted);
	pool.add_box_in(controls, 9, 9, odd_key, unicode);
	pool.add_leg(quoted, unicode, 1.0 / 3.0);
	pool.add_leg(quoted, unicode, 200.0 / 7.0);
	pool.add_leg_death(controls, odd_key);
	pool.add_leg_failure("aresden", "huntzone1");
	const std::string text = pool.to_file_text(1765000000);
	bool parsed = true;
	try
	{
		const auto root = nlohmann::ordered_json::parse(text);
		const auto keys_are = [](const nlohmann::ordered_json& record, const std::vector<std::string>& expected)
		{
			std::vector<std::string> found;
			for (const auto& item : record.items()) found.push_back(item.key());
			return found == expected;
		};
		const auto all_records = [&](const char* list, const std::vector<std::string>& expected)
		{
			const auto& records = root.at(list);
			return records.is_array() && !records.empty() && std::all_of(records.begin(), records.end(), [&](const auto& record) { return keys_are(record, expected); });
		};
		const nlohmann::ordered_json& spot = root.at("spots").front();
		parsed = root.at("pool_clock") == pool.clock() && text.find('\n') == std::string::npos
			&& keys_are(root, {"version", "faction", "saved_at_unix", "pool_clock", "spots", "deaths", "hazards", "box_ins", "legs"})
			&& all_records("spots", {"key", "band", "build", "seconds", "exp", "kills", "deaths", "flights", "bad_ends", "clock", "reporters", "others"})
			&& keys_are(spot.at("others"), {"seconds", "exp", "bad_ends"}) && keys_are(spot.at("reporters").front(), {"bot", "seconds", "exp", "bad_ends", "clock"})
			&& all_records("deaths", {"map", "x", "y", "killer_config", "band", "clock", "bot"})
			&& all_records("hazards", {"map", "x", "y", "config_id", "radius", "clock", "bot"})
			&& all_records("box_ins", {"map", "x", "y", "spot", "clock", "bot"})
			&& all_records("legs", {"from", "dest", "mean_seconds", "samples", "deaths", "failures", "clock"});
	}
	catch (const std::exception&)
	{
		parsed = false;
	}
	shared_pool loaded("aresden", settings);
	bool loaded_ok = true;
	try
	{
		loaded.from_file_text(text);
	}
	catch (const std::exception&)
	{
		loaded_ok = false;
	}
	const bool same = loaded.spots() == pool.spots() && loaded.deaths() == pool.deaths() && loaded.hazards() == pool.hazards()
		&& loaded.box_ins() == pool.box_ins() && loaded.legs() == pool.legs() && loaded.clock() == pool.clock()
		&& loaded.counts() == shared_counts{3, 2, 1, 1, 3};
	const spot_lore* lore = pool.find_spot(odd_key, pool.band_of(40), build_kind::mage);
	checks.expect(parsed && loaded_ok && same && lore && lore->reporters.size() == 2 && lore->others.seconds > 0.0 && lore->others.exp > 0.0
		&& lore->others.bad_ends > 0.0, "shared pool file: the text written straight into a string "
		"is valid JSON and loads back with every field equal bit for bit (record clocks, faded sums, a whole number, 1e20, a denormal, the others sums), every record with exactly its keys, names with "
		"quotes, backslashes, control characters and UTF-8 included", std::format("{} bytes", text.size()));

	// A name that is not well-formed UTF-8 is written as U+FFFD per bad byte, so the file still parses
	shared_pool broken("aresden", settings);
	const std::string bad_name = std::string("a\xFF") + "b" + "\xC0\x80" + "c" + "\xE3\x81" + "d" + "\xED\xA0\x80" + "e";   // a lone FF, an overlong NUL, a cut-off lead, a surrogate
	const std::string fixed_name = std::string("a\xEF\xBF\xBD") + "b" + "\xEF\xBF\xBD\xEF\xBF\xBD" + "c" + "\xEF\xBF\xBD\xEF\xBF\xBD" + "d"
		+ "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD" + "e";
	broken.add_death("huntzone1", 1, 1, 3, 1, bad_name);
	shared_pool reread("aresden", settings);
	bool broken_ok = true;
	try
	{
		reread.from_file_text(broken.to_file_text(1765000000));
	}
	catch (const std::exception&)
	{
		broken_ok = false;
	}
	checks.expect(broken_ok && reread.deaths().size() == 1 && reread.deaths().front().bot == fixed_name, "shared pool file: a name that is not "
		"well-formed UTF-8 (a lone 0xFF, an overlong form, a cut-off sequence, a surrogate) is written as U+FFFD per bad byte and the file "
		"still loads");
}

static void check_pool_size_limits(check_list& checks, const std::filesystem::path& config_dir)
{
	// The largest pool bots.json allows (every cap and max_reporters at its range's top), with long names and full-precision numbers
	shared_settings widest;
	widest.max_spot_records = 3500;
	widest.max_reporters = 8;
	widest.max_deaths = 3000;
	widest.max_hazards = 1000;
	widest.max_box_ins = 1000;
	widest.max_legs = 3000;
	widest.min_weight = 0.0;
	shared_pool pool("aresden", widest);
	const auto odd = [](int i) { return 600.0 / 7.0 * (1.0 + (i % 97) / 13.0); };
	for (int i = 0; i < widest.max_spot_records; ++i)
	{
		pool.set_clock(i * 0.37 + 1.0 / 3.0);
		for (int bot = 0; bot < widest.max_reporters; ++bot)
		{
			pool.add_visit(std::format("middleland_dungeon{} {},{}", i % 9, 100 + i % 300, 100 + i / 300), 180, build_kind::warrior,
				std::format("bot-{:06}", 900000 + bot), {odd(i + bot), odd(i) * 71.0, odd(bot) / 9.0, 1.0 / 7.0, (i + bot) % 3 == 0 ? 1.0 : 0.0});
		}
	}
	for (int i = 0; i < widest.max_deaths; ++i) pool.add_death("middleland_dungeon3", 1000 - i % 1000, i / 1000, 123456, 180, "bot-999999");
	for (int i = 0; i < widest.max_hazards; ++i) pool.add_hazard("middleland_dungeon4", i % 1000, (i / 1000) * 500, 100000 + i, 64, "bot-999999");
	for (int i = 0; i < widest.max_box_ins; ++i)
	{
		pool.add_box_in("middleland_dungeon5", i % 1000, i / 1000, "middleland_dungeon5 1000,1000", "bot-999999");
	}
	for (int i = 0; i < widest.max_legs; ++i)
	{
		pool.add_leg(std::format("william:cityhall_{}>middleland_dungeon{}", i % 70, i % 70), std::format("middleland_dungeon{}", i / 70 + 100), odd(i));
	}
	pool.prune();
	const std::size_t widest_bytes = pool.to_file_text(1765000000).size() + 1;
	checks.expect(pool.counts() == shared_counts{3500, 3000, 1000, 1000, 3000} && widest_bytes < shared_pool::max_file_bytes, "shared pool: the "
		"largest pool the bots.json ranges allow (3500 spots of 8 reporters, 3000 deaths, 1000 hazards, 1000 box-ins, 3000 legs, long names, "
		"full-precision numbers) stays under the file size limit", std::format("{} bytes of {}", widest_bytes, shared_pool::max_file_bytes));

	// A pool past the limit is never saved: the old file stays
	const std::filesystem::path dir = config_dir / "brain-check-shared-size";
	empty_scratch(dir);
	const shared_settings settings;
	{
		shared_store store(settings, dir, 1765000000);
		store.pool("aresden")->add_death("huntzone1", 1, 1, 3, 1, "bot-000001");
		store.save_all(1765000001);
	}
	const std::string before = read_text(dir / "aresden.json");
	bool refused_save = false;
	{
		shared_store store(settings, dir, 1765000100);
		shared_pool& big = *store.pool("aresden");
		const std::string padding(2 * 1024 * 1024, 'k');
		for (int i = 0; i < 5; ++i) big.add_visit(std::format("{}{}", padding, i), 10, build_kind::mage, "bot-000001", {1.0, 1.0, 0.0, 0.0, false});
		store.save_all(1765000101);
		refused_save = big.dirty() && read_text(dir / "aresden.json") == before;
	}
	checks.expect(refused_save && !before.empty(), "shared store: a pool over the file size limit is not saved (reported once); the old file stays "
		"and the pool stays changed in memory");
	empty_scratch(dir);
}

/// <summary>HH-0707: what a reader takes from a pool (read_shared_spot, blend_shared_prior), the tie rule of pick_spot and the four shared
/// slips (draw_shared_mistakes).</summary>
static void check_shared_reads(check_list& checks)
{
	const shared_settings settings;
	const travel_settings travel;
	hunting_spot spot;
	spot.map = "huntzone1";
	spot.x = 100;
	spot.y = 100;
	spot.width = 10;
	spot.height = 10;
	const std::string key = spot.key();
	const std::array<std::string, 3> others{"bot-000002", "bot-000003", "bot-000004"};
	const auto pooled_pool = [&](double seconds_each, double rate)
	{
		auto pool = std::make_unique<shared_pool>("aresden", settings);
		for (const std::string& bot : others) pool->add_visit(key, 25, build_kind::warrior, bot, {seconds_each, rate / 3600.0 * seconds_each, 10.0, 0.0, 0.0});
		return pool;
	};
	const auto reader_of = [](const shared_pool& pool, int number, double curiosity, double caution)
	{
		shared_reader reader;
		reader.pool = &pool;
		reader.bot = std::format("bot-{:06}", number);
		reader.number = number;
		reader.level = 25;
		reader.curiosity = curiosity;
		reader.caution = caution;
		return reader;
	};
	constexpr int reach = 12;

	// The pooled rate as a prior under the bot's own record
	const auto pool = pooled_pool(1200.0, 40000.0);
	shared_reader reader = reader_of(*pool, 1, 0.0, 0.5);
	const shared_spot_read read = read_shared_spot(reader, spot, reach);
	const double blended = blend_shared_prior(10000.0, read, travel.prior_weight_seconds);
	checks.expect(read.reporters == 3 && near_value(read.exp_rate, 40000.0) && near_value(read.support, 1.0) && near_value(read.trust, settings.shared_weight)
		&& near_value(read.effective_seconds, 1800.0) && near_value(blended, (10000.0 * 900.0 + 40000.0 * 1800.0) / 2700.0),
		"shared reads: three bots' 1 h at 40k exp/h read as support 1, trust shared_weight and 1800 s, and blend into a 10k prior as (10k x 900 + 40k x "
		"1800) / 2700", std::format("{:.0f} exp/h from {} bots, blended {:.0f}", read.exp_rate, read.reporters, blended));
	spot_stats own;
	own.map = spot.map;
	own.cell_x = spot.x;
	own.cell_y = spot.y;
	own.seconds = 20.0 * 3600.0;
	own.exp = 10000.0 * 20.0;
	const double with_own = blended_exp_per_hour(travel, blended, &own);
	const double without_own = blended_exp_per_hour(travel, blended, nullptr);
	checks.expect(std::abs(with_own - 10000.0) < 0.03 * 10000.0 && near_value(without_own, blended) && with_own < without_own / 2.0,
		"shared reads: 20 h of its own record at 10k exp/h outweighs the pooled 40k (the estimate stays within 3% of its own), where without it the "
		"estimate is the pooled blend", std::format("with own {:.0f}, without {:.0f}", with_own, without_own));

	// Nothing counted twice: the reader's own reporter entry is taken out of the spot's records
	shared_reader member = reader_of(*pool, 2, 0.0, 0.5);
	const shared_spot_read member_read = read_shared_spot(member, spot, reach);
	shared_pool alone("aresden", settings);
	alone.add_visit(key, 25, build_kind::warrior, "bot-000001", {3600.0, 40000.0, 50.0, 0.0, 0.0});
	const shared_spot_read alone_read = read_shared_spot(reader_of(alone, 1, 0.0, 0.5), spot, reach);
	checks.expect(member_read.reporters == 2 && near_value(member_read.seconds, 2400.0) && alone_read.seconds == 0.0 && alone_read.reporters == 0
		&& alone_read.effective_seconds == 0.0 && near_value(blend_shared_prior(10000.0, alone_read, travel.prior_weight_seconds), 10000.0),
		"shared reads: a reader leaves its own part out of the pool (2 of 3 bots, 2400 s) and a pool of only its own visits changes nothing",
		std::format("{} bots, {:.0f} s; own-only {:.0f} s", member_read.reporters, member_read.seconds, alone_read.seconds));

	// Support and minimum time
	const auto brief = pooled_pool(24.0, 40000.0);
	const shared_spot_read brief_read = read_shared_spot(reader_of(*brief, 1, 0.0, 0.5), spot, reach);
	shared_pool lone("aresden", settings);
	lone.add_visit(key, 25, build_kind::warrior, "bot-000002", {1200.0, 40000.0 / 3.0, 10.0, 0.0, 0.0});
	const shared_spot_read lone_read = read_shared_spot(reader_of(lone, 1, 0.0, 0.5), spot, reach);
	shared_reader lucky = reader_of(lone, 1, 0.0, 0.5);
	lucky.mistakes.lucky_report = true;
	const shared_spot_read lucky_read = read_shared_spot(lucky, spot, reach);
	checks.expect(brief_read.seconds == 72.0 && brief_read.effective_seconds == 0.0 && near_value(blend_shared_prior(10000.0, brief_read, 900.0), 10000.0),
		"shared reads: 72 s of pooled time (min_shared_seconds 300) extrapolates to nothing: the prior stands", std::format("{:.0f} s, effective {:.0f}",
		brief_read.seconds, brief_read.effective_seconds));
	checks.expect(near_value(lone_read.support, 1.0 / 3.0) && near_value(lone_read.trust, settings.shared_weight / 3.0) && near_value(lucky_read.support, 1.0)
		&& lucky_read.trust > 2.9 * lone_read.trust, "shared reads: one reporter of three needed gives a third of the trust, and a lucky report takes it as full",
		std::format("trust {:.3f}, lucky {:.3f}", lone_read.trust, lucky_read.trust));

	// Personality: curiosity trusts the pool less, caution believes its dangers more
	const shared_spot_read curious = read_shared_spot(reader_of(*pool, 1, 1.0, 0.5), spot, reach);
	auto dangerous = pooled_pool(1200.0, 40000.0);
	dangerous->add_death(spot.map, 102, 102, -1, 25, "bot-000002");
	dangerous->add_death(spot.map, 400, 400, -1, 25, "bot-000002");
	const shared_spot_read bold_read = read_shared_spot(reader_of(*dangerous, 1, 0.0, 0.0), spot, reach);
	const shared_spot_read careful_read = read_shared_spot(reader_of(*dangerous, 1, 0.0, 1.0), spot, reach);
	checks.expect(near_value(curious.trust, settings.shared_weight * (1.0 - settings.curiosity_discount)) && curious.trust < read.trust
		&& near_value(bold_read.deaths, 1.0) && near_value(bold_read.danger, 1.0 / (1.0 + settings.shared_death_scale * settings.caution_danger_base))
		&& near_value(careful_read.danger, 1.0 / (1.0 + settings.shared_death_scale)) && careful_read.danger < bold_read.danger,
		"shared reads: full curiosity cuts the pooled exp trust to 0.4 x; one death of another bot near the spot (one far away not) divides the score by 2 for "
		"a bold bot and 3 for a careful one", std::format("trust {:.2f}, danger bold {:.2f} careful {:.2f}", curious.trust, bold_read.danger, careful_read.danger));

	// Danger: its own death is its brain file's, a hazard is shared, a mistake ignores both
	const shared_spot_read own_death = read_shared_spot(reader_of(*dangerous, 2, 0.0, 1.0), spot, reach);
	dangerous->add_hazard(spot.map, 105, 105, 40, 6, "bot-000003");
	shared_reader ignoring = reader_of(*dangerous, 1, 0.0, 1.0);
	ignoring.mistakes.warning_ignored = true;
	const shared_spot_read hazard_read = read_shared_spot(reader_of(*dangerous, 1, 0.0, 1.0), spot, reach);
	const shared_spot_read ignored_read = read_shared_spot(ignoring, spot, reach);
	checks.expect(own_death.deaths == 0.0 && near_value(hazard_read.hazards, 1.0)
		&& near_value(hazard_read.danger, 1.0 / (1.0 + settings.shared_death_scale) * (1.0 - settings.hazard_spot_factor))
		&& ignored_read.danger == 1.0 && ignored_read.deaths == 0.0,
		"shared reads: a bot's own death is not read from the pool, a reported hazard over the spot takes hazard_spot_factor off, and warning_ignored reads neither",
		std::format("own {:.2f}, hazard {:.3f}, ignored {:.2f}", own_death.deaths, hazard_read.danger, ignored_read.danger));

	// Crowd, from live occupancy; it never counts the reader
	auto crowded = pooled_pool(1200.0, 40000.0);
	for (int bot = 2; bot <= 4; ++bot) crowded->occupy(key, bot);
	const shared_spot_read at_crowd = read_shared_spot(reader_of(*crowded, 1, 0.0, 0.5), spot, reach);
	const shared_spot_read in_crowd = read_shared_spot(reader_of(*crowded, 2, 0.0, 0.5), spot, reach);
	shared_reader following = reader_of(*crowded, 1, 0.0, 0.5);
	following.mistakes.crowd_follow = true;
	const shared_spot_read followed = read_shared_spot(following, spot, reach);
	checks.expect(at_crowd.others == 3 && in_crowd.others == 2 && near_value(at_crowd.crowd, 1.0 / (1.0 + settings.crowd_weight * (3 - settings.crowd_free)))
		&& read.crowd == 1.0 && near_value(followed.crowd, 1.0 + settings.crowd_weight * 3.0),
		"shared reads: three bots hunting there divide the score by 1 + crowd_weight x (3 - crowd_free), the reader is not its own crowd, and following the crowd "
		"turns it into a bonus", std::format("crowd {:.3f} with {} there, in it {} there, followed {:.2f}", at_crowd.crowd, at_crowd.others, in_crowd.others, followed.crowd));

	// A wrong band reads another level band's records
	shared_reader near_band = reader_of(*pool, 1, 0.0, 0.5);
	near_band.mistakes.wrong_band = true;
	near_band.mistakes.band_shift = 1;
	shared_reader far_band = near_band;
	far_band.mistakes.band_shift = 4;
	const shared_spot_read near_read = read_shared_spot(near_band, spot, reach);
	const shared_spot_read far_read = read_shared_spot(far_band, spot, reach);
	checks.expect(near_value(near_read.seconds, 3600.0 * settings.neighbour_band_weight) && far_read.seconds == 0.0,
		"shared reads: a band one off reads the records at neighbour_band_weight, four off reads none",
		std::format("{:.0f} s one off, {:.0f} s four off", near_read.seconds, far_read.seconds));

	// The tie rule: within spot_tie_share the nearer spot, then the emptier, never a question
	const auto rank_of = [](double score, int cost, int others)
	{
		spot_rank rank;
		rank.eligible = true;
		rank.score = score;
		rank.route_cost = cost;
		rank.pooled.others = others;
		return rank;
	};
	std::mt19937 random(5);
	const std::vector<spot_rank> close{rank_of(100.0, 5, 0), rank_of(98.5, 2, 3), rank_of(98.2, 2, 1), rank_of(90.0, 0, 0)};
	const std::vector<spot_rank> apart{rank_of(100.0, 5, 0), rank_of(96.0, 2, 3)};
	const auto nearer = pick_spot(close, 0.0, random, travel.spot_tie_share);
	const auto emptier = pick_spot(std::vector<spot_rank>{rank_of(100.0, 3, 4), rank_of(99.0, 3, 1)}, 0.0, random, travel.spot_tie_share);
	const auto better = pick_spot(apart, 0.0, random, travel.spot_tie_share);
	const auto untied = pick_spot(close, 0.0, random);
	std::array<int, 2> clone_picks{};
	const std::vector<spot_rank> clones{rank_of(100.0, 2, 1), rank_of(100.0, 2, 1)};
	for (int i = 0; i < 200; ++i) ++clone_picks[*pick_spot(clones, 0.5, random, travel.spot_tie_share)];
	checks.expect(nearer == 2 && emptier == 1 && better == 0 && untied == 0 && clone_picks[0] > 20 && clone_picks[1] > 20,
		"spot tie rule: within 3% the lower route cost wins (then the spot with fewer bots), 4% apart the better score wins, clones are drawn at random",
		std::format("picks {} {} {}, clones {}/{}", nearer.value_or(99), emptier.value_or(99), better.value_or(99), clone_picks[0], clone_picks[1]));

	// The pool's avoidance is said only when its danger alone flipped the choice, and a tied pair asks no question
	const auto dangerous_rank = [&](double score, int cost, double danger)
	{
		spot_rank rank = rank_of(score, cost, 0);
		rank.pooled.danger = danger;
		return rank;
	};
	const std::vector<spot_rank> flipped{dangerous_rank(100.0, 2, 0.5), dangerous_rank(120.0, 2, 1.0)};
	const std::vector<spot_rank> tie_only{dangerous_rank(100.0, 5, 1.0), dangerous_rank(98.0, 2, 1.0)};
	const std::vector<spot_rank> lifted_other{dangerous_rank(80.0, 2, 0.9), dangerous_rank(120.0, 2, 1.0)};
	checks.expect(spot_avoided_by_pool(flipped, 1) == 0 && !spot_avoided_by_pool(tie_only, 1) && !spot_avoided_by_pool(lifted_other, 1)
		&& !spot_avoided_by_pool(flipped, 0), "shared avoids: named when removing the danger factor would flip the choice, not when the tie rule moved it, "
		"another spot scores higher anyway, or the avoided spot is the one chosen");
	thought_stream& thought_log = thoughts();
	const thought_settings before = thought_log.settings();
	thought_log.configure(thought_settings{});
	thought_log.clear();
	const std::array<double, 2> tied_scores{68400.0, 68300.0};
	think_choice("bot-000011", "spot", tied_scores, 0, [](std::size_t i) { return i == 0 ? std::string("elvfarm 124,201") : std::string("arefarm 79,203"); }, "", "");
	const thought_reply tied = thought_log.handle("/thoughts", now_ms(), {});
	thought_log.clear();
	thought_log.configure(before);
	checks.expect(tied.body.find("picks elvfarm 124,201") != std::string::npos && tied.body.find("question") == std::string::npos,
		"spot tie: a choice of two spots 0.1% apart is logged and asks no question (make_hunt gives think_choice no close hint)");

	// The four slips: one draw a choice, none at intelligence 1
	wits sharp;
	sharp.intelligence = 1.0;
	std::mt19937 stream(9);
	const std::mt19937 untouched = stream;
	bool silent = true;
	for (int i = 0; i < 50; ++i) silent = silent && !draw_shared_mistakes(sharp, stream, settings.wrong_band_max_shift).any();
	wits novice;
	novice.intelligence = 0.0;
	std::mt19937 rolls(3);
	int band = 0;
	int lucky_count = 0;
	int ignored = 0;
	int follow = 0;
	int several = 0;
	bool shifts_ok = true;
	int slipped = 0;
	for (int i = 0; i < 2000; ++i)
	{
		const shared_mistakes mistakes = draw_shared_mistakes(novice, rolls, settings.wrong_band_max_shift);
		if (!mistakes.any()) continue;
		++slipped;
		band += mistakes.wrong_band ? 1 : 0;
		lucky_count += mistakes.lucky_report ? 1 : 0;
		ignored += mistakes.warning_ignored ? 1 : 0;
		follow += mistakes.crowd_follow ? 1 : 0;
		several += static_cast<int>(mistakes.wrong_band) + mistakes.lucky_report + mistakes.warning_ignored + mistakes.crowd_follow > 1 ? 1 : 0;
		const int shift = std::abs(mistakes.band_shift);
		shifts_ok = shifts_ok && (mistakes.wrong_band ? shift >= 1 && shift <= settings.wrong_band_max_shift : shift == 0);
	}
	checks.expect(silent && stream == untouched,
		"shared slips: at intelligence 1.0 the choice draws nothing and makes no mistake");
	checks.expect(slipped > 400 && band > 0 && lucky_count > 0 && ignored > 0 && follow > 0 && several > 0 && shifts_ok,
		"shared slips: a new player slips about 35% of choices, makes each of the four mistakes (wrong band within wrong_band_max_shift, lucky report, warning "
		"ignored, crowd follow), sometimes several", std::format("{} slips in 2000: band {}, lucky {}, ignored {}, follow {}, several {}", slipped, band,
		lucky_count, ignored, follow, several));
}

/// <summary>A world of eight maps in memory: a leads to b and c, both lead to d, d leads to e; a leads to f (random monsters) and h, both lead
/// to g: two ways of equal cost from a to d, and a cheap way and a monster-map way from a to g.</summary>
static std::optional<world_data> diamond_world()
{
	sqlite3* raw = nullptr;
	if (sqlite3_open(":memory:", &raw) != SQLITE_OK)
	{
		sqlite3_close(raw);
		return std::nullopt;
	}
	const sqlite_handle db(raw);
	const std::string sql =
		"CREATE TABLE map_teleport_locations (map_name TEXT, src_x INT, src_y INT, dest_map_name TEXT, dest_x INT, dest_y INT, teleport_index INT);"
		"CREATE TABLE maps (map_name TEXT, location_name TEXT, level_limit INT, upper_level_limit INT, random_mob_generator_enabled INT,"
		" random_mob_generator_level INT, recall_impossible INT, maximum_object INT, attack_enabled INT, is_fight_zone INT, map_type INT);"
		"CREATE TABLE active_maps (map_name TEXT, active INT);"
		"CREATE TABLE map_no_attack_areas (map_name TEXT, area_index INT, tile_x INT, tile_y INT, tile_w INT, tile_h INT);"
		"INSERT INTO maps VALUES ('a','default',0,0,0,0,0,0,1,0,0),('b','default',0,0,0,0,0,0,1,0,0),('c','default',0,0,0,0,0,0,1,0,0),"
		"('d','default',0,0,0,0,0,0,1,0,0),('e','default',0,0,0,0,0,0,1,0,0),('f','default',0,0,1,1,0,0,1,0,0),('g','default',0,0,0,0,0,0,1,0,0),"
		"('h','default',0,0,0,0,0,0,1,0,0);"
		"INSERT INTO map_teleport_locations VALUES ('a',1,1,'b',5,5,0),('a',2,2,'c',5,5,1),('b',1,1,'d',5,5,0),('c',1,1,'d',5,5,0),('d',1,1,'e',5,5,0),"
		"('a',3,3,'f',5,5,2),('f',1,1,'g',5,5,0),('a',4,4,'h',5,5,3),('h',1,1,'g',5,5,0);";
	if (sqlite3_exec(db.get(), sql.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK) return std::nullopt;
	return world_data::read(db.get());
}

static std::string route_text(const std::optional<std::vector<std::string>>& route)
{
	if (!route) return "none";
	return route->empty() ? "(here)" : join_route(*route);
}

static void check_shared_routes(check_list& checks)
{
	// HH-0699 P4 (HH-0708): door legs and hostile units the faction learned change find_map_route's costs
	const auto world = diamond_world();
	if (!world)
	{
		checks.expect(false, "shared routes: the in-memory world could not be built");
		return;
	}
	const shared_settings settings;
	const travel_settings travel;
	const std::array<std::string, 8> maps{"a", "b", "c", "d", "e", "f", "g", "h"};
	const auto route_of = [&](const std::string& from, const std::string& to, const edge_cost_fn& edges = {})
	{
		return find_map_route(*world, travel, from, to, 50, {}, edges);
	};
	const auto cost_of = [&](const std::string& from, const std::string& to, const edge_cost_fn& edges = {})
	{
		const auto route = route_of(from, to, edges);
		return route && !route->empty() ? map_route_cost(*world, travel, *route, from, edges) : 0;
	};
	const auto slow_pool = [&](double seconds, int samples)
	{
		auto pool = std::make_unique<shared_pool>("aresden", settings);
		for (int i = 0; i < samples; ++i) pool->add_leg("a", "b", seconds);
		return pool;
	};

	// No samples: today's routes and costs, for every pair, with no provider, an empty pool, a pool of other doors and one door's deaths only
	shared_pool empty("aresden", settings);
	shared_pool unrelated("aresden", settings);
	unrelated.add_leg("x", "y", 900.0);
	unrelated.add_hazard("x", 3, 3, 1, 5, "bot-x");
	unrelated.add_leg_death("x", "y");
	const edge_cost_fn none = shared_edge_costs(empty);
	const edge_cost_fn other = shared_edge_costs(unrelated);
	bool identical = !none && static_cast<bool>(other);
	std::size_t pairs = 0;
	for (const std::string& from : maps)
	{
		for (const std::string& to : maps)
		{
			++pairs;
			identical = identical && route_of(from, to) == route_of(from, to, none) && route_of(from, to) == route_of(from, to, other)
				&& cost_of(from, to) == cost_of(from, to, none) && cost_of(from, to) == cost_of(from, to, other);
		}
	}
	checks.expect(identical && route_text(route_of("a", "d")) == "b>d" && cost_of("a", "d") == 2,
		"shared routes: with no samples (no provider, an empty pool, doors and deaths of other maps) every route and cost over the "
		"world is today's", std::format("{} pairs, a>d {} cost {}", pairs, route_text(route_of("a", "d")), cost_of("a", "d")));

	// A slow learned leg changes the route; the blend is (base x prior + learned x n) / (prior + n)
	const auto slow = slow_pool(900.0, 5);
	const edge_cost_fn learned = shared_edge_costs(*slow);
	checks.expect(blend_leg_cost(settings, 900.0, 5.0, 0.0, 1) == 19 && blend_leg_cost(settings, 900.0, 5.0, 1.0, 1) == 19
		&& blend_leg_cost(settings, 0.0, 0.0, 3.0, 1) == 8 && blend_leg_cost(settings, 60.0, 100.0, 20.0, 1) == 4 && blend_leg_cost(settings, 5.0, 20.0, 0.0, 1) == 1 && blend_leg_cost(settings, 5.0, 20.0, 0.0, 3) == 3,
		"shared routes: a leg costs (door x 3 + learned x n) / (3 + n): five 900 s samples are 19, a death counts as a 300 s sample and its share of the "
		"samples times 5 joins the learned cost (19 with five slow legs and one death, 8 for three deaths alone, 4 for 100 x 60 s and 20 deaths: "
		"traffic does not close a door), and fast legs never go under the static door cost");
	shared_pool dying("aresden", settings);
	for (int i = 0; i < 3; ++i) dying.add_leg_death("a", "b");
	checks.expect(route_text(route_of("a", "d", shared_edge_costs(dying))) == "c>d" && route_text(route_of("a", "d")) == "b>d",
		"shared routes: a door where bots only die gets dearer (three deaths, no time: 8 against 1) and the route goes round it");
	checks.expect(route_text(route_of("a", "d", learned)) == "c>d" && cost_of("a", "d", learned) == 2 && route_text(route_of("a", "e", learned)) == "c>d>e"
		&& route_text(route_of("b", "d", learned)) == "d" && learned(route_edge{"a", "b", true, 1, 0}) == 19,
		"shared routes: five slow 900 s legs through b send a bot from a to d through c, and the legs elsewhere stay static",
		std::format("a>d {} cost {}, a>e {}", route_text(route_of("a", "d", learned)), cost_of("a", "d", learned), route_text(route_of("a", "e", learned))));
	const auto fast = slow_pool(5.0, 20);
	checks.expect(route_text(route_of("a", "d", shared_edge_costs(*fast))) == "b>d" && cost_of("a", "d", shared_edge_costs(*fast)) == 2,
		"shared routes: twenty 5 s legs do not make a door cheaper than the static one");

	// The monster-map surcharge stays whole under any number of fast samples; slow ones blend into the door part only
	const auto fast_mobs = slow_pool(5.0, 1);
	for (int i = 0; i < 60; ++i) fast_mobs->add_leg("a", "f", 5.0);
	const edge_cost_fn into_mobs = shared_edge_costs(*fast_mobs);
	const auto slow_mobs = std::make_unique<shared_pool>("aresden", settings);
	for (int i = 0; i < 5; ++i) slow_mobs->add_leg("a", "f", 900.0);
	const std::vector<std::string> through_mobs{"f", "g"};
	checks.expect(into_mobs(route_edge{"a", "f", true, 1, 10}) == 11 && shared_edge_costs(*slow_mobs)(route_edge{"a", "f", true, 1, 10}) == 29
		&& map_route_cost(*world, travel, through_mobs, "a", into_mobs) == map_route_cost(*world, travel, through_mobs, "a") && map_route_cost(*world, travel, through_mobs, "a") == 12
		&& route_text(route_of("a", "g", into_mobs)) == "h>g",
		"shared routes: sixty fast legs into a map with random monsters leave its passing surcharge whole (11 a door, 12 the trip), five slow ones "
		"blend only the door part (19 + 10)");

	// The leg's samples and deaths fade with the leg memory, so the route comes back
	const auto old_pool = slow_pool(900.0, 5);
	old_pool->set_clock(old_pool->leg_memory() * 12.0);
	checks.expect(route_text(route_of("a", "d", shared_edge_costs(*old_pool))) == "b>d",
		"shared routes: a slow leg's samples fade over the leg memory and the route goes back to the static one");

	// A William teleport is a leg from william:<hall>
	shared_pool william("aresden", settings);
	for (int i = 0; i < 10; ++i) william.add_leg("william:cityhall_1", "d", 600.0);
	const edge_cost_fn teleport = shared_edge_costs(william);
	shared_pool quick("aresden", settings);
	for (int i = 0; i < 10; ++i) quick.add_leg("william:cityhall_1", "d", 5.0);
	checks.expect(teleport(route_edge{"william:cityhall_1", "d", false, 3, 0}) == 16 && teleport(route_edge{"william:cityhall_2", "d", false, 3, 0}) == 3
		&& shared_edge_costs(quick)(route_edge{"william:cityhall_1", "d", false, 3, 0}) == 3,
		"shared routes: ten 600 s William teleports cost (3 x 3 + 20 x 10) / 13 = 16 against the static 3, another hall's stay 3, and ten 5 s ones "
		"never go under 3");

	// A fresh hostile-unit sighting on a map passed through adds hazard_map_cost, once however many; the goal map and a faded one add nothing
	shared_pool seen("aresden", settings);
	seen.add_hazard("b", 10, 10, 7, 5, "bot-1");
	seen.add_hazard("b", 40, 40, 8, 5, "bot-2");
	const edge_cost_fn hazard = shared_edge_costs(seen);
	shared_pool goal_seen("aresden", settings);
	goal_seen.add_hazard("d", 10, 10, 7, 5, "bot-1");
	const edge_cost_fn goal_hazard = shared_edge_costs(goal_seen);
	shared_pool faded("aresden", settings);
	faded.add_hazard("b", 10, 10, 7, 5, "bot-1");
	faded.set_clock(settings.hazard_memory_minutes * 60.0 * 20.0);
	const int added = static_cast<int>(settings.hazard_map_cost);
	checks.expect(hazard(route_edge{"a", "b", true, 1, 0}) == 1 + added && hazard(route_edge{"a", "b", false, 1, 0}) == 1 && hazard(route_edge{"a", "c", true, 1, 0}) == 1
		&& route_text(route_of("a", "d", hazard)) == "c>d" && cost_of("a", "d", hazard) == 2 && route_text(route_of("a", "d", goal_hazard)) == "b>d"
		&& shared_edge_costs(faded)(route_edge{"a", "b", true, 1, 0}) == 1,
		"shared routes: fresh hostile units on b add hazard_map_cost once to the step through it (not arriving there, not on other maps, nothing "
		"once faded) and send the route through c", std::format("a>d {} cost {}", route_text(route_of("a", "d", hazard)), cost_of("a", "d", hazard)));

	// A bot's own leg is one sample in the pool (legs keep no reporters: it has no leg record of its own to count twice)
	shared_pool shared("aresden", settings);
	shared_reporter carol("bot-000009", 9);
	carol.set_pool(&shared);
	carol.leg_started("a", "b", 0);
	carol.leg_arrived("b", 25000);
	const leg_lore* own = shared.find_leg("a", "b");
	checks.expect(own && near_value(own->samples, 1.0) && near_value(own->mean_seconds, 25.0) && blend_leg_cost(settings, own->mean_seconds, own->samples, 0.0, 1) == 1,
		"shared routes: a bot's own door leg is one sample in the pool, read once by itself and by others (the pool keeps no leg reporters)");

	// The thought: only when the learned costs changed the route, and only for a provider
	const auto changed = route_change_note(*world, travel, "a", "d", 50, {}, learned, *route_of("a", "d", learned));
	shared_pool slow_c("aresden", settings);
	for (int i = 0; i < 5; ++i) slow_c.add_leg("a", "c", 900.0);
	const edge_cost_fn off_route = shared_edge_costs(slow_c);
	shared_pool both("aresden", settings);
	for (int i = 0; i < 5; ++i)
	{
		both.add_leg("a", "b", 900.0);
		both.add_leg("a", "c", 900.0);
	}
	const edge_cost_fn both_slow = shared_edge_costs(both);
	const auto by_hazard = route_change_note(*world, travel, "a", "d", 50, {}, hazard, *route_of("a", "d", hazard));
	checks.expect(changed && changed->starts_with("shared: route to d via c>d instead of b>d") && changed->find("learned leg times") != std::string::npos
		&& by_hazard && by_hazard->find("hostile units seen") != std::string::npos && !route_change_note(*world, travel, "a", "d", 50, {}, none, *route_of("a", "d"))
		&& !route_change_note(*world, travel, "a", "d", 50, {}, off_route, *route_of("a", "d", off_route))
		&& !route_change_note(*world, travel, "a", "d", 50, {}, both_slow, *route_of("a", "d", both_slow))
		&& !route_change_note(*world, travel, "d", "e", 50, {}, learned, *route_of("d", "e", learned)),
		"shared routes: the \"shared: route\" thought is said only when the learned costs changed the route: not with no provider, a slow door off "
		"the route, every way slow, or a trip they do not touch", changed.value_or("none"));
}

void check_shared(check_list& checks, const std::filesystem::path& config_dir)
{
	check_shared_routes(checks);
	check_shared_reads(checks);
	check_pool_size_limits(checks, config_dir);
	check_pool_fading(checks);
	check_reporter(checks);
	check_pool_caps(checks);
	check_pool_text_round_trip(checks);
	check_pool_file_input(checks);
	check_store_files(checks, config_dir);
}

void check_shared_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167 (HH-0699): every shared key is written with its default on a first run, read when tuned and range-checked
	const std::filesystem::path dir = config_dir / "brain-check-shared-config";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	const std::string written = read_text(dir / "bots.json");
	const auto load = [&dir](std::string_view text)
	{
		write_text(dir / "bots.json", std::format("{}\n", text));
		return load_or_create_config(dir);
	};
	constexpr std::array keys{"enabled", "dir", "save_seconds", "lock_stale_seconds", "level_band_width", "neighbour_band_weight",
		"spot_memory_hours", "danger_memory_hours", "hazard_memory_minutes", "box_in_memory_hours", "leg_memory_hours", "min_weight",
		"max_reporters", "shared_weight", "max_shared_seconds", "min_support", "curiosity_discount", "caution_danger_base",
		"caution_danger_weight", "shared_death_scale", "shared_bad_end_weight", "hazard_spot_factor", "hazard_map_cost", "crowd_weight",
		"crowd_free", "leg_seconds_per_cost", "leg_prior_samples", "leg_window_samples", "leg_death_cost", "failed_leg_seconds",
		"max_leg_seconds", "max_spot_records", "max_deaths", "max_hazards", "max_box_ins", "max_legs", "note_share", "min_shared_seconds",
		"shared_flight_weight", "bad_end_confidence_seconds", "wrong_band_max_shift"};
	std::size_t present = 0;
	std::size_t written_keys = 0;
	try
	{
		const nlohmann::ordered_json shared = nlohmann::ordered_json::parse(written).at("shared");
		written_keys = shared.size();
		for (const char* key : keys) present += shared.contains(key) ? 1 : 0;
	}
	catch (const std::exception&)
	{
		present = 0;
	}
	const auto tuned = load("{\"shared\": {\"enabled\": false, \"dir\": \"pools\", \"save_seconds\": 30, \"lock_stale_seconds\": 90, "
		"\"level_band_width\": 5, \"hazard_memory_minutes\": 10, \"max_reporters\": 4, \"max_legs\": 50, \"note_share\": 0.2}}");
	const auto fast_save = load("{\"shared\": {\"save_seconds\": 5}}");
	const auto stale_under_save = load("{\"shared\": {\"save_seconds\": 600, \"lock_stale_seconds\": 1199}}");
	const auto no_reporters = load("{\"shared\": {\"max_reporters\": 0}}");
	const auto no_dir = load("{\"shared\": {\"dir\": \"\"}}");
	const auto heavy_weight = load("{\"shared\": {\"min_weight\": 0.6}}");
	const auto many_reporters = load("{\"shared\": {\"max_reporters\": 9}}");
	const auto many_spots = load("{\"shared\": {\"max_spot_records\": 3501}}");
	const auto many_deaths = load("{\"shared\": {\"max_deaths\": 3001}}");
	const auto far_band = load("{\"shared\": {\"wrong_band_max_shift\": 21}}");
	const auto wide_tie = load("{\"travel\": {\"spot_tie_share\": 0.6}}");
	const auto tie_off = load("{\"travel\": {\"spot_tie_share\": 0}}");
	const shared_settings defaults;
	const bool created_ok = created && created->shared.enabled && created->shared.dir == defaults.dir && created->shared.save_seconds == defaults.save_seconds
		&& created->shared.max_spot_records == defaults.max_spot_records && created->shared.note_share == defaults.note_share
		&& present == keys.size() && written_keys == keys.size();
	const shared_settings* s = tuned ? &tuned->shared : nullptr;
	const bool tuned_ok = s && !s->enabled && s->dir == "pools" && s->save_seconds == 30 && s->lock_stale_seconds == 90 && s->level_band_width == 5
		&& s->hazard_memory_minutes == 10.0 && s->max_reporters == 4 && s->max_legs == 50 && s->note_share == 0.2;
	checks.expect(created_ok && tuned_ok && !fast_save && !stale_under_save && !no_reporters && !no_dir && !heavy_weight && !many_reporters
		&& !many_spots && !many_deaths && !far_band && !wide_tie && tie_off && tie_off->travel.spot_tie_share == 0.0,
		"shared config: a first run writes all 41 shared keys with their defaults, tuned keys are read; a save "
		"under 10 s, a lock staleness under twice save_seconds, 0 or 9 reporters, 3501 spot records, 3001 deaths, an empty dir or a min_weight "
		"over 0.5 fails the load", std::format("{} of {} keys written", present, keys.size()));
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

} // namespace hb::bot_host
