// bot_reports_check.cpp: HH-0735's offline checks (the dedupe key, the file names, repeat merging, the bounds, the throttled atomic
// writes, a reload, the detectors' gates and norms, and the bots.json keys), run by --brain-check in a scratch folder under the config
// folder. Notes: bot_brain_check.h.

#include "bot_brain_check.h"
#include "bot_platform.h"
#include "bot_population.h"
#include "bot_reports.h"
#include "bot_thoughts.h"
#include "json.hpp"
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace hb::bot_host
{

using report_json = nlohmann::ordered_json;

/// <summary>The report files (*.json) directly in dir, by name.</summary>
static std::vector<std::filesystem::path> report_files_in(const std::filesystem::path& dir)
{
	std::vector<std::filesystem::path> files;
	std::error_code ec;
	for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
	{
		std::error_code type_ec;
		if (it->is_regular_file(type_ec)) files.push_back(it->path());
	}
	return files;
}

/// <summary>A report file parsed; a discarded value when it does not parse.</summary>
static report_json read_report(const std::filesystem::path& file)
{
	std::ifstream in(file, std::ios::binary);
	const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	return report_json::parse(text, nullptr, false);
}

/// <summary>An empty scratch folder for one check.</summary>
static std::filesystem::path fresh_folder(const std::filesystem::path& config_dir, std::string_view name)
{
	const std::filesystem::path dir = config_dir / "brain-check-reports" / name;
	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	std::filesystem::create_directories(dir, ec);
	return dir;
}

static void check_report_keys(check_list& checks)
{
	const std::string stat = normalize_report_fact("Stat request +3 STR  refused (pool now 5, str 10); refusal 2 of 3");
	checks.expect(stat == "stat request +# str refused (pool now #, str #); refusal # of #", "reports: a fact normalizes to lowercase with its "
		"numbers as # and its spaces collapsed", stat);
	const std::string ids = normalize_report_fact("bot-000123 at elvbrk22 (123,45): message 0x0A0B/0x00FF, 12.5 s\x01\xC3\xA9");
	checks.expect(ids == "bot-# at elvbrk22 (#,#): message #/#, #.# s???", "reports: ids and 0x numbers become #, a map name's digits stay, "
		"control and non-ASCII bytes are ?", ids);
	const std::string long_fact = normalize_report_fact(std::string(1000, 'a'));
	checks.expect(long_fact.size() == 240, "reports: a normalized fact is at most 240 characters", std::to_string(long_fact.size()));

	const std::string a = report_key(report_kind::game_bug, "refused:stat", {}, "stat request +3 str refused (pool now 5)");
	const std::string b = report_key(report_kind::game_bug, "refused:stat", {}, "stat request +1 str refused (pool now 12)");
	const std::string c = report_key(report_kind::game_bug, "refused:stat", {}, "stat request +1 vit refused (pool now 12)");
	const std::string d = report_key(report_kind::game_bug, "no_spot", {}, "no reachable hunting spot from elvbrk21 at level 30");
	const std::string e = report_key(report_kind::game_bug, "no_spot", {}, "no reachable hunting spot from elvbrk22 at level 30");
	const std::string f = report_key(report_kind::game_bug, "terrain:map_mismatch", "middleland", "x");
	const std::string g = report_key(report_kind::game_bug, "terrain:map_mismatch", "aresden", "x");
	checks.expect(a == b && a != c && d != e && f != g, "reports: facts that differ only in numbers share a key; another stat, map floor or "
		"subject does not", a);

	const std::string name = report_file_name(report_kind::game_bug, "refused:stat", a);
	checks.expect(name == report_file_name(report_kind::game_bug, "refused:stat", b) && name.starts_with("game_bug-refused_stat-")
		&& name.ends_with(".json") && name.size() == std::string_view("game_bug-refused_stat-").size() + 16 + 5
		&& name != report_file_name(report_kind::game_bug, "refused:stat", c), "reports: the file name is kind, topic slug and a 16-digit "
		"FNV-1a of the key, the same for the same key", name);
	// FNV-1a 64 of "" is its offset basis: the hash is the fixed one, not the platform's std::hash
	checks.expect(report_file_name(report_kind::bot_bug, "", "") == "bot_bug-finding-cbf29ce484222325.json", "reports: the name's hash is "
		"FNV-1a 64 (stable across runs and platforms)", report_file_name(report_kind::bot_bug, "", ""));

	checks.expect(classify_report("refused:charged_teleport_2") == report_kind::game_bug && classify_report("unanswered:step") == report_kind::game_bug
		&& classify_report("terrain:map_mismatch") == report_kind::game_bug && classify_report("unread_message") == report_kind::game_bug
		&& classify_report("balance:exp") == report_kind::balance && classify_report("exploit:dupe") == report_kind::exploit
		&& classify_report("exception") == report_kind::bot_bug && classify_report("unkillable") == report_kind::bot_bug
		&& classify_report("something_new") == report_kind::bot_bug, "reports: topics sort into game_bug, bot_bug, balance and exploit");
	checks.expect(report_kind_of("balance") == report_kind::balance && !report_kind_of("other"), "reports: a kind round-trips its name");
}

static void check_report_merging(check_list& checks, const std::filesystem::path& config_dir)
{
	const std::filesystem::path dir = fresh_folder(config_dir, "merge");
	report_settings settings;
	settings.max_examples = 3;
	settings.thought_lines = 0;
	settings.flush_seconds = 5;
	report_book book;
	book.file("bot-000001", report_input{report_kind::game_bug, "refused:stat", "ignored before configure", {}, {}, {}, {}}, 1000);
	book.configure(settings, dir);
	checks.expect(book.enabled() && book.size() == 0 && book.flush() == 0, "reports: a finding filed before configure is dropped");
	book.set_locator([](std::string_view account) -> std::optional<report_where>
	{
		if (account != "bot-000002") return std::nullopt;
		report_where where;
		where.map = "middleland";
		where.x = 120;
		where.y = 75;
		where.level = 42;
		where.build = "mage";
		return where;
	});

	const std::int64_t t0 = unix_ms_now();   // real time: flush_if_due stamps the host lock with it, and a stale stamp would free the lock
	for (int i = 0; i < 5; ++i)
	{
		const std::string fact = std::format("stat request +{} str refused (pool now {})", i + 1, 10 - i);
		book.file(i < 3 ? "bot-000001" : "bot-000002", report_input{report_kind::game_bug, "refused:stat", fact, "is this rule known",
			"asked to add str", "SettingFailed", {}}, t0 + i * 1000);
	}
	book.file("bot-000003", report_input{report_kind::bot_bug, "exception", "bad \x01 text \xFF here", {}, {}, {}, {}}, t0 + 6000);
	checks.expect(book.size() == 2, "reports: five repeats of a finding are one report; another finding is a second", std::to_string(book.size()));
	const std::size_t written = book.flush();
	const auto files = report_files_in(dir);
	const auto writing = report_files_in(dir / ".writing");
	const bool only_lock = writing.size() == 1 && writing.front().filename() == "host.lock";
	checks.expect(written == 2 && files.size() == 2 && only_lock, "reports: a flush writes one file per report and leaves no temporary "
		"(only the host lock is in .writing)", std::format("{} written, {} files, {} in .writing", written, files.size(), writing.size()));

	const std::filesystem::path stat_file = dir / report_file_name(report_kind::game_bug, "refused:stat",
		report_key(report_kind::game_bug, "refused:stat", {}, "stat request +1 str refused (pool now 10)"));
	const report_json stat = read_report(stat_file);
	const bool parsed = !stat.is_discarded() && stat.is_object();
	checks.expect(parsed && stat.value("kind", "") == "game_bug" && stat.value("count", 0) == 5 && stat.value("bot_count", 0) == 2
		&& stat.value("last_bot", "") == "bot-000002" && stat["examples"].size() == 3 && stat.value("first_seen_ms", std::int64_t{0}) == t0
		&& stat.value("last_seen_ms", std::int64_t{0}) == t0 + 4000 && stat.value("fact", "") == "stat request +5 str refused (pool now 6)",
		"reports: repeats merge into count, distinct bots, first and last seen, the newest fact and the newest max_examples examples",
		parsed ? stat.dump().substr(0, 300) : "missing or unparsable");
	const bool located = parsed && stat["examples"].back().value("map", "") == "middleland" && stat["examples"].back().value("x", 0) == 120
		&& stat["examples"].back().value("level", 0) == 42 && stat["examples"].back().value("answer", "") == "SettingFailed"
		&& !stat["examples"].front().contains("map");
	checks.expect(located, "reports: an example carries where the locator put the bot, what it did and what the server answered");
	std::string head;
	{
		std::ifstream in(stat_file, std::ios::binary);
		std::string line;
		for (int i = 0; i < 4 && std::getline(in, line); ++i) head += line;
	}
	checks.expect(head.find("\"kind\"") != std::string::npos && head.find("\"fact\"") != std::string::npos
		&& head.find("\"count\"") != std::string::npos, "reports: kind, fact and count are the file's first lines (the dashboard's head)", head);
	const report_json odd = read_report(dir / report_file_name(report_kind::bot_bug, "exception",
		report_key(report_kind::bot_bug, "exception", {}, "bad \x01 text \xFF here")));
	checks.expect(!odd.is_discarded() && odd.value("fact", "") == "bad ? text ? here", "reports: control and non-ASCII bytes are written as ?, "
		"so the file is always valid JSON", odd.is_discarded() ? "unparsable" : odd.value("fact", ""));

	// Throttled: a change inside flush_seconds is not written; after them it is
	book.flush_if_due(t0 + 10000);   // the first due flush (nothing changed since the last write)
	book.file("bot-000001", report_input{report_kind::game_bug, "refused:stat", "stat request +9 str refused (pool now 1)", {}, {}, {}, {}},
		t0 + 11000);
	book.flush_if_due(t0 + 12000);
	const std::int64_t held = read_report(stat_file).value("count", 0);
	book.flush_if_due(t0 + 16000);
	const std::int64_t written_later = read_report(stat_file).value("count", 0);
	checks.expect(held == 5 && written_later == 6, "reports: changes are written every flush_seconds, not on every repeat",
		std::format("count on disk {} inside the window, {} after", held, written_later));

	// One host per folder: a second book is refused while the first holds the lock, keeps trying at each due flush, and takes the lock
	// (and the files) once the first closes
	report_book again;
	again.configure(settings, dir);
	const bool refused = !again.enabled();
	const std::int64_t now = unix_ms_now();
	again.flush_if_due(now);
	const bool still_refused = !again.enabled();
	book.close();
	const bool released = !std::filesystem::exists(dir / ".writing" / "host.lock") && !book.enabled();
	again.flush_if_due(now + 1000);   // inside flush_seconds: no try yet
	const bool waited = !again.enabled();
	again.flush_if_due(now + 6000);
	checks.expect(refused && still_refused && released && waited && again.enabled() && again.size() == 2, "reports: a folder whose lock "
		"another book holds is refused; close() lets the lock go and the waiting book takes it at its next due flush, with the files");

	// The 2-hourly recycle kills the host (no close()) and starts the next within a minute: a fresh lock whose process is gone is free
	constexpr std::uint32_t gone_pid = 4'000'000'001u;   // above every pid_max and every Windows process id seen
	const std::filesystem::path killed_dir = fresh_folder(config_dir, "killed");
	std::filesystem::create_directories(killed_dir / ".writing");
	{
		std::ofstream lock(killed_dir / ".writing" / "host.lock", std::ios::binary);
		lock << "0123456789abcdef " << unix_ms_now() - 20000 << ' ' << gone_pid << '\n';
	}
	report_book successor;
	successor.configure(settings, killed_dir);
	// INT32_MAX - 1 fits a pid_t, so on Linux the answer comes from kill() itself (above it the helper answers before the call)
	constexpr std::uint32_t free_pid = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max() - 1);
	checks.expect(process_alive(current_process_id()) && !process_alive(gone_pid) && !process_alive(free_pid) && !process_alive(0)
		&& successor.enabled(), "reports: a host killed 20 s ago (its lock fresh, its process gone) does not keep the next host's reports off");

	// Every heartbeat reads the lock first: one another host has taken turns this book off (and it waits for the lock again)
	{
		std::ofstream lock(killed_dir / ".writing" / "host.lock", std::ios::binary | std::ios::trunc);
		lock << "fedcba9876543210 " << unix_ms_now() << ' ' << current_process_id() << '\n';
	}
	successor.flush_if_due(unix_ms_now() + 10000);
	checks.expect(!successor.enabled(), "reports: a book whose lock another host has taken stops filing at its next heartbeat");

	// ... and takes it back at a due flush once that host's process is gone
	const auto steal = [&killed_dir](std::uint32_t pid)
	{
		std::ofstream lock(killed_dir / ".writing" / "host.lock", std::ios::binary | std::ios::trunc);
		lock << "fedcba9876543210 " << unix_ms_now() << ' ' << pid << '\n';
	};
	steal(gone_pid);
	successor.flush_if_due(unix_ms_now() + 20000);
	const bool taken_back = successor.enabled();

	// A host that lost the folder while it stalled writes nothing at close(): the new holder's files stay as they are
	successor.file("bot-000009", report_input{report_kind::bot_bug, "stalled", "found while stalled", {}, {}, {}, {}}, unix_ms_now());
	steal(current_process_id());
	successor.close();
	checks.expect(taken_back && !successor.enabled() && report_files_in(killed_dir).empty(), "reports: a book takes its folder back once the "
		"other host's process is gone, and a book that lost the lock writes nothing at close()",
		std::format("taken back {}, {} files", taken_back, report_files_in(killed_dir).size()));

	// A restart loads the files: the count goes on and no second file appears
	again.file("bot-000004", report_input{report_kind::game_bug, "refused:stat", "stat request +2 str refused (pool now 3)", {}, {}, {}, {}},
		t0 + 20000);
	again.flush();
	const report_json reloaded = read_report(stat_file);
	checks.expect(again.size() == 2 && report_files_in(dir).size() == 2 && reloaded.value("count", 0) == 7 && reloaded.value("bot_count", 0) == 3
		&& reloaded.value("first_seen_ms", std::int64_t{0}) == t0, "reports: a restart loads the reports, so counts, bots and first seen go on "
		"in the same file", std::format("{} reports, count {}", again.size(), reloaded.value("count", 0)));
}

static void check_report_bounds(check_list& checks, const std::filesystem::path& config_dir)
{
	const std::filesystem::path dir = fresh_folder(config_dir, "bounds");
	{
		std::ofstream junk(dir / "not-a-report.json", std::ios::binary);
		junk << "{ this is not json";
	}
	report_settings settings;
	settings.max_files = 10;
	settings.max_examples = 1;
	settings.max_bots_listed = 2;
	settings.thought_lines = 0;
	report_book book;
	book.configure(settings, dir);
	const std::int64_t t0 = 1'765'000'000'000;
	for (int i = 0; i < 15; ++i)
	{
		book.file(std::format("bot-{:06}", i), report_input{report_kind::bot_bug, std::format("bound_{}", static_cast<char>('a' + i)), "a finding",
			{}, {}, {}, {}}, t0 + i);
	}
	for (int i = 0; i < 5; ++i)
	{
		book.file(std::format("bot-{:06}", 100 + i), report_input{report_kind::bot_bug, "bound_a", "a finding", {}, {}, {}, {}}, t0 + 100 + i);
	}
	book.flush();
	const report_json first = read_report(dir / report_file_name(report_kind::bot_bug, "bound_a",
		report_key(report_kind::bot_bug, "bound_a", {}, "a finding")));
	checks.expect(book.size() == 10 && report_files_in(dir).size() == 11, "reports: past max_files a new finding is not filed (the old files "
		"stay; one that does not parse is left alone)", std::format("{} reports, {} files", book.size(), report_files_in(dir).size()));
	checks.expect(!first.is_discarded() && first.value("count", 0) == 6 && first.value("bot_count", 0) == 6 && first["bots"].size() == 2
		&& first["examples"].size() == 1, "reports: a full book still updates its reports; bots listed and examples keep their bounds",
		first.is_discarded() ? "unparsable" : first.dump().substr(0, 200));

	// A reload keeps the stored bot_count (only max_bots_listed names were written) and leaves a second file with the same key alone
	book.close();
	const std::filesystem::path first_file = dir / report_file_name(report_kind::bot_bug, "bound_a",
		report_key(report_kind::bot_bug, "bound_a", {}, "a finding"));
	std::error_code ec;
	std::filesystem::copy_file(first_file, dir / "a-copy.json", ec);
	report_book reloaded;
	reloaded.configure(settings, dir);
	reloaded.file("bot-000200", report_input{report_kind::bot_bug, "bound_a", "a finding", {}, {}, {}, {}}, t0 + 200);
	reloaded.flush();
	// Which of the two loads first is the folder's order; the other is left alone at its old count
	const report_json one = read_report(first_file);
	const report_json two = read_report(dir / "a-copy.json");
	const report_json& updated = one.value("count", 0) == 7 ? one : two;
	const report_json& left = one.value("count", 0) == 7 ? two : one;
	checks.expect(reloaded.size() == 10 && updated.value("count", 0) == 7 && updated.value("bot_count", 0) == 6 && left.value("count", 0) == 6,
		"reports: a reload never shrinks bot_count, and a file repeating another's key is left alone", std::format("{} reports, counts {} and "
		"{}, bot_count {}", reloaded.size(), one.value("count", 0), two.value("count", 0), updated.value("bot_count", 0)));
	reloaded.close();

	report_settings off;
	off.enabled = false;
	report_book disabled;
	const std::filesystem::path off_dir = fresh_folder(config_dir, "off");
	disabled.configure(off, off_dir);
	disabled.file("bot-000001", report_input{report_kind::bot_bug, "x", "y", {}, {}, {}, {}}, t0);
	checks.expect(!disabled.enabled() && disabled.flush() == 0 && report_files_in(off_dir).empty(), "reports: reports.enabled off files nothing");
}

static void check_report_detectors(check_list& checks, const std::filesystem::path& config_dir)
{
	report_settings settings;
	settings.repeat_window_seconds = 60;
	settings.balance_warmup_minutes = 0.0;
	report_book book;
	book.configure(settings, fresh_folder(config_dir, "detectors"));
	const std::int64_t t0 = unix_ms_now();
	const bool gate = !book.repeated("bot-1", "refused:x", 3, t0) && !book.repeated("bot-1", "refused:x", 3, t0 + 1000)
		&& !book.repeated("bot-2", "refused:x", 3, t0 + 1500) && book.repeated("bot-1", "refused:x", 3, t0 + 2000)
		&& !book.repeated("bot-1", "refused:x", 3, t0 + 3000);
	const bool window = !book.repeated("bot-3", "refused:y", 2, t0) && !book.repeated("bot-3", "refused:y", 2, t0 + 61000)
		&& book.repeated("bot-3", "refused:y", 2, t0 + 62000);
	checks.expect(gate && window, "reports: a detector's gate opens on the threshold-th repeat for one bot inside the window, then counts afresh");

	const auto judge = [&](report_book& on, std::string_view what, double rate) { return on.judge_rate(what, rate, 4.0, 10, t0); };
	for (int i = 0; i < 10; ++i) (void)judge(book, "exp|2", 1000.0);
	const auto normal = judge(book, "exp|2", 3000.0);
	const auto high = judge(book, "exp|2", 9000.0);
	const auto early = judge(book, "exp|3", 1e9);
	checks.expect(!normal && high && *high == 1000.0 && !early, "reports: a rate above ratio times its band's median is judged (after "
		"min_samples)", high ? std::format("median {:.0f}", *high) : "not judged");
	// The high rates become the norm when they keep coming: each joins capped at ratio times the median, so the median climbs
	int judged = 0;
	for (int i = 0; i < 60; ++i) judged += judge(book, "exp|2", 9000.0) ? 1 : 0;
	const bool caught_up = !judge(book, "exp|2", 9000.0);
	checks.expect(judged > 0 && judged < 60 && caught_up, "reports: a balance norm catches up with a lasting change", std::format("{} of 60 "
		"judged before the norm caught up", judged));
	const bool once = book.first_in_window("bot-1", "balance:exp|x", t0) && !book.first_in_window("bot-1", "balance:exp|x", t0 + 30000)
		&& book.first_in_window("bot-1", "balance:exp|x", t0 + 61000);
	checks.expect(once, "reports: a detector's log line comes once per repeat window");
	book.close();

	report_settings warming = settings;
	warming.balance_warmup_minutes = 30.0;
	report_book cold;
	cold.configure(warming, fresh_folder(config_dir, "warmup"));
	for (int i = 0; i < 10; ++i) (void)judge(cold, "exp|2", 1000.0);
	const bool warm_early = !judge(cold, "exp|2", 9000.0);
	const bool warm_later = cold.judge_rate("exp|2", 50000.0, 4.0, 10, t0 + 31 * 60000).has_value();
	checks.expect(warm_early && warm_later, "reports: no visit is judged inside balance_warmup_minutes of the start");
	cold.close();
}

void check_reports(check_list& checks, const std::filesystem::path& config_dir)
{
	check_report_keys(checks);
	check_report_merging(checks, config_dir);
	check_report_bounds(checks, config_dir);
	check_report_detectors(checks, config_dir);
}

void check_report_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167 (HH-0735): the reports keys are written with their defaults on a first run, read when tuned and range-checked
	const std::filesystem::path dir = config_dir / "brain-check-reports" / "config";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto tuned = load("{\"reports\": {\"dir\": \"r2\", \"enabled\": false, \"flush_seconds\": 30, \"max_files\": 50, \"max_examples\": 5, "
		"\"thought_lines\": 0, \"max_bots_listed\": 10, \"repeat_window_seconds\": 120, \"detect_refusals\": false, \"refusal_repeats\": 7, "
		"\"ignore_refusals\": [\"retrieve\"], \"detect_unanswered\": false, \"unanswered_repeats\": 9, \"detect_terrain\": false, "
		"\"terrain_repeats\": 4, \"detect_balance\": false, \"balance_level_band\": 20, \"balance_min_minutes\": 10, \"balance_min_samples\": 30, "
		"\"balance_exp_ratio\": 6, \"balance_gold_ratio\": 8, \"balance_min_gold_per_hour\": 500}}");
	const auto no_examples = load("{\"reports\": {\"max_examples\": 0}}");
	const auto few_files = load("{\"reports\": {\"max_files\": 5}}");
	const auto low_ratio = load("{\"reports\": {\"balance_exp_ratio\": 1.0}}");
	const auto floors = load("{\"reports\": {\"balance_min_exp_per_hour\": 250, \"balance_warmup_minutes\": 5}}");
	const auto catch_up = load("{\"population\": {\"max_catch_up_ticks\": 7}}");
	const auto catch_up_high = load("{\"population\": {\"max_catch_up_ticks\": 51}}");
	std::filesystem::remove(dir / "bots.json", ec);

	const report_settings defaults;
	checks.expect(created.has_value() && written.find("\"flush_seconds\"") != std::string::npos && written.find("\"ignore_refusals\"") != std::string::npos
		&& written.find("\"balance_exp_ratio\"") != std::string::npos && created->reports.max_files == defaults.max_files
		&& created->reports.ignore_refusals == defaults.ignore_refusals, "reports config: a first run writes the reports keys with their defaults");
	const report_settings* t = tuned ? &tuned->reports : nullptr;
	checks.expect(t && t->dir == "r2" && !t->enabled && t->flush_seconds == 30 && t->max_files == 50 && t->max_examples == 5 && t->thought_lines == 0
		&& t->max_bots_listed == 10 && t->repeat_window_seconds == 120 && !t->detect_refusals && t->refusal_repeats == 7
		&& t->ignore_refusals == std::vector<std::string>{"retrieve"} && !t->detect_unanswered && t->unanswered_repeats == 9 && !t->detect_terrain
		&& t->terrain_repeats == 4 && !t->detect_balance && t->balance_level_band == 20 && t->balance_min_minutes == 10.0
		&& t->balance_min_samples == 30 && t->balance_exp_ratio == 6.0 && t->balance_gold_ratio == 8.0 && t->balance_min_gold_per_hour == 500.0,
		"reports config: every key is read when tuned");
	checks.expect(floors && floors->reports.balance_min_exp_per_hour == 250.0 && floors->reports.balance_warmup_minutes == 5.0 && catch_up
		&& catch_up->population.max_catch_up_ticks == 7 && created && created->population.max_catch_up_ticks == 2
		&& written.find("\"max_catch_up_ticks\"") != std::string::npos, "reports config: the balance floors and population.max_catch_up_ticks "
		"(HH-0721) are written and read");
	checks.expect(!no_examples && !few_files && !low_ratio && !catch_up_high, "reports config: a value outside its range fails the load");
}

void check_login_batches(check_list& checks, const std::filesystem::path& config_dir)
{
	// A target that always asks for another login: each login happens the moment the schedule allows it
	const auto simulate = [](const population_settings& settings, int logins, double factor)
	{
		std::vector<bot_time> times;
		login_batch batch;
		bot_time at = 0;
		for (int i = 0; i < logins; ++i)
		{
			times.push_back(at);
			at = record_batch_login(settings, batch, at, factor);
		}
		return times;
	};
	population_settings three;
	three.login_batch_size = 3;
	three.login_batch_minutes = 5.0;
	three.login_batch_spacing_seconds = 3.0;
	const std::vector<bot_time> expected{0, 3000, 6000, 300000, 303000, 306000, 600000};
	checks.expect(simulate(three, 7, 1.0) == expected, "login batches: 3 every 5 minutes with 3 s spacing log in at 0, 3, 6 s, 5:00, 5:03, 5:06, 10:00");
	const auto jittered = simulate(three, 7, 1.5);
	checks.expect(jittered[1] == 4500 && jittered[3] == 300000 && jittered[4] == 304500, "login batches: the spacing factor stretches the gaps "
		"inside a batch but not the batch starts");

	population_settings tight = three;
	tight.login_batch_spacing_seconds = 200.0;
	const std::vector<bot_time> clipped{0, 200000, 300000, 500000, 600000};
	checks.expect(simulate(tight, 5, 1.0) == clipped, "login batches: a spacing that overruns the batch period never pushes a login past the next batch");

	login_batch late;
	record_batch_login(three, late, 0, 1.0);
	const bot_time after_idle = record_batch_login(three, late, 1000000, 1.0);
	checks.expect(late.started_ms == 1000000 && late.count == 1 && after_idle == 1003000,
		"login batches: a login long after the last batch opens a fresh batch at its own time (a refill)");

	population_settings single = three;
	single.login_batch_size = 1;
	single.login_batch_minutes = 1.0;
	checks.expect(simulate(single, 3, 1.0) == std::vector<bot_time>({0, 60000, 120000}), "login batches: a batch of 1 every minute is one login a minute");

	// d-167: the keys are written with their defaults (off), read when tuned and range-checked
	const std::filesystem::path dir = config_dir / "brain-check-reports" / "login-batches";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto tuned = load("{\"population\": {\"login_batch_size\": 3, \"login_batch_minutes\": 1.5, \"login_batch_spacing_seconds\": 7}}");
	const auto big = load("{\"population\": {\"login_batch_size\": 1001}}");
	const auto negative = load("{\"population\": {\"login_batch_size\": -1}}");
	const auto short_period = load("{\"population\": {\"login_batch_minutes\": 0.01}}");
	const auto slow_spacing = load("{\"population\": {\"login_batch_spacing_seconds\": 601}}");
	std::filesystem::remove(dir / "bots.json", ec);
	checks.expect(created && created->population.login_batch_size == 0 && written.find("\"login_batch_size\"") != std::string::npos
		&& written.find("\"login_batch_minutes\"") != std::string::npos && written.find("\"login_batch_spacing_seconds\"") != std::string::npos,
		"login batches config: a first run writes the keys, with batches off");
	checks.expect(tuned && tuned->population.login_batch_size == 3 && tuned->population.login_batch_minutes == 1.5
		&& tuned->population.login_batch_spacing_seconds == 7.0, "login batches config: every key is read when tuned");
	checks.expect(!big && !negative && !short_period && !slow_spacing, "login batches config: a value outside its range fails the load");
}

void check_backoff_config(check_list& checks, const std::filesystem::path& config_dir)
{
	const std::filesystem::path dir = config_dir / "brain-check-reports" / "backoff";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	// A missing key gives its default
	const auto partial = load("{\"population\": {\"task_retry_ms\": 7000}}");
	const auto tuned = load("{\"population\": {\"failure_cooldown_ms\": 1000, \"max_cooldown_steps\": 3, \"task_retry_ms\": 200, "
		"\"task_retry_max_ms\": 900, \"max_task_failures\": 2}}");
	const auto cooldown_high = load("{\"population\": {\"failure_cooldown_ms\": 3600001}}");
	const auto steps_zero = load("{\"population\": {\"max_cooldown_steps\": 0}}");
	const auto retry_negative = load("{\"population\": {\"task_retry_ms\": -1}}");
	const auto retry_max_high = load("{\"population\": {\"task_retry_max_ms\": 3600001}}");
	const auto failures_zero = load("{\"population\": {\"max_task_failures\": 0}}");
	std::filesystem::remove(dir / "bots.json", ec);
	checks.expect(created && created->population.failure_cooldown_ms == 30000 && created->population.max_cooldown_steps == 10
		&& created->population.task_retry_ms == 5000 && created->population.task_retry_max_ms == 60000 && created->population.max_task_failures == 5
		&& written.find("\"failure_cooldown_ms\"") != std::string::npos && written.find("\"max_cooldown_steps\"") != std::string::npos
		&& written.find("\"task_retry_ms\"") != std::string::npos && written.find("\"task_retry_max_ms\"") != std::string::npos
		&& written.find("\"max_task_failures\"") != std::string::npos, "backoff config: a first run writes the five keys with today's values");
	checks.expect(partial && partial->population.task_retry_ms == 7000 && partial->population.failure_cooldown_ms == 30000
		&& partial->population.max_task_failures == 5, "backoff config: a missing key gives its default");
	checks.expect(tuned && tuned->population.failure_cooldown_ms == 1000 && tuned->population.max_cooldown_steps == 3
		&& tuned->population.task_retry_ms == 200 && tuned->population.task_retry_max_ms == 900 && tuned->population.max_task_failures == 2,
		"backoff config: every key is read when tuned");
	checks.expect(!cooldown_high && !steps_zero && !retry_negative && !retry_max_high && !failures_zero,
		"backoff config: a value outside its range fails the load");
}

} // namespace hb::bot_host
