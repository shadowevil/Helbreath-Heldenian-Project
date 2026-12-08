// bot_reports.h: the bot reports (d-156, d-174, HH-0735): every report candidate becomes one JSON file per distinct finding in the
// reports folder, sorted by kind, for the Coordinator to triage into HH- tickets; and the detectors that find more of them.

#pragma once

#include "bot_config.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>What a report is, the first word of its file name and its kind field. Rule of thumb (classify_report): the server refused or
/// answered unexpectedly, or its data disagrees with ours: a game_bug; the bot's own logic broke (an exception, a loop, an impossible state,
/// a fight it cannot finish): a bot_bug; an abnormal gain: balance, or an exploit when the gain breaks a rule.</summary>
/// <tags>reports, kinds</tags>
namespace report_kind
{
enum type : std::uint8_t
{
	game_bug,
	bot_bug,
	exploit,
	balance,
	count
};
}

/// <summary>A kind's name as the files write it ("game_bug").</summary>
std::string_view report_kind_name(report_kind::type kind);
/// <summary>A kind from its name; nullopt for an unknown one.</summary>
std::optional<report_kind::type> report_kind_of(std::string_view name);
/// <summary>The kind of a report_candidate topic: "refused:", "unanswered:" and "terrain:" topics and the server-facing ones (odd_location,
/// stat_cap, casts_unpaid, tower, unread_message, william) are game bugs, "balance:" balance, "exploit:" exploits; every other topic is the bot's own
/// (exception, task_failures, unkillable, no_spot, ...): a bot bug.</summary>
report_kind::type classify_report(std::string_view topic);

/// <summary>A finding's dedupe text: lowercase, each number or 0x id that stands alone (not inside a word, so elvbrk22 stays) as '#',
/// control and non-ASCII bytes as '?', spaces collapsed, at most 240 characters.</summary>
std::string normalize_report_fact(std::string_view fact);
/// <summary>The finding key: kind, topic, subject and the normalized fact, joined by '|'.</summary>
std::string report_key(report_kind::type kind, std::string_view topic, std::string_view subject, std::string_view fact);
/// <summary>The file name a key is written to: "&lt;kind&gt;-&lt;topic slug&gt;-&lt;16 hex digits of the key's FNV-1a&gt;.json" (stable across runs).</summary>
std::string report_file_name(report_kind::type kind, std::string_view topic, std::string_view key);

/// <summary>Where a bot is and what it is, for a report's example; filled by the population's locator.</summary>
struct report_where
{
	std::string character;
	std::string map;
	int x = -1;
	int y = -1;
	int level = 0;
	std::string build;   // warrior or mage
	std::string task;    // the task and its phase
};

/// <summary>One finding as a caller files it. did and answer are what the bot sent and what the server said, when known; subject goes
/// into the key verbatim (a map name a detector keeps apart).</summary>
struct report_input
{
	report_kind::type kind = report_kind::bot_bug;
	std::string_view topic;
	std::string_view fact;
	std::string_view question;
	std::string_view did;
	std::string_view answer;
	std::string_view subject;
};

/// <summary>Every report of the run, by key, written to the folder. Thread-safe (one mutex); never throws from file().</summary>
/// <tags>reports, dedupe, files</tags>
/// <remarks>A repeat updates its report (count, distinct bots, last seen, the newest max_examples examples), never a new file. Changed
/// reports are written every flush_seconds by flush_if_due, each to a temporary file (named with this process's token) in the folder's
/// .writing subfolder and renamed over the old one, so a reader never sees half a file and skips the temporaries (they are not in the
/// folder itself). One host per folder: configure takes .writing/host.lock (token, time, process id), refreshed at each due flush and let
/// go by close(); a lock another host refreshed within max(60 s, 3 flush_seconds) whose process still runs leaves this book off, with an
/// error line, and each due flush tries to take it again (then loads the files). A taken lock is read back to make sure it is ours, and
/// every heartbeat and every flush (close() included) reads it first: a lock another host has taken turns this book off the same way and
/// drops its reports unwritten. A killed host's lock (no close()) is free at once: its process is gone. The lock is best-effort: a read
/// and the write after it are not one atomic step, so two hosts can overlap for up to one flush_seconds before one of them sees the
/// other's token and stops. configure loads the files already
/// there, so counts and first-seen survive a restart and max_files counts them; one that does not parse, is over 1 MB or repeats another's
/// key is left alone and not counted. At max_files a new finding is only logged (a warning once per run); its existing reports still update. Unconfigured (the
/// brain check, a disabled bots.json) every call is a no-op.</remarks>
class report_book
{
public:
	report_book();
	~report_book();
	report_book(const report_book&) = delete;
	report_book& operator=(const report_book&) = delete;

	/// <summary>Takes the settings and the folder, makes the folder and loads its reports. Disabled settings leave the book off.</summary>
	void configure(const report_settings& settings, const std::filesystem::path& dir);
	/// <summary>Forgets everything and turns the book off (the checks).</summary>
	void reset();
	bool enabled() const;
	/// <summary>The settings configure took; they change only in configure and reset, which run before (or after) any other thread.</summary>
	const report_settings& settings() const;

	/// <summary>The function that says where a bot is (the population sets it; empty clears it). file() copies it under the book's lock
	/// and calls it outside, on the thread that files (the main thread), so it may read the population without the book's lock held.</summary>
	void set_locator(std::function<std::optional<report_where>(std::string_view)> locator);

	/// <summary>Files a finding for account at unix_ms.</summary>
	void file(std::string_view account, const report_input& input, std::int64_t unix_ms) noexcept;
	/// <summary>A detector's repeat gate: counts what for account within repeat_window_seconds; true (and the count restarts) on the
	/// threshold-th.</summary>
	bool repeated(std::string_view account, std::string_view what, int threshold, std::int64_t unix_ms);
	/// <summary>A detector's log gate: true for the first call for account and what inside the repeat window (from that first call).</summary>
	bool first_in_window(std::string_view account, std::string_view what, std::int64_t unix_ms);
	/// <summary>A balance norm: the median of the newest rates of the norm what. When it has min_samples, balance_warmup_minutes have
	/// passed since configure and rate is above ratio times the median, the median (and rate joins capped at ratio times it, so the norm
	/// can follow a real change but one exploit cannot drag it); otherwise nullopt and rate joins as it is.</summary>
	std::optional<double> judge_rate(std::string_view what, double rate, double ratio, int min_samples, std::int64_t unix_ms);

	/// <summary>Writes the changed reports when flush_seconds have passed since the last write, and refreshes the host lock.</summary>
	void flush_if_due(std::int64_t unix_ms) noexcept;
	/// <summary>Writes every changed report now; how many were written.</summary>
	std::size_t flush() noexcept;
	/// <summary>The last flush, then lets the host lock go and turns the book off (the end of the run).</summary>
	void close() noexcept;
	/// <summary>Reports held (loaded and new).</summary>
	std::size_t size() const;

private:
	struct state;
	mutable std::mutex m_mutex;
	std::unique_ptr<state> m_state;
};

/// <summary>The process-wide report book.</summary>
report_book& reports();

/// <summary>Files a report_candidate's finding (kind from classify_report) now. No log line: the caller writes it.</summary>
void file_report(std::string_view account, std::string_view topic, std::string_view fact, std::string_view question = {}) noexcept;
/// <summary>Files a finding now.</summary>
void file_report(std::string_view account, const report_input& input) noexcept;

/// <summary>Closes the book when it goes out of scope (main's run: every way out writes the last changes and lets the lock go).</summary>
struct report_flush_guard
{
	report_flush_guard() = default;
	report_flush_guard(const report_flush_guard&) = delete;
	report_flush_guard& operator=(const report_flush_guard&) = delete;
	~report_flush_guard() { reports().close(); }
};

/// <summary>Mutes some of account's refusal and silence detectors: an exploit finder's probe causes refusals and silences on purpose, so
/// while one is in flight (and for its reply window after) note_refusal and note_unanswered skip the topics it declared (HH-0757,
/// safety.md section 5). A topic is a detector's report topic, "refused:&lt;reason&gt;" or "unanswered:&lt;what&gt;"; one ending in '*'
/// matches by prefix. Replaces the account's earlier list; every other topic, and every other bot, still reports. Thread-safe.</summary>
/// <tags>reports, detectors, exploit finders</tags>
void mute_detectors(std::string_view account, std::vector<std::string> topics);
/// <summary>Ends mute_detectors for account.</summary>
void unmute_detectors(std::string_view account);
/// <summary>Whether mute_detectors muted topic for account.</summary>
bool detector_muted(std::string_view account, std::string_view topic);

/// <summary>Whether note_refusal would count reason (the book on, detect_refusals set, reason not ignored): a hot caller checks it before
/// formatting what the bot did.</summary>
bool refusal_watched(std::string_view reason);
/// <summary>Detector: the server refused something for reason (not one of reports.ignore_refusals); filed as kind after refusal_repeats
/// of the same reason for the bot inside the window.</summary>
/// <tags>reports, detectors, refusals</tags>
void note_refusal(std::string_view account, report_kind::type kind, std::string_view reason, std::string_view did, std::string_view answer);
/// <summary>Detector: a request the server never answered (what: "step", "teleport", ...); a game bug after unanswered_repeats.</summary>
void note_unanswered(std::string_view account, std::string_view what, std::string_view did);
/// <summary>Detector: the tile map calls (x,y) on map open and the server refused a step onto it as terrain; a game bug (the map data
/// differ) after terrain_repeats on that map, counted over every bot.</summary>
void note_terrain_refused(std::string_view account, std::string_view map, int from_x, int from_y, int x, int y);
/// <summary>Detector (balance, d-174): a hunting visit closed with exp and gold gained in minutes at level on map; judged against the
/// run's norm for its level band.</summary>
void note_visit_rates(std::string_view account, int level, std::string_view map, double minutes, double exp, double gold);

} // namespace hb::bot_host
