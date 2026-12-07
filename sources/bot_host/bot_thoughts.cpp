// bot_thoughts.cpp: the thought stream's store, query and feeding calls. Notes: bot_thoughts.h.

#include "bot_thoughts.h"
#include "bot_reports.h"
#include "log.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <format>
#include <tuple>

namespace hb::bot_host
{

constexpr std::array<std::string_view, thought_kind::count> kind_names{"plan", "choice", "target", "spot", "fight", "pvp", "mistake", "escape",
	"hazard", "errand", "social", "question"};
constexpr std::size_t max_asked_topics = 64;   // question topics remembered per bot; the oldest is forgotten past it
constexpr std::size_t choice_options_shown = 5;   // the pick, the runner-up and three more

std::string_view thought_kind_name(thought_kind::type kind)
{
	return kind < thought_kind::count ? kind_names[kind] : "unknown";
}

std::optional<thought_kind::type> thought_kind_of(std::string_view name)
{
	for (std::size_t i = 0; i < kind_names.size(); ++i)
	{
		if (kind_names[i] == name) return static_cast<thought_kind::type>(i);
	}
	return std::nullopt;
}

std::int64_t unix_ms_now()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

thought_ring::thought_ring(std::size_t capacity)
	: m_slots(std::max<std::size_t>(capacity, 1))
{
}

void thought_ring::push(std::uint64_t seq, std::int64_t unix_ms, bot_time ms, thought_kind::type kind, std::string_view text)
{
	thought& slot = m_slots[m_next];
	slot.seq = seq;
	slot.unix_ms = unix_ms;
	slot.ms = ms;
	slot.kind = kind;
	slot.text.assign(text);
	// One line each, printable on any console: names come off the wire
	for (char& c : slot.text)
	{
		const auto byte = static_cast<unsigned char>(c);
		if (byte < 0x20 || byte >= 0x7f) c = '?';
	}
	m_next = (m_next + 1) % m_slots.size();
	m_count = std::min(m_count + 1, m_slots.size());
}

const thought* thought_ring::latest() const
{
	return m_count == 0 ? nullptr : &m_slots[(m_next + m_slots.size() - 1) % m_slots.size()];
}

std::string thought_line(const thought& entry, std::string_view account, std::string_view character)
{
	const std::int64_t day_ms = ((entry.unix_ms % 86400000) + 86400000) % 86400000;
	const std::string who = character.empty() ? std::string(account) : std::format("{} ({})", account, character);
	return std::format("[{:02}:{:02}:{:02}.{:03}Z +{:.1f}s] #{} {} {}: {}", day_ms / 3600000, day_ms / 60000 % 60, day_ms / 1000 % 60, day_ms % 1000,
		entry.ms / 1000.0, entry.seq, who, thought_kind_name(entry.kind), entry.text);
}

/// <summary>Whether two names are equal ignoring ASCII case.</summary>
static bool same_name(std::string_view a, std::string_view b)
{
	return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y)
	{
		return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
	});
}

/// <summary>A query value with %XX and '+' decoded.</summary>
static std::string url_decode(std::string_view text)
{
	std::string out;
	out.reserve(text.size());
	for (std::size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] == '+')
		{
			out.push_back(' ');
			continue;
		}
		int value = 0;
		if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(static_cast<unsigned char>(text[i + 1]))
			&& std::isxdigit(static_cast<unsigned char>(text[i + 2])))
		{
			std::from_chars(text.data() + i + 1, text.data() + i + 3, value, 16);
			out.push_back(static_cast<char>(value));
			i += 2;
			continue;
		}
		out.push_back(text[i]);
	}
	return out;
}

/// <summary>Calls visit for each comma-separated, non-empty part of text.</summary>
template <typename visitor>
static void for_each_part(std::string_view text, char separator, visitor&& visit)
{
	while (!text.empty())
	{
		const std::size_t cut = text.find(separator);
		const std::string_view part = text.substr(0, cut);
		if (!part.empty()) visit(part);
		if (cut == std::string_view::npos) break;
		text.remove_prefix(cut + 1);
	}
}

/// <summary>A whole number of at least minimum from text; nullopt when it is not one.</summary>
template <typename number_type>
static std::optional<number_type> parse_whole(std::string_view text, number_type minimum)
{
	number_type number{};
	const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), number);
	if (ec != std::errc{} || end != text.data() + text.size() || number < minimum) return std::nullopt;
	return number;
}

std::optional<thought_query> parse_thought_query(std::string_view query, std::string& error)
{
	thought_query parsed;
	bool ok = true;
	for_each_part(query, '&', [&](std::string_view pair)
	{
		if (!ok) return;
		const std::size_t eq = pair.find('=');
		const std::string_view key = pair.substr(0, eq);
		const std::string value = eq == std::string_view::npos ? std::string() : url_decode(pair.substr(eq + 1));
		if (key == "bot")
		{
			for_each_part(value, ',', [&parsed](std::string_view name) { parsed.bots.emplace_back(name); });
		}
		else if (key == "kind")
		{
			for_each_part(value, ',', [&](std::string_view name)
			{
				const auto kind = thought_kind_of(name);
				if (!kind)
				{
					std::string known;
					for (const std::string_view k : kind_names) known += std::format("{}{}", known.empty() ? "" : ",", k);
					error = std::format("unknown kind '{}'; kinds are {}", name, known);
					ok = false;
					return;
				}
				parsed.kinds |= 1u << *kind;
			});
		}
		else if (key == "since" || key == "last" || key == "limit")
		{
			bool number_ok = false;
			if (key == "since")
			{
				parsed.since = parse_whole<std::uint64_t>(value, 0);
				number_ok = parsed.since.has_value();
			}
			else
			{
				const auto number = parse_whole<int>(value, key == "limit" ? 1 : 0);
				number_ok = number.has_value();
				if (key == "limit") parsed.limit = number.value_or(0);
				else parsed.last_seconds = number;
			}
			if (!number_ok)
			{
				error = std::format("{}={} is not a whole number{}", key, value, key == "limit" ? " of at least 1" : "");
				ok = false;
			}
		}
		else
		{
			error = std::format("unknown key '{}'; keys are bot, kind, since, last, limit", key);
			ok = false;
		}
	});
	if (!ok) return std::nullopt;
	return parsed;
}

thought_stream& thoughts()
{
	static thought_stream stream;
	return stream;
}

void thought_stream::configure(const thought_settings& settings)
{
	m_settings = settings;
}

thought_stream::bot_entry& thought_stream::entry(std::string_view account)
{
	auto found = m_bots.find(account);
	if (found == m_bots.end())
	{
		found = m_bots.emplace(std::piecewise_construct, std::forward_as_tuple(account),
			std::forward_as_tuple(static_cast<std::size_t>(std::max(m_settings.buffer_size, 1)))).first;
		found->second.account = std::string(account);
	}
	return found->second;
}

void thought_stream::set_online(std::string_view account, bool online)
{
	if (!enabled()) return;
	const std::lock_guard lock(m_mutex);
	entry(account).online = online;
}

void thought_stream::set_character(std::string_view account, std::string_view character)
{
	if (!enabled()) return;
	const std::lock_guard lock(m_mutex);
	bot_entry& bot = entry(account);
	if (bot.character != character) bot.character.assign(character);
}

void thought_stream::add(std::string_view account, thought_kind::type kind, std::string_view text, bot_time now, std::int64_t unix_ms)
{
	if (!enabled()) return;
	const std::lock_guard lock(m_mutex);
	entry(account).ring.push(++m_seq, unix_ms, now, kind, text);
}

bool thought_stream::may_ask(std::string_view account, std::string_view topic, bot_time now)
{
	if (!enabled()) return false;
	const std::lock_guard lock(m_mutex);
	std::vector<asked_topic>& asked = entry(account).asked;
	const auto found = std::find_if(asked.begin(), asked.end(), [topic](const asked_topic& known) { return known.topic == topic; });
	const bot_time repeat_ms = static_cast<bot_time>(m_settings.question_repeat_seconds) * 1000;
	if (found != asked.end())
	{
		if (!reached(now, found->at + repeat_ms)) return false;
		found->at = now;
		return true;
	}
	if (asked.size() >= max_asked_topics)
	{
		asked.erase(std::min_element(asked.begin(), asked.end(), [](const asked_topic& a, const asked_topic& b) { return a.at < b.at; }));
	}
	asked.push_back({std::string(topic), now});
	return true;
}

bool thought_stream::matches(const bot_entry& bot, const thought_query& filter) const
{
	if (filter.bots.empty()) return true;
	return std::any_of(filter.bots.begin(), filter.bots.end(), [&bot](const std::string& name)
	{
		return same_name(name, bot.account) || (!bot.character.empty() && same_name(name, bot.character));
	});
}

std::vector<thought_stream::hit> thought_stream::collect(const thought_query& filter, bot_time now) const
{
	std::vector<hit> hits;
	const bot_time window_start = filter.last_seconds ? now - static_cast<bot_time>(*filter.last_seconds) * 1000 : 0;
	for (const auto& [account, bot] : m_bots)
	{
		if (!matches(bot, filter)) continue;
		const auto keep = [&](const thought& entry)
		{
			if (filter.kinds != 0 && (filter.kinds & (1u << entry.kind)) == 0) return;
			if (filter.last_seconds && entry.ms < window_start) return;
			hits.push_back({&entry, &bot});
		};
		if (filter.since) bot.ring.for_each_after(*filter.since, keep);
		else bot.ring.for_each(keep);
	}
	std::sort(hits.begin(), hits.end(), [](const hit& a, const hit& b) { return a.entry->seq < b.entry->seq; });
	return hits;
}

thought_reply thought_stream::query(const thought_query& filter, bot_time now) const
{
	const std::size_t limit = static_cast<std::size_t>(std::clamp(filter.limit > 0 ? filter.limit : m_settings.default_lines, 1,
		m_settings.max_reply_lines));
	const std::size_t max_bytes = static_cast<std::size_t>(m_settings.max_reply_kb) * 1024;
	// Pointers first, lines only for what is kept (an unfiltered query may match every bot's whole ring), all under one lock
	std::vector<std::string> lines;
	std::size_t matched = 0;
	std::uint64_t cursor = 0;
	bool cut_forward = false;
	{
		const std::lock_guard lock(m_mutex);
		const std::vector<hit> hits = collect(filter, now);
		matched = hits.size();
		cursor = m_seq;
		// With a cursor the oldest after it, so a poll never skips; without one the newest
		const bool forward = filter.since.has_value();
		const std::size_t take = std::min(hits.size(), limit);
		std::size_t bytes = 0;
		for (std::size_t n = 0; n < take; ++n)
		{
			const hit& found = hits[forward ? n : hits.size() - 1 - n];
			std::string line = thought_line(*found.entry, found.bot->account, found.bot->character);
			bytes += line.size() + 1;
			if (bytes > max_bytes && n > 0) break;
			lines.push_back(std::move(line));
			if (forward) cursor = found.entry->seq;
		}
		cut_forward = forward && lines.size() < hits.size();
		if (!cut_forward) cursor = m_seq;   // every match after the cursor was seen: carry on from the head
		if (!forward) std::reverse(lines.begin(), lines.end());
	}
	thought_reply reply;
	for (const std::string& line : lines)
	{
		reply.body += line;
		reply.body += '\n';
	}
	if (const std::size_t left_out = matched - lines.size(); left_out > 0)
	{
		reply.body += std::format("({} more matching not shown; {})\n", left_out, filter.since ? "poll again with since=cursor" : "raise limit= or narrow the filter");
	}
	reply.body += std::format("cursor: {}\n", cursor);
	return reply;
}

thought_reply thought_stream::bots() const
{
	thought_reply reply;
	int offline = 0;
	int online = 0;
	const std::lock_guard lock(m_mutex);
	for (const auto& [account, bot] : m_bots)
	{
		if (!bot.online)
		{
			++offline;
			continue;
		}
		++online;
		const thought* latest = bot.ring.latest();
		reply.body += std::format("{}{}: {} thoughts; latest {}\n", account, bot.character.empty() ? "" : std::format(" ({})", bot.character),
			bot.ring.size(), latest ? thought_line(*latest, account, bot.character) : std::string("none"));
	}
	reply.body += std::format("{} online, {} offline kept\n", online, offline);
	return reply;
}

std::string thought_stream::render_all(const thought_query& filter, bot_time now, std::size_t& out_count) const
{
	thought_query all = filter;
	all.since.reset();
	std::vector<std::pair<thought, const bot_entry*>> copies;
	std::map<const bot_entry*, std::pair<std::string, std::string>> names;
	{
		const std::lock_guard lock(m_mutex);
		const std::vector<hit> hits = collect(all, now);
		copies.reserve(hits.size());
		for (const hit& found : hits)
		{
			copies.emplace_back(*found.entry, found.bot);
			names.try_emplace(found.bot, found.bot->account, found.bot->character);
		}
	}
	// The bot pointers are only keys from here on: the names were copied with the thoughts
	std::string text;
	for (const auto& [entry, bot] : copies)
	{
		const auto& [account, character] = names.at(bot);
		text += thought_line(entry, account, character);
		text += '\n';
	}
	out_count = copies.size();
	return text;
}

bool thought_stream::claim_save(bot_time now) const
{
	const std::lock_guard lock(m_mutex);
	if (m_last_save && !reached(now, *m_last_save + static_cast<bot_time>(m_settings.save_cooldown_seconds) * 1000)) return false;
	m_last_save = now;
	return true;
}

thought_reply thought_stream::handle(std::string_view target, bot_time now, const std::function<std::string(std::string_view)>& save) const
{
	const std::size_t mark = target.find('?');
	const std::string_view path = target.substr(0, mark);
	const std::string_view query_text = mark == std::string_view::npos ? std::string_view() : target.substr(mark + 1);
	if (!enabled()) return {503, "the thought stream is off (thoughts.enabled in bots.json)\n"};
	if (path == "/bots") return bots();
	if (path != "/thoughts" && path != "/questions" && path != "/save")
	{
		return {404, "unknown path; use /thoughts, /questions, /bots or /save with bot=, kind=, since=, last=, limit=\n"};
	}
	std::string error;
	auto filter = parse_thought_query(query_text, error);
	if (!filter) return {400, error + "\n"};
	if (path == "/questions") filter->kinds = 1u << thought_kind::question;
	if (path != "/save") return query(*filter, now);
	if (!claim_save(now))
	{
		return {429, std::format("one save per {} s (thoughts.save_cooldown_seconds); try again later\n", m_settings.save_cooldown_seconds)};
	}
	std::size_t count = 0;
	const std::string text = render_all(*filter, now, count);
	const std::string file = save ? save(text) : std::string();
	if (file.empty()) return {500, "could not write the thoughts file\n"};
	return {200, std::format("saved {} thoughts to {}\n", count, file)};
}

std::vector<std::string> thought_stream::recent(std::string_view account, std::size_t count, std::size_t max_chars) const
{
	std::vector<std::string> lines;
	if (count == 0) return lines;
	const std::lock_guard lock(m_mutex);
	const auto found = m_bots.find(account);
	if (found == m_bots.end()) return lines;
	const thought_ring& ring = found->second.ring;
	std::size_t skip = ring.size() > count ? ring.size() - count : 0;
	ring.for_each([&](const thought& entry)
	{
		if (skip > 0)
		{
			--skip;
			return;
		}
		std::string line = std::format("{}: {}", thought_kind_name(entry.kind), entry.text);
		if (line.size() > max_chars) line.resize(max_chars);
		lines.push_back(std::move(line));
	});
	return lines;
}

void thought_stream::clear()
{
	const std::lock_guard lock(m_mutex);
	m_bots.clear();
	m_seq = 0;
	m_last_save.reset();
}

void keep_thought(thought_kind::type kind, std::string_view account, std::string_view text)
{
	thought_stream& stream = thoughts();
	if (stream.enabled()) stream.add(account, kind, text, now_ms(), unix_ms_now());
}

void think(thought_kind::type kind, std::string_view account, std::string_view text, int level, hb::log_channel channel)
{
	keep_thought(kind, account, text);
	const thought_stream& stream = thoughts();
	if (!stream.enabled() || stream.settings().to_log)
	{
		hb::logger::detail::write(static_cast<int>(channel), level, std::format("{}: {}", account, text));
	}
}

void report_candidate(std::string_view account, std::string_view topic, std::string_view fact, std::string_view question, hb::log_channel channel,
	int level)
{
	hb::logger::detail::write(static_cast<int>(channel), level, std::format("{}: report candidate: {}", account, fact));
	file_report(account, topic, fact, question);
	ask(account, std::format("report:{}", topic), [&] { return std::format("{} - {}?", fact, question); });
}

/// <summary>A score as a choice line shows it: whole above 100, else two places.</summary>
static std::string score_text(double score)
{
	return std::abs(score) >= 100.0 ? std::format("{:.0f}", score) : std::format("{:.2f}", score);
}

void think_choice(std::string_view account, std::string_view subject, std::span<const double> scores, std::size_t chosen,
	const std::function<std::string(std::size_t)>& label, std::string_view why, std::string_view close_hint)
{
	thought_stream& stream = thoughts();
	if (!stream.enabled() || chosen >= scores.size()) return;
	std::vector<std::size_t> others;
	for (std::size_t i = 0; i < scores.size(); ++i)
	{
		if (i != chosen && scores[i] >= 0.0) others.push_back(i);
	}
	// Stable, as runner_up() and the slips' nth_best rank them, so the runner-up named is theirs
	std::stable_sort(others.begin(), others.end(), [scores](std::size_t a, std::size_t b) { return scores[a] > scores[b]; });
	const std::size_t shown = std::min(others.size(), choice_options_shown - 1);
	const std::string picked = label(chosen);
	std::string text = std::format("{}: picks {} ({})", subject, picked, score_text(scores[chosen]));
	std::string runner;
	for (std::size_t i = 0; i < shown; ++i)
	{
		const std::string name = label(others[i]);
		if (i == 0) runner = name;
		text += std::format("{}{} ({}{})", i == 0 ? " over " : ", ", name, score_text(scores[others[i]]), i == 0 ? ", runner-up" : "");
	}
	text += std::format("; {} options weighed", others.size() + 1);
	if (!why.empty()) text += std::format("; {}", why);
	stream.add(account, thought_kind::choice, text, now_ms(), unix_ms_now());

	if (others.empty() || close_hint.empty()) return;
	const double a = scores[chosen];
	const double b = scores[others.front()];
	const double top = std::max(a, b);
	if (top <= 0.0 || std::abs(a - b) > stream.settings().close_share * top) return;
	ask(account, std::format("close:{}", subject), [&]
	{
		return std::format("Two {} options within {:.1f}%: {} ({}) vs {} ({}) - {}?", subject, std::abs(a - b) / top * 100.0, picked, score_text(a),
			runner, score_text(b), close_hint);
	});
}

} // namespace hb::bot_host
