// bot_thoughts.h: the thought stream (HH-0698): every bot's reasoning, choices and questions in a ring buffer per bot, in memory only,
// read live over 127.0.0.1 (bot_thought_server.h) and written to disk only when saved.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_log_channels.h"
#include "log_level.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::bot_host
{

/// <summary>What a thought is about; a query filters on it.</summary>
/// <tags>thoughts, kinds</tags>
namespace thought_kind
{
enum type : std::uint8_t
{
	plan,       // the goal chosen (log_decision)
	choice,     // options weighed with their scores, the pick and the runner-up
	target,     // a monster picked or left
	spot,       // a hunting spot visited or left
	fight,      // a fight's course: retreats, pack back-offs and break-offs
	pvp,        // a player fought, answered or avoided
	mistake,    // a deliberate slip of its wits (HH-0688)
	escape,     // a flight, a recall, a rest after one
	hazard,     // a hostile unit's zone kept out of (HH-0695)
	errand,     // a town errand
	social,     // chat, party and trade
	question,   // something for the Coordinator's judgement
	count
};
}

/// <summary>A kind's name as queries write it ("plan", "question").</summary>
std::string_view thought_kind_name(thought_kind::type kind);
/// <summary>A kind from its name; nullopt for an unknown one.</summary>
std::optional<thought_kind::type> thought_kind_of(std::string_view name);

/// <summary>One thought: a global sequence number (the query cursor), when it was had and what.</summary>
/// <tags>thoughts</tags>
struct thought
{
	std::uint64_t seq = 0;
	std::int64_t unix_ms = 0;   // wall clock (shown as UTC)
	bot_time ms = 0;            // the bot clock
	thought_kind::type kind = thought_kind::plan;
	std::string text;           // one sentence; control and non-ASCII bytes are '?'
};

/// <summary>A fixed ring of thoughts, oldest out. Its slots are made once; a push reuses a slot's string.</summary>
/// <tags>thoughts, ring buffer</tags>
class thought_ring
{
public:
	explicit thought_ring(std::size_t capacity);
	void push(std::uint64_t seq, std::int64_t unix_ms, bot_time ms, thought_kind::type kind, std::string_view text);
	std::size_t size() const { return m_count; }
	std::size_t capacity() const { return m_slots.size(); }
	/// <summary>The newest thought; nullptr when empty.</summary>
	const thought* latest() const;
	/// <summary>Each thought, oldest first.</summary>
	template <typename visitor>
	void for_each(visitor&& visit) const
	{
		const std::size_t first = (m_next + m_slots.size() - m_count) % m_slots.size();
		for (std::size_t i = 0; i < m_count; ++i) visit(m_slots[(first + i) % m_slots.size()]);
	}
	/// <summary>Each thought after sequence number after, oldest first; the older part is skipped by a binary search (sequence numbers
	/// rise through the ring), so a poll with a cursor reads only what is new.</summary>
	template <typename visitor>
	void for_each_after(std::uint64_t after, visitor&& visit) const
	{
		const std::size_t first = (m_next + m_slots.size() - m_count) % m_slots.size();
		const auto at = [&](std::size_t i) -> const thought& { return m_slots[(first + i) % m_slots.size()]; };
		std::size_t low = 0;
		std::size_t high = m_count;
		while (low < high)
		{
			const std::size_t mid = low + (high - low) / 2;
			if (at(mid).seq <= after) low = mid + 1;
			else high = mid;
		}
		for (std::size_t i = low; i < m_count; ++i) visit(at(i));
	}

private:
	std::vector<thought> m_slots;
	std::size_t m_next = 0;    // the slot the next push writes
	std::size_t m_count = 0;
};

/// <summary>A query's filter: bots by account or character name (any, case-insensitive), kinds, a cursor, a time window, a line limit.</summary>
/// <tags>thoughts, query</tags>
struct thought_query
{
	std::vector<std::string> bots;   // empty: every bot
	std::uint32_t kinds = 0;         // a bit per thought_kind; 0: every kind
	std::optional<std::uint64_t> since;   // only thoughts after this cursor, oldest first; without it the newest
	std::optional<int> last_seconds;      // only thoughts this recent
	int limit = 0;                        // lines; 0: thought_settings.default_lines
};

/// <summary>An endpoint reply: an HTTP status and a plain-text body.</summary>
struct thought_reply
{
	int status = 200;
	std::string body;
};

/// <summary>The store every bot feeds (process-wide: thoughts()). Thread-safe; the endpoint reads it from its own thread.</summary>
/// <tags>thoughts, store, threading</tags>
/// <remarks>A bot's ring is made at its first thought and kept for the run, across logouts, so what led to an end can still be read. Only
/// configure is unguarded: call it before any other thread uses the store.</remarks>
class thought_stream
{
public:
	/// <summary>Takes the settings; a disabled stream drops every thought.</summary>
	void configure(const thought_settings& settings);
	bool enabled() const { return m_settings.enabled; }
	const thought_settings& settings() const { return m_settings; }

	/// <summary>A bot's session began (online) or ended (offline; its ring is kept).</summary>
	void set_online(std::string_view account, bool online);
	/// <summary>The character name a bot plays, once known.</summary>
	void set_character(std::string_view account, std::string_view character);

	/// <summary>Adds a thought to the bot's ring.</summary>
	void add(std::string_view account, thought_kind::type kind, std::string_view text, bot_time now, std::int64_t unix_ms);
	/// <summary>Whether a question on this topic may be asked by this bot now: at most one per thought_settings.question_repeat_seconds
	/// (true marks it asked). Checked before the question is formatted.</summary>
	bool may_ask(std::string_view account, std::string_view topic, bot_time now);

	/// <summary>The matching thoughts as text lines, then "cursor: N" (thought_query).</summary>
	thought_reply query(const thought_query& filter, bot_time now) const;
	/// <summary>The online bots, one line each with its latest thought.</summary>
	thought_reply bots() const;
	/// <summary>The bot's newest count thoughts as "kind: text", oldest first, each cut at max_chars (a report's context, HH-0735).</summary>
	std::vector<std::string> recent(std::string_view account, std::size_t count, std::size_t max_chars) const;
	/// <summary>Every matching thought (no limit, oldest first) as text lines, for a save; the count in out_count. Copied under the
	/// lock, formatted after it, so the bots wait only for the copy.</summary>
	std::string render_all(const thought_query& filter, bot_time now, std::size_t& out_count) const;

	/// <summary>The endpoint's route, request target to reply, with no socket: /thoughts, /questions, /bots, /save. save writes the
	/// text and returns the file's path, or an empty string when it could not. One /save per thoughts.save_cooldown_seconds; another
	/// inside it is a 429.</summary>
	thought_reply handle(std::string_view target, bot_time now, const std::function<std::string(std::string_view)>& save) const;

	/// <summary>Forgets every bot (the offline checks).</summary>
	void clear();

private:
	struct asked_topic
	{
		std::string topic;
		bot_time at = 0;
	};
	struct bot_entry
	{
		std::string account;
		std::string character;
		bool online = false;
		thought_ring ring;
		std::vector<asked_topic> asked;
		explicit bot_entry(std::size_t capacity) : ring(capacity) {}
	};

	/// <summary>A matching thought and its bot; valid only while m_mutex is held.</summary>
	struct hit
	{
		const thought* entry = nullptr;
		const bot_entry* bot = nullptr;
	};

	bot_entry& entry(std::string_view account);   // under m_mutex
	bool matches(const bot_entry& bot, const thought_query& filter) const;
	/// <summary>The matching thoughts over every bot, oldest first; under m_mutex.</summary>
	std::vector<hit> collect(const thought_query& filter, bot_time now) const;
	/// <summary>Whether a save may run now (save_cooldown_seconds since the last); true marks it run.</summary>
	bool claim_save(bot_time now) const;

	thought_settings m_settings;
	mutable std::mutex m_mutex;
	std::map<std::string, bot_entry, std::less<>> m_bots;
	std::uint64_t m_seq = 0;
	mutable std::optional<bot_time> m_last_save;   // under m_mutex
};

/// <summary>The process-wide thought stream.</summary>
thought_stream& thoughts();

/// <summary>The system clock in milliseconds since 1970.</summary>
std::int64_t unix_ms_now();

/// <summary>One line of a thought as the endpoint and a save write it: "[HH:MM:SS.mmmZ +S.Ss] #seq account (name) kind: text".</summary>
std::string thought_line(const thought& entry, std::string_view account, std::string_view character);

/// <summary>Parses a query string ("bot=a,b&kind=x,y&since=N&last=S&limit=N"); an error text instead for an unknown kind or a bad number.</summary>
std::optional<thought_query> parse_thought_query(std::string_view query, std::string& error);

/// <summary>Feeds a thought, and the same text to the log as "account: text" at level on channel when thoughts.to_log is set (or the
/// stream is off). The one call for a reasoning line: the text is never written twice.</summary>
/// <tags>thoughts, logging</tags>
void think(thought_kind::type kind, std::string_view account, std::string_view text, int level = hb::logger::level::log,
	hb::log_channel channel = hb::log_channel::brain);

/// <summary>A thought with no log line, for reasoning the log never carried (a flight's direction, a login).</summary>
void keep_thought(thought_kind::type kind, std::string_view account, std::string_view text);

/// <summary>A question for the Coordinator, throttled per bot and topic (question_repeat_seconds); make_text is called only when it
/// will be asked. Memory only: no log line.</summary>
template <typename text_maker>
void ask(std::string_view account, std::string_view topic, text_maker&& make_text)
{
	thought_stream& stream = thoughts();
	if (!stream.enabled() || !stream.may_ask(account, topic, now_ms())) return;
	const std::string text = make_text();
	stream.add(account, thought_kind::question, text, now_ms(), unix_ms_now());
}

/// <summary>A report candidate: logged at level on channel as "account: report candidate: fact" (always, as before), filed as a report
/// (bot_reports.h, its kind from the topic) and asked as "fact - question?" (throttled on topic).</summary>
void report_candidate(std::string_view account, std::string_view topic, std::string_view fact, std::string_view question,
	hb::log_channel channel = hb::log_channel::brain, int level = hb::logger::level::warn);

/// <summary>A choice made from scored options (scores below 0 were not open): a choice thought naming the pick and its score, the
/// runner-up and the next few, how many were weighed and why; memory only. When the runner-up scores within thoughts.close_share of the
/// pick and close_hint is not empty, a question "Two subject options within N%: a (x) vs b (y) - close_hint?" too. label names an option
/// by its index; the runner-up is runner_up()'s (bot_intelligence.h).</summary>
/// <tags>thoughts, choices, questions</tags>
void think_choice(std::string_view account, std::string_view subject, std::span<const double> scores, std::size_t chosen,
	const std::function<std::string(std::size_t)>& label, std::string_view why, std::string_view close_hint);

} // namespace hb::bot_host
