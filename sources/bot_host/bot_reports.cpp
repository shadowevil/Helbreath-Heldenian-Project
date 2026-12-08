// bot_reports.cpp: the report book and its detectors (HH-0735). Notes: bot_reports.h.

#include "bot_reports.h"
#include "bot_log_channels.h"
#include "bot_platform.h"
#include "bot_thoughts.h"
#include "json.hpp"
#include "log.h"
#include "version.h"
#include <algorithm>
#include <chrono>
#include <deque>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <set>
#include <system_error>
#include <utility>

namespace hb::bot_host
{

using ordered_json = nlohmann::ordered_json;

constexpr std::size_t max_key_chars = 240;
constexpr std::size_t max_text_chars = 400;      // a fact, question, did or answer as a file keeps it
constexpr std::size_t max_thought_chars = 200;   // one thought line in an example
constexpr std::size_t max_topic_slug = 40;
constexpr int gate_prune_every = 1024;           // gate calls between sweeps of the gates whose newest time is past the window
constexpr std::uintmax_t max_load_bytes = 1024 * 1024;   // a bigger file in the folder is not a report of ours: left alone
constexpr std::size_t norm_samples_kept = 201;   // the newest rates a balance norm keeps for its median
constexpr std::int64_t write_warn_every_ms = 5 * 60 * 1000;
constexpr std::int64_t min_lock_stale_ms = 60 * 1000;
constexpr std::string_view writing_folder = ".writing";
constexpr std::string_view lock_name = "host.lock";
constexpr double never_judged = std::numeric_limits<double>::infinity();   // a ratio no rate is above: the rate only joins its norm

std::string_view report_kind_name(report_kind::type kind)
{
	switch (kind)
	{
	case report_kind::game_bug: return "game_bug";
	case report_kind::bot_bug:  return "bot_bug";
	case report_kind::exploit:  return "exploit";
	case report_kind::balance:  return "balance";
	case report_kind::count:    break;
	}
	return "bot_bug";
}

std::optional<report_kind::type> report_kind_of(std::string_view name)
{
	for (int kind = 0; kind < report_kind::count; ++kind)
	{
		if (report_kind_name(static_cast<report_kind::type>(kind)) == name) return static_cast<report_kind::type>(kind);
	}
	return std::nullopt;
}

report_kind::type classify_report(std::string_view topic)
{
	if (topic.starts_with("refused:") || topic.starts_with("unanswered:") || topic.starts_with("terrain:")) return report_kind::game_bug;
	if (topic.starts_with("balance:")) return report_kind::balance;
	if (topic.starts_with("exploit:")) return report_kind::exploit;
	constexpr std::string_view server_facing[] = {"odd_location", "stat_cap", "casts_unpaid", "tower", "unread_message", "william"};
	if (std::find(std::begin(server_facing), std::end(server_facing), topic) != std::end(server_facing)) return report_kind::game_bug;
	return report_kind::bot_bug;
}

/// <summary>Whether c is an ASCII letter.</summary>
static bool is_letter(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_digit(char c)
{
	return c >= '0' && c <= '9';
}

static bool is_hex(char c)
{
	return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/// <summary>Text a file keeps: control and non-ASCII bytes as '?' (so the JSON is always valid), cut at limit.</summary>
static std::string clean_text(std::string_view text, std::size_t limit)
{
	std::string out;
	out.reserve(std::min(text.size(), limit));
	for (const char c : text.substr(0, limit))
	{
		const auto byte = static_cast<unsigned char>(c);
		out.push_back(byte < 0x20 || byte >= 0x7F ? '?' : c);
	}
	return out;
}

std::string normalize_report_fact(std::string_view fact)
{
	std::string out;
	out.reserve(std::min(fact.size(), max_key_chars));
	std::size_t i = 0;
	while (i < fact.size() && out.size() < max_key_chars)
	{
		const char c = fact[i];
		// A number inside a word (elvbrk22, x2) is part of the name: only one that starts after a non-alphanumeric byte is a number
		const bool alone = out.empty() || !(is_letter(out.back()) || is_digit(out.back()));
		if (alone && c == '0' && i + 2 < fact.size() && (fact[i + 1] == 'x' || fact[i + 1] == 'X') && is_hex(fact[i + 2]))
		{
			i += 2;
			while (i < fact.size() && is_hex(fact[i])) ++i;
			out.push_back('#');
			continue;
		}
		if (alone && is_digit(c))
		{
			while (i < fact.size() && is_digit(fact[i])) ++i;
			out.push_back('#');
			continue;
		}
		const auto byte = static_cast<unsigned char>(c);
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
		{
			if (!out.empty() && out.back() != ' ') out.push_back(' ');
		}
		else if (byte < 0x20 || byte >= 0x7F)
		{
			out.push_back('?');
		}
		else
		{
			out.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
		}
		++i;
	}
	while (!out.empty() && out.back() == ' ') out.pop_back();
	return out;
}

std::string report_key(report_kind::type kind, std::string_view topic, std::string_view subject, std::string_view fact)
{
	return std::format("{}|{}|{}|{}", report_kind_name(kind), clean_text(topic, max_topic_slug * 2), clean_text(subject, 64),
		normalize_report_fact(fact));
}

std::string report_file_name(report_kind::type kind, std::string_view topic, std::string_view key)
{
	std::uint64_t hash = 14695981039346656037ull;   // FNV-1a 64: the same key names the same file in every run and on every platform
	for (const char c : key)
	{
		hash ^= static_cast<unsigned char>(c);
		hash *= 1099511628211ull;
	}
	std::string slug;
	for (const char c : topic.substr(0, max_topic_slug))
	{
		if (is_letter(c) || is_digit(c)) slug.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
		else if (!slug.empty() && slug.back() != '_') slug.push_back('_');
	}
	while (!slug.empty() && slug.back() == '_') slug.pop_back();
	if (slug.empty()) slug = "finding";
	return std::format("{}-{}-{:016x}.json", report_kind_name(kind), slug, hash);
}

/// <summary>A time as the files write it: "2026-12-07T21:45:28Z".</summary>
static std::string iso_utc(std::int64_t unix_ms)
{
	using namespace std::chrono;
	const sys_time<milliseconds> at{milliseconds{unix_ms}};
	const auto day = floor<days>(at);
	const year_month_day date{day};
	const hh_mm_ss<milliseconds> clock{at - day};
	return std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}Z", static_cast<int>(date.year()), static_cast<unsigned>(date.month()),
		static_cast<unsigned>(date.day()), clock.hours().count(), clock.minutes().count(), clock.seconds().count());
}

/// <summary>One occurrence as a report keeps it.</summary>
struct report_example
{
	std::int64_t unix_ms = 0;
	std::string bot;
	report_where where;
	std::string fact;
	std::string did;
	std::string answer;
	std::vector<std::string> thoughts;
};

/// <summary>One finding: its file and everything written to it.</summary>
struct report_record
{
	std::string file;
	std::string key;
	report_kind::type kind = report_kind::bot_bug;
	std::string topic;
	std::string fact;       // the newest wording
	std::string question;
	std::int64_t count = 0;
	std::set<std::string> bots;
	std::size_t stored_bot_count = 0;   // the file's bot_count when loaded: its list holds at most max_bots_listed of them
	std::string last_bot;
	std::int64_t first_ms = 0;
	std::int64_t last_ms = 0;
	std::deque<report_example> examples;
	bool dirty = false;
};

struct repeat_gate
{
	std::deque<std::int64_t> times;
};

struct rate_norm
{
	std::deque<double> rates;   // the newest norm_samples_kept
};

struct report_book::state
{
	report_settings settings;
	std::filesystem::path dir;
	bool enabled = false;
	std::string token;            // this process's: the temporaries' suffix and the lock's owner
	std::int64_t configured_ms = 0;
	std::map<std::string, report_record, std::less<>> records;   // by key
	std::function<std::optional<report_where>(std::string_view)> locator;
	std::map<std::string, repeat_gate, std::less<>> gates;       // by account|what
	int gate_calls = 0;
	std::map<std::string, rate_norm, std::less<>> norms;
	std::optional<std::int64_t> last_flush_ms;
	bool full_warned = false;
	std::optional<std::int64_t> last_write_warn_ms;   // cleared by a flush that wrote everything
	std::optional<std::int64_t> last_lock_warn_ms;    // the heartbeat's failed lock refresh, throttled on its own
	bool waiting_for_lock = false;   // configured, but another host holds the folder: each due flush tries to take it

	/// <summary>Takes dir's host lock unless a live host holds it: written, then read back to make sure the token is ours.</summary>
	bool take_lock(std::int64_t now_ms);
	/// <summary>Whether the lock still holds this host's token. A failed read is tried once more (it may have caught another write
	/// between its steps); a lock still missing is written again and read back, so only another token, or a lock that cannot be read or
	/// written at all, counts as lost.</summary>
	bool still_ours(std::int64_t now_ms) const;
	/// <summary>Loads the report files in dir into records (cleared first) and turns the book on.</summary>
	void load_files();
	/// <summary>The error line for a folder another host holds; the book waits for the lock.</summary>
	void lose_lock(std::string_view why);

	/// <summary>The gate for account and what with its times past the window dropped; every gate_prune_every calls the gates whose newest
	/// time is past the window go.</summary>
	repeat_gate& gate(std::string_view account, std::string_view what, std::int64_t unix_ms)
	{
		const std::int64_t window_ms = static_cast<std::int64_t>(settings.repeat_window_seconds) * 1000;
		if (++gate_calls >= gate_prune_every)
		{
			gate_calls = 0;
			std::erase_if(gates, [&](const auto& entry) { return entry.second.times.empty() || entry.second.times.back() + window_ms < unix_ms; });
		}
		repeat_gate& found = gates[std::format("{}|{}", account, what)];
		while (!found.times.empty() && found.times.front() + window_ms < unix_ms) found.times.pop_front();
		return found;
	}
};

/// <summary>A token unique enough to tell two hosts (or two runs) apart: 16 hex digits from the random device and the clock.</summary>
static std::string process_token()
{
	std::random_device device;
	const std::uint64_t value = (static_cast<std::uint64_t>(device()) << 32 | device())
		^ static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
	return std::format("{:016x}", value);
}

/// <summary>The stale time of the host lock: a live host refreshes it every flush_seconds.</summary>
static std::int64_t lock_stale_ms(const report_settings& settings)
{
	return std::max<std::int64_t>(min_lock_stale_ms, static_cast<std::int64_t>(settings.flush_seconds) * 3000);
}

/// <summary>A host lock as its file holds it: the owner's token, when it was last refreshed and the owner's process id.</summary>
struct host_lock
{
	std::string token;
	std::int64_t unix_ms = 0;
	std::uint32_t pid = 0;   // 0 in a lock written before HH-0735's pid
};

/// <summary>Writes dir's host lock ("token unix_ms pid") through a temporary and a rename; false when it could not.</summary>
static bool write_lock(const std::filesystem::path& dir, std::string_view token, std::int64_t unix_ms)
{
	const std::filesystem::path lock = dir / writing_folder / lock_name;
	std::filesystem::path temporary = lock;
	temporary += std::format(".{}.tmp", token);
	{
		std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
		out << token << ' ' << unix_ms << ' ' << current_process_id() << '\n';
		out.close();
		if (!out) return false;
	}
	std::error_code ec;
	std::filesystem::rename(temporary, lock, ec);
	return !ec;
}

/// <summary>dir's host lock; nullopt when there is none (or it cannot be read).</summary>
static std::optional<host_lock> read_lock(const std::filesystem::path& dir)
{
	std::ifstream in(dir / writing_folder / lock_name, std::ios::binary);
	host_lock lock;
	if (!(in >> lock.token >> lock.unix_ms)) return std::nullopt;
	if (!(in >> lock.pid)) lock.pid = 0;
	return lock;
}

/// <summary>Whether dir's host lock is surely gone: false when it exists, and false when the check itself fails (an unreadable lock may
/// still be another host's live one).</summary>
static bool lock_missing(const std::filesystem::path& dir)
{
	std::error_code ec;
	return !std::filesystem::exists(dir / writing_folder / lock_name, ec) && !ec;
}

/// <summary>Whether another host holds lock now: not ours, refreshed within the stale time, and its process still running. A host that
/// was killed (the 2-hourly recycle stops it without close()) leaves a fresh lock whose process is gone: free at once.</summary>
static bool held_elsewhere(const host_lock& lock, std::string_view token, std::int64_t now_ms, const report_settings& settings)
{
	if (lock.token == token || now_ms - lock.unix_ms >= lock_stale_ms(settings)) return false;
	return lock.pid == 0 || process_alive(lock.pid);
}

static ordered_json example_json(const report_example& example)
{
	ordered_json out = ordered_json::object();
	out["at"] = iso_utc(example.unix_ms);
	out["unix_ms"] = example.unix_ms;
	out["bot"] = example.bot;
	const report_where& where = example.where;
	if (!where.character.empty()) out["character"] = where.character;
	if (!where.map.empty())
	{
		out["map"] = where.map;
		out["x"] = where.x;
		out["y"] = where.y;
	}
	if (where.level > 0) out["level"] = where.level;
	if (!where.build.empty()) out["build"] = where.build;
	if (!where.task.empty()) out["task"] = where.task;
	out["fact"] = example.fact;
	if (!example.did.empty()) out["did"] = example.did;
	if (!example.answer.empty()) out["answer"] = example.answer;
	if (!example.thoughts.empty()) out["thoughts"] = example.thoughts;
	return out;
}

static report_example example_of(const ordered_json& in)
{
	report_example example;
	example.unix_ms = in.value("unix_ms", std::int64_t{0});
	example.bot = in.value("bot", std::string());
	example.where.character = in.value("character", std::string());
	example.where.map = in.value("map", std::string());
	example.where.x = in.value("x", -1);
	example.where.y = in.value("y", -1);
	example.where.level = in.value("level", 0);
	example.where.build = in.value("build", std::string());
	example.where.task = in.value("task", std::string());
	example.fact = in.value("fact", std::string());
	example.did = in.value("did", std::string());
	example.answer = in.value("answer", std::string());
	if (const auto found = in.find("thoughts"); found != in.end() && found->is_array())
	{
		for (const auto& line : *found)
		{
			if (line.is_string()) example.thoughts.push_back(line.get<std::string>());
		}
	}
	return example;
}

/// <summary>A report as its file holds it. The first lines are what the dashboard shows as the head: kind, fact, count, the last bot.</summary>
static std::string record_text(const report_record& record, int max_bots_listed)
{
	ordered_json root = ordered_json::object();
	root["kind"] = report_kind_name(record.kind);
	root["fact"] = record.fact;
	root["count"] = record.count;
	root["last_bot"] = record.last_bot;
	root["topic"] = record.topic;
	if (!record.question.empty()) root["question"] = record.question;
	root["bot_count"] = std::max(record.stored_bot_count, record.bots.size());
	ordered_json bots = ordered_json::array();
	for (const std::string& bot : record.bots)
	{
		if (static_cast<int>(bots.size()) >= max_bots_listed) break;
		bots.push_back(bot);
	}
	root["bots"] = bots;
	root["first_seen"] = iso_utc(record.first_ms);
	root["last_seen"] = iso_utc(record.last_ms);
	root["first_seen_ms"] = record.first_ms;
	root["last_seen_ms"] = record.last_ms;
	root["protocol"] = hb::shared::version::protocol_version;
	root["key"] = record.key;
	ordered_json examples = ordered_json::array();
	for (const report_example& example : record.examples) examples.push_back(example_json(example));
	root["examples"] = examples;
	return root.dump(1, '\t') + "\n";
}

/// <summary>A report file read back; nullopt when it does not parse or lacks its key.</summary>
static std::optional<report_record> record_of(const std::string& text, const std::string& file)
{
	const ordered_json root = ordered_json::parse(text, nullptr, false);
	if (root.is_discarded() || !root.is_object()) return std::nullopt;
	report_record record;
	record.file = file;
	record.key = root.value("key", std::string());
	const auto kind = report_kind_of(root.value("kind", std::string()));
	if (record.key.empty() || !kind) return std::nullopt;
	record.kind = *kind;
	record.topic = root.value("topic", std::string());
	record.fact = root.value("fact", std::string());
	record.question = root.value("question", std::string());
	record.count = root.value("count", std::int64_t{0});
	record.last_bot = root.value("last_bot", std::string());
	record.stored_bot_count = root.value("bot_count", std::size_t{0});
	record.first_ms = root.value("first_seen_ms", std::int64_t{0});
	record.last_ms = root.value("last_seen_ms", std::int64_t{0});
	if (const auto found = root.find("bots"); found != root.end() && found->is_array())
	{
		for (const auto& bot : *found)
		{
			if (bot.is_string()) record.bots.insert(bot.get<std::string>());
		}
	}
	if (const auto found = root.find("examples"); found != root.end() && found->is_array())
	{
		for (const auto& example : *found)
		{
			if (example.is_object()) record.examples.push_back(example_of(example));
		}
	}
	return record;
}

report_book::report_book() : m_state(std::make_unique<state>()) {}
report_book::~report_book() = default;

void report_book::configure(const report_settings& settings, const std::filesystem::path& dir)
{
	const std::lock_guard lock(m_mutex);
	*m_state = state{};
	m_state->settings = settings;
	m_state->dir = dir;
	if (!settings.enabled) return;
	state& s = *m_state;
	s.token = process_token();
	s.configured_ms = unix_ms_now();
	std::error_code ec;
	std::filesystem::create_directories(dir / writing_folder, ec);
	// One host per folder: two would overwrite each other's counts
	if (s.take_lock(s.configured_ms)) s.load_files();
	else s.lose_lock("held by another bot host (or its lock cannot be written)");
}

bool report_book::state::take_lock(std::int64_t now_ms)
{
	if (const auto held = read_lock(dir); held && held_elsewhere(*held, token, now_ms, settings)) return false;
	if (!write_lock(dir, token, now_ms)) return false;
	const auto mine = read_lock(dir);   // two hosts starting at once: the last rename wins, and only its host goes on
	return mine && mine->token == token;
}

bool report_book::state::still_ours(std::int64_t now_ms) const
{
	auto held = read_lock(dir);
	if (!held) held = read_lock(dir);
	// Rewritten only when the file is truly gone: one that exists but will not open may be another host's live lock (sharing violation,
	// virus scan), so it counts as lost
	if (!held && lock_missing(dir) && write_lock(dir, token, now_ms)) held = read_lock(dir);
	return held && held->token == token;
}

void report_book::state::lose_lock(std::string_view why)
{
	const auto held = read_lock(dir);
	hb::logger::error("Reports: {} is {} (process {}, lock {}); this host files NO reports until the lock is free (tried every {} s). Give "
		"it its own reports.dir, or stop the other host", dir.string(), why, held ? held->pid : 0, (dir / writing_folder / lock_name).string(),
		settings.flush_seconds);
	enabled = false;
	waiting_for_lock = true;
	// The folder's reports are the other host's now: reloaded from its files when the lock comes back. The norms and the detector gates
	// stay: they count this host's own bots, not the folder. The warnings re-arm for the next owner's folder state
	records.clear();
	full_warned = false;
	last_write_warn_ms.reset();
	last_lock_warn_ms.reset();
}

void report_book::state::load_files()
{
	records.clear();
	std::error_code ec;
	int skipped = 0;
	for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
	{
		std::error_code file_ec;
		if (!it->is_regular_file(file_ec) || it->path().extension() != ".json") continue;
		const std::string name = it->path().filename().string();
		if (it->file_size(file_ec) > max_load_bytes || file_ec)
		{
			hb::logger::warn("Reports: {} is over {} KB (or unreadable); it is left alone", name, max_load_bytes / 1024);
			++skipped;
			continue;
		}
		try
		{
			std::ifstream in(it->path(), std::ios::binary);
			const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
			auto record = record_of(text, name);
			if (!record)
			{
				++skipped;
				continue;
			}
			if (const auto found = records.find(record->key); found != records.end())
			{
				hb::logger::warn("Reports: {} has the same key as {}; it is left alone", name, found->second.file);
				++skipped;
				continue;
			}
			std::string key = record->key;
			records.emplace(std::move(key), std::move(*record));
		}
		catch (const std::exception&)
		{
			++skipped;
		}
	}
	enabled = true;
	waiting_for_lock = false;
	hb::logger::log("Reports: {} loaded from {}{}", records.size(), dir.string(),
		skipped > 0 ? std::format(" ({} files left alone)", skipped) : std::string());
}

void report_book::close() noexcept
{
	flush();
	try
	{
		const std::lock_guard lock(m_mutex);
		state& s = *m_state;
		s.waiting_for_lock = false;
		if (!s.enabled) return;
		const auto held = read_lock(s.dir);
		std::error_code ec;
		if (held && held->token == s.token) std::filesystem::remove(s.dir / writing_folder / lock_name, ec);
		s.enabled = false;
	}
	catch (...)
	{
		// A lock left behind goes stale on its own
	}
}

void report_book::reset()
{
	const std::lock_guard lock(m_mutex);
	*m_state = state{};
}

bool report_book::enabled() const
{
	const std::lock_guard lock(m_mutex);
	return m_state->enabled;
}

const report_settings& report_book::settings() const
{
	return m_state->settings;
}

void report_book::set_locator(std::function<std::optional<report_where>(std::string_view)> locator)
{
	const std::lock_guard lock(m_mutex);
	m_state->locator = std::move(locator);
}

void report_book::file(std::string_view account, const report_input& input, std::int64_t unix_ms) noexcept
{
	try
	{
		// Where the bot is and what it thought come first, outside the lock: the locator walks the population, recent() takes the
		// thought stream's own lock
		std::function<std::optional<report_where>(std::string_view)> locator;
		int thought_lines = 0;
		{
			const std::lock_guard lock(m_mutex);
			if (!m_state->enabled) return;
			locator = m_state->locator;
			thought_lines = m_state->settings.thought_lines;
		}
		report_example example;
		example.unix_ms = unix_ms;
		example.bot = clean_text(account, 64);
		if (locator)
		{
			if (auto where = locator(account)) example.where = std::move(*where);
		}
		example.where.character = clean_text(example.where.character, 64);
		example.where.map = clean_text(example.where.map, 64);
		example.where.task = clean_text(example.where.task, 120);
		example.fact = clean_text(input.fact, max_text_chars);
		example.did = clean_text(input.did, max_text_chars);
		example.answer = clean_text(input.answer, max_text_chars);
		// Thought text is already printable ASCII (thought_ring), so it goes in as it is
		example.thoughts = thoughts().recent(account, static_cast<std::size_t>(thought_lines), max_thought_chars);

		const std::lock_guard lock(m_mutex);
		state& s = *m_state;
		if (!s.enabled) return;
		const std::string key = report_key(input.kind, input.topic, input.subject, input.fact);
		auto found = s.records.find(key);
		if (found == s.records.end())
		{
			if (static_cast<int>(s.records.size()) >= s.settings.max_files)
			{
				if (!s.full_warned)
				{
					s.full_warned = true;
					hb::logger::warn("Reports: reports.max_files ({}) reached in {}; new findings are only logged until files are triaged",
						s.settings.max_files, s.dir.string());
				}
				return;
			}
			report_record record;
			record.key = key;
			record.file = report_file_name(input.kind, input.topic, key);
			record.kind = input.kind;
			record.topic = clean_text(input.topic, max_text_chars);
			record.first_ms = unix_ms;
			found = s.records.emplace(key, std::move(record)).first;
		}
		report_record& record = found->second;
		++record.count;
		record.fact = example.fact;
		if (!input.question.empty()) record.question = clean_text(input.question, max_text_chars);
		record.bots.insert(example.bot);
		record.last_bot = example.bot;
		record.last_ms = unix_ms;
		if (record.first_ms == 0) record.first_ms = unix_ms;
		record.examples.push_back(std::move(example));
		while (static_cast<int>(record.examples.size()) > s.settings.max_examples) record.examples.pop_front();
		record.dirty = true;
	}
	catch (...)
	{
		// A report is never worth a bot: the finding stays in the log line its caller wrote
	}
}

bool report_book::repeated(std::string_view account, std::string_view what, int threshold, std::int64_t unix_ms)
{
	const std::lock_guard lock(m_mutex);
	state& s = *m_state;
	if (!s.enabled) return false;
	repeat_gate& gate = s.gate(account, what, unix_ms);
	gate.times.push_back(unix_ms);
	if (static_cast<int>(gate.times.size()) < std::max(threshold, 1)) return false;
	gate.times.clear();
	return true;
}

bool report_book::first_in_window(std::string_view account, std::string_view what, std::int64_t unix_ms)
{
	const std::lock_guard lock(m_mutex);
	if (!m_state->enabled) return false;
	// The window runs from the first time: only that one is kept, and it ages out of the window by itself
	repeat_gate& gate = m_state->gate(account, std::format("once:{}", what), unix_ms);
	const bool first = gate.times.empty();
	if (first) gate.times.push_back(unix_ms);
	return first;
}

std::optional<double> report_book::judge_rate(std::string_view what, double rate, double ratio, int min_samples, std::int64_t unix_ms)
{
	const std::lock_guard lock(m_mutex);
	state& s = *m_state;
	if (!s.enabled) return std::nullopt;
	auto found = s.norms.find(what);
	if (found == s.norms.end()) found = s.norms.emplace(std::string(what), rate_norm{}).first;
	std::deque<double>& rates = found->second.rates;
	std::optional<double> median;
	if (static_cast<int>(rates.size()) >= min_samples)
	{
		std::vector<double> sorted(rates.begin(), rates.end());
		std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
		median = sorted[sorted.size() / 2];
	}
	const bool warm = unix_ms - s.configured_ms >= static_cast<std::int64_t>(s.settings.balance_warmup_minutes * 60000.0);
	const bool judged = warm && median && *median > 0.0 && rate > ratio * *median;
	// A judged rate joins capped at the threshold: the norm can still rise if the high rates are the new normal, but one exploit cannot drag it
	rates.push_back(judged ? ratio * *median : rate);
	while (rates.size() > norm_samples_kept) rates.pop_front();
	return judged ? median : std::nullopt;
}

void report_book::flush_if_due(std::int64_t unix_ms) noexcept
{
	try
	{
		const std::lock_guard lock(m_mutex);
		state& s = *m_state;
		if (!s.enabled && !s.waiting_for_lock) return;
		if (s.last_flush_ms && unix_ms - *s.last_flush_ms < static_cast<std::int64_t>(s.settings.flush_seconds) * 1000) return;
		s.last_flush_ms = unix_ms;
		if (s.waiting_for_lock)
		{
			// The other host may have stopped: take the folder and its files now
			if (!s.take_lock(unix_ms)) return;
			hb::logger::log("Reports: took the lock of {}", s.dir.string());
			s.load_files();
		}
		else if (const auto held = read_lock(s.dir); held && held->token != s.token)
		{
			s.lose_lock("now held by another bot host");
			return;
		}
		else
		{
			// The heartbeat: a lock not refreshed goes stale for the next host. A lock that exists but will not open is not rewritten
			// (it may be another host's); flush() then judges it. A failed refresh is not a lost lock yet (flush() checks that), but it
			// is said, as a failed report write is
			if ((held || lock_missing(s.dir)) && !write_lock(s.dir, s.token, unix_ms)
				&& (!s.last_lock_warn_ms || unix_ms - *s.last_lock_warn_ms >= write_warn_every_ms))
			{
				s.last_lock_warn_ms = unix_ms;
				hb::logger::warn("Reports: cannot refresh the lock {}; another host may take the folder once it is stale",
					(s.dir / writing_folder / lock_name).string());
			}
		}
	}
	catch (...)
	{
		return;   // tried again at the next due flush
	}
	flush();
}

std::size_t report_book::flush() noexcept
{
	std::size_t written = 0;
	try
	{
		const std::lock_guard lock(m_mutex);
		state& s = *m_state;
		if (!s.enabled) return 0;
		// Only the lock's holder writes (close() included): a host that stalled past the stale time may have lost the folder to another
		if (!s.still_ours(unix_ms_now()))
		{
			s.lose_lock("no longer its own (another bot host took it, or it cannot be read or written)");
			return 0;
		}
		const std::filesystem::path writing = s.dir / writing_folder;
		std::error_code ec;
		std::filesystem::create_directories(writing, ec);
		std::size_t failed = 0;
		std::string last_error;
		for (auto& [key, record] : s.records)
		{
			if (!record.dirty) continue;
			const std::filesystem::path temporary = writing / std::format("{}.{}.tmp", record.file, s.token);
			{
				std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
				out << record_text(record, s.settings.max_bots_listed);
				out.close();   // the flush on close can fail too: check after it
				if (!out)
				{
					++failed;
					last_error = std::format("cannot write {}", temporary.string());
					continue;
				}
			}
			std::filesystem::rename(temporary, s.dir / record.file, ec);   // replaces the old file on Windows and POSIX alike
			if (ec)
			{
				++failed;
				last_error = std::format("cannot replace {} ({})", (s.dir / record.file).string(), ec.message());
				continue;
			}
			record.dirty = false;
			++written;
		}
		// One warning per write_warn_every_ms while writes fail; a clean flush re-arms it
		const std::int64_t now = unix_ms_now();
		if (failed == 0) s.last_write_warn_ms.reset();
		else if (!s.last_write_warn_ms || now - *s.last_write_warn_ms >= write_warn_every_ms)
		{
			s.last_write_warn_ms = now;
			hb::logger::warn("Reports: {} reports could not be written to {} (the last: {}); they are tried again at each flush", failed,
				s.dir.string(), last_error);
		}
	}
	catch (...)
	{
		// The dirty reports stay dirty: the next flush tries again
	}
	return written;
}

std::size_t report_book::size() const
{
	const std::lock_guard lock(m_mutex);
	return m_state->records.size();
}

report_book& reports()
{
	static report_book book;
	return book;
}

void file_report(std::string_view account, std::string_view topic, std::string_view fact, std::string_view question) noexcept
{
	file_report(account, report_input{classify_report(topic), topic, fact, question, {}, {}, {}});
}

void file_report(std::string_view account, const report_input& input) noexcept
{
	reports().file(account, input, unix_ms_now());
}

/// <summary>A detector's finding: the report, and (when log) the "report candidate" log line the dashboard and digest count.</summary>
static void detected(std::string_view account, const report_input& input, bool log = true)
{
	if (log) hb::logger::warn<hb::log_channel::brain>("{}: report candidate: {}", account, input.fact);
	file_report(account, input);
}

bool refusal_watched(std::string_view reason)
{
	const report_book& book = reports();
	if (!book.enabled()) return false;
	const report_settings& settings = book.settings();
	return settings.detect_refusals
		&& std::find(settings.ignore_refusals.begin(), settings.ignore_refusals.end(), reason) == settings.ignore_refusals.end();
}

/// <summary>The topics mute_detectors muted, by account, under their own lock (the book's is not needed for them).</summary>
struct muted_topics
{
	std::mutex mutex;
	std::map<std::string, std::vector<std::string>, std::less<>> by_account;
};

static muted_topics& muted_list()
{
	static muted_topics list;
	return list;
}

void mute_detectors(std::string_view account, std::vector<std::string> topics)
{
	muted_topics& list = muted_list();
	const std::lock_guard lock(list.mutex);
	list.by_account.insert_or_assign(std::string(account), std::move(topics));
}

void unmute_detectors(std::string_view account)
{
	muted_topics& list = muted_list();
	const std::lock_guard lock(list.mutex);
	if (const auto found = list.by_account.find(account); found != list.by_account.end()) list.by_account.erase(found);
}

bool detector_muted(std::string_view account, std::string_view topic)
{
	muted_topics& list = muted_list();
	const std::lock_guard lock(list.mutex);
	const auto found = list.by_account.find(account);
	if (found == list.by_account.end()) return false;
	return std::any_of(found->second.begin(), found->second.end(), [topic](std::string_view pattern)
	{
		return pattern.ends_with('*') ? topic.starts_with(pattern.substr(0, pattern.size() - 1)) : topic == pattern;
	});
}

void note_refusal(std::string_view account, report_kind::type kind, std::string_view reason, std::string_view did, std::string_view answer)
{
	if (!refusal_watched(reason)) return;
	const std::string what = std::format("refused:{}", reason);
	if (detector_muted(account, what)) return;
	report_book& book = reports();
	const report_settings& settings = book.settings();
	if (!book.repeated(account, what, settings.refusal_repeats, unix_ms_now())) return;
	const std::string fact = std::format("the server refused {} {} times within {} s: {} ({})", reason, settings.refusal_repeats,
		settings.repeat_window_seconds, did, answer);
	detected(account, report_input{kind, what, fact, "is this refusal a rule the bot should know, or a server fault", did, answer, {}});
}

void note_unanswered(std::string_view account, std::string_view what, std::string_view did)
{
	report_book& book = reports();
	if (!book.enabled()) return;
	const report_settings& settings = book.settings();
	if (!settings.detect_unanswered) return;
	const std::string topic = std::format("unanswered:{}", what);
	if (detector_muted(account, topic)) return;
	if (!book.repeated(account, topic, settings.unanswered_repeats, unix_ms_now())) return;
	const std::string fact = std::format("{} {} requests went unanswered within {} s: {}", settings.unanswered_repeats, what,
		settings.repeat_window_seconds, did);
	detected(account, report_input{report_kind::game_bug, topic, fact, "does the server drop this request silently", did, "nothing", {}});
}

void note_terrain_refused(std::string_view account, std::string_view map, int from_x, int from_y, int x, int y)
{
	report_book& book = reports();
	if (!book.enabled()) return;
	const report_settings& settings = book.settings();
	if (!settings.detect_terrain) return;
	// Counted per map over every bot: a bot blocks a refused tile for itself (block_for_map), so its own repeats would never come
	if (!book.repeated("all bots", std::format("terrain:{}", map), settings.terrain_repeats, unix_ms_now())) return;
	const std::string did = std::format("stepped ({},{}) -> ({},{}) on {}, a tile its map file calls open", from_x, from_y, x, y, map);
	const std::string fact = std::format("the server refused steps onto tiles the map file calls open on {} as blocked terrain ({} times "
		"within {} s), the last ({},{})", map, settings.terrain_repeats, settings.repeat_window_seconds, x, y);
	detected(account, report_input{report_kind::game_bug, "terrain:map_mismatch", fact, "do the bots' map files differ from the server's",
		did, "blocked_terrain", map});
}

void note_visit_rates(std::string_view account, int level, std::string_view map, double minutes, double exp, double gold)
{
	report_book& book = reports();
	if (!book.enabled()) return;
	const report_settings& settings = book.settings();
	if (!settings.detect_balance || minutes < settings.balance_min_minutes || level <= 0) return;
	const int band = (level - 1) / settings.balance_level_band;
	const int band_low = band * settings.balance_level_band + 1;
	const int band_high = band_low + settings.balance_level_band - 1;
	const double hours = minutes / 60.0;
	const std::int64_t now = unix_ms_now();
	// A rate below its floor is never judged (a little over a tiny median is no finding) but still joins the norm
	const auto judge = [&](std::string_view what, double rate, double ratio, double floor)
	{
		const auto median = book.judge_rate(std::format("{}|{}", what, band), rate, rate >= floor ? ratio : never_judged, settings.balance_min_samples,
			now);
		if (!median) return;
		const std::string fact = std::format("a visit on {} made {:.0f} {}/h at level {}, {:.1f} times the median {:.0f}/h of levels {}-{} this "
			"run", map, rate, what, level, rate / *median, *median, band_low, band_high);
		const std::string did = std::format("hunted {:.1f} min on {} for {:.0f} exp and {:.0f} gold", minutes, map, exp, gold);
		const std::string topic = std::format("balance:{}", what);
		// Every visit counts on the report; the log line comes once per window per bot, spot map and kind
		const bool log = book.first_in_window(account, std::format("{}|{}", topic, map), now);
		detected(account, report_input{report_kind::balance, topic, fact, "is this spot or monster paying far more than intended (or an "
			"exploit)", did, {}, map}, log);
	};
	judge("exp", exp / hours, settings.balance_exp_ratio, settings.balance_min_exp_per_hour);
	judge("gold", gold / hours, settings.balance_gold_ratio, settings.balance_min_gold_per_hour);
}

} // namespace hb::bot_host
