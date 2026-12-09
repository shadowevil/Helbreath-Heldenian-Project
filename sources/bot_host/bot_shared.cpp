// bot_shared.cpp: the faction pools and their files. Notes: bot_shared.h.

#include "bot_shared.h"
#include "bot_map.h"
#include "bot_platform.h"
#include "bot_spots.h"
#include "bot_thoughts.h"
#include "json.hpp"
#include "log.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstdlib>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <system_error>

namespace hb::bot_host
{

using json = nlohmann::ordered_json;

constexpr double seconds_per_hour = 3600.0;
constexpr double seconds_per_minute = 60.0;

shared_pool::shared_pool(std::string faction, const shared_settings& settings)
	: m_faction(std::move(faction))
	, m_settings(settings)
{
}

void shared_pool::set_clock(double seconds)
{
	if (seconds > m_clock) m_clock = seconds;
}

int shared_pool::band_of(int level) const
{
	return std::max(level, 0) / std::max(m_settings.level_band_width, 1);
}

double shared_pool::weight(double record_clock, double memory_seconds) const
{
	if (memory_seconds <= 0.0) return 0.0;
	return std::exp(-std::max(m_clock - record_clock, 0.0) / memory_seconds);
}

double shared_pool::spot_memory() const { return m_settings.spot_memory_hours * seconds_per_hour; }
double shared_pool::danger_memory() const { return m_settings.danger_memory_hours * seconds_per_hour; }
double shared_pool::hazard_memory() const { return m_settings.hazard_memory_minutes * seconds_per_minute; }
double shared_pool::box_in_memory() const { return m_settings.box_in_memory_hours * seconds_per_hour; }
double shared_pool::leg_memory() const { return m_settings.leg_memory_hours * seconds_per_hour; }

/// <summary>Chebyshev distance, the game's tile reach.</summary>
static int tile_distance(int ax, int ay, int bx, int by)
{
	return std::max(std::abs(ax - bx), std::abs(ay - by));
}

void shared_pool::fold_reporters(spot_lore& lore, std::size_t keep) const
{
	if (lore.reporters.size() <= keep) return;
	std::stable_sort(lore.reporters.begin(), lore.reporters.end(), [](const spot_reporter& a, const spot_reporter& b) { return a.clock > b.clock; });
	const double memory = spot_memory();
	for (std::size_t i = keep; i < lore.reporters.size(); ++i)
	{
		const spot_reporter& folded = lore.reporters[i];
		const double fade = memory > 0.0 ? std::exp(-std::max(lore.clock - folded.clock, 0.0) / memory) : 0.0;
		lore.others.seconds += folded.seconds * fade;
		lore.others.exp += folded.exp * fade;
		lore.others.bad_ends += folded.bad_ends * fade;
	}
	lore.reporters.resize(keep);
}

spot_lore& shared_pool::touch_spot(const std::string& spot, int level, build_kind build)
{
	const int band = band_of(level);
	auto [found, made] = m_spots.try_emplace({spot, band, build});
	spot_lore& lore = found->second;
	if (made)
	{
		lore.key = spot;
		lore.band = band;
		lore.build = build;
	}
	else
	{
		const double fade = weight(lore.clock, spot_memory());
		for (double* sum : {&lore.seconds, &lore.exp, &lore.kills, &lore.deaths, &lore.flights, &lore.bad_ends, &lore.others.seconds,
			&lore.others.exp, &lore.others.bad_ends})
		{
			*sum *= fade;
		}
	}
	lore.clock = m_clock;
	m_dirty = true;
	return lore;
}

spot_reporter& shared_pool::touch_reporter(spot_lore& lore, const std::string& bot)
{
	const auto found = std::find_if(lore.reporters.begin(), lore.reporters.end(), [&bot](const spot_reporter& entry) { return entry.bot == bot; });
	if (found != lore.reporters.end())
	{
		const double fade = weight(found->clock, spot_memory());
		found->seconds *= fade;
		found->exp *= fade;
		found->bad_ends *= fade;
		found->clock = m_clock;
		return *found;
	}
	fold_reporters(lore, static_cast<std::size_t>(std::max(m_settings.max_reporters, 1) - 1));
	lore.reporters.push_back({bot, 0.0, 0.0, 0.0, m_clock});
	return lore.reporters.back();
}

void shared_pool::add_visit(const std::string& spot, int level, build_kind build, const std::string& bot, const spot_visit& visit)
{
	spot_lore& lore = touch_spot(spot, level, build);
	const double bad_end = std::max(visit.bad_end, 0.0);
	lore.seconds += std::max(visit.seconds, 0.0);
	lore.exp += std::max(visit.exp, 0.0);
	lore.kills += std::max(visit.kills, 0.0);
	lore.deaths += std::max(visit.deaths, 0.0);
	lore.bad_ends += bad_end;
	spot_reporter& reporter = touch_reporter(lore, bot);
	reporter.seconds += std::max(visit.seconds, 0.0);
	reporter.exp += std::max(visit.exp, 0.0);
	reporter.bad_ends += bad_end;
}

void shared_pool::add_flight(const std::string& spot, int level, build_kind build, const std::string& bot)
{
	spot_lore& lore = touch_spot(spot, level, build);
	lore.flights += 1.0;   // on the record only: a flight is no time there, so it does not make the bot a reporter
}

void shared_pool::add_spot_charge(const std::string& spot, int level, build_kind build, const std::string& bot, double deaths, double bad_ends)
{
	spot_lore& lore = touch_spot(spot, level, build);
	lore.deaths += std::max(deaths, 0.0);
	lore.bad_ends += std::max(bad_ends, 0.0);
	touch_reporter(lore, bot).bad_ends += std::max(bad_ends, 0.0);
}

void shared_pool::add_death(const std::string& map, int x, int y, int killer_config, int level, const std::string& bot)
{
	m_deaths.push_back({map, x, y, killer_config, band_of(level), m_clock, bot});
	m_dirty = true;
}

void shared_pool::add_hazard(const std::string& map, int x, int y, int config_id, int radius, const std::string& bot)
{
	m_dirty = true;
	const auto same = std::find_if(m_hazards.begin(), m_hazards.end(), [&](const hazard_lore& entry)
	{
		return entry.config_id == config_id && entry.map == map && tile_distance(entry.x, entry.y, x, y) <= std::max(entry.radius, radius);
	});
	if (same == m_hazards.end())
	{
		m_hazards.push_back({map, x, y, config_id, radius, m_clock, bot});
		return;
	}
	*same = {map, x, y, config_id, radius, m_clock, bot};
}

void shared_pool::add_box_in(const std::string& map, int x, int y, const std::string& spot, const std::string& bot)
{
	m_dirty = true;
	const auto same = std::find_if(m_box_ins.begin(), m_box_ins.end(),
		[&](const box_in_lore& entry) { return entry.x == x && entry.y == y && entry.map == map && entry.spot == spot; });
	if (same == m_box_ins.end())
	{
		m_box_ins.push_back({map, x, y, spot, m_clock, bot});
		return;
	}
	same->clock = m_clock;
	same->bot = bot;
}

leg_lore& shared_pool::touch_leg(const std::string& from, const std::string& dest)
{
	auto [found, made] = m_legs.try_emplace({from, dest});
	leg_lore& leg = found->second;
	if (made)
	{
		leg.from = from;
		leg.dest = dest;
	}
	else
	{
		const double fade = weight(leg.clock, leg_memory());
		leg.samples *= fade;
		leg.deaths *= fade;
		leg.failures *= fade;
	}
	leg.clock = m_clock;
	m_dirty = true;
	return leg;
}

void shared_pool::add_leg_sample(leg_lore& leg, double seconds)
{
	leg.samples += 1.0;
	// A moving average: the first sample is the mean, later ones weigh 1 / samples, never less than 1 / window
	const double share = 1.0 / std::clamp(leg.samples, 1.0, static_cast<double>(std::max(m_settings.leg_window_samples, 1)));
	leg.mean_seconds += (seconds - leg.mean_seconds) * share;
}

void shared_pool::add_leg(const std::string& from, const std::string& dest, double seconds)
{
	if (seconds < 0.0 || seconds > m_settings.max_leg_seconds) return;
	add_leg_sample(touch_leg(from, dest), seconds);
}

void shared_pool::add_leg_death(const std::string& from, const std::string& dest)
{
	touch_leg(from, dest).deaths += 1.0;
}

void shared_pool::add_leg_failure(const std::string& from, const std::string& dest)
{
	leg_lore& leg = touch_leg(from, dest);
	leg.failures += 1.0;
	if (m_settings.failed_leg_seconds > 0.0) add_leg_sample(leg, m_settings.failed_leg_seconds);
}

void shared_pool::occupy(const std::string& spot, int bot)
{
	m_occupied[bot] = spot;
}

void shared_pool::vacate(int bot)
{
	m_occupied.erase(bot);
}

const spot_lore* shared_pool::find_spot(const std::string& spot, int band, build_kind build) const
{
	const auto found = m_spots.find({spot, band, build});
	return found != m_spots.end() ? &found->second : nullptr;
}

const leg_lore* shared_pool::find_leg(std::string_view from, std::string_view dest) const
{
	const auto found = m_legs.find(std::pair<std::string, std::string>(from, dest));
	return found != m_legs.end() ? &found->second : nullptr;
}

double shared_pool::death_weight_near(const std::string& map, int x, int y, int radius) const
{
	double sum = 0.0;
	for (const death_lore& death : m_deaths)
	{
		if (death.map == map && tile_distance(death.x, death.y, x, y) <= radius) sum += weight(death.clock, danger_memory());
	}
	return sum;
}

double shared_pool::hazard_weight_near(const std::string& map, int x, int y, int extra) const
{
	double sum = 0.0;
	for (const hazard_lore& hazard : m_hazards)
	{
		if (hazard.map == map && tile_distance(hazard.x, hazard.y, x, y) <= hazard.radius + extra) sum += weight(hazard.clock, hazard_memory());
	}
	return sum;
}

double shared_pool::box_in_weight(const std::string& spot) const
{
	double sum = 0.0;
	for (const box_in_lore& box_in : m_box_ins)
	{
		if (box_in.spot == spot) sum += weight(box_in.clock, box_in_memory());
	}
	return sum;
}

int shared_pool::occupants(const std::string& spot) const
{
	return static_cast<int>(std::count_if(m_occupied.begin(), m_occupied.end(), [&spot](const auto& entry) { return entry.second == spot; }));
}

int shared_pool::occupants(const std::string& spot, int except_bot) const
{
	return static_cast<int>(std::count_if(m_occupied.begin(), m_occupied.end(),
		[&](const auto& entry) { return entry.second == spot && entry.first != except_bot; }));
}

shared_counts shared_pool::counts() const
{
	return {m_spots.size(), m_deaths.size(), m_hazards.size(), m_box_ins.size(), m_legs.size()};
}

/// <summary>Drops the records of a list faded under min_weight, then the oldest past cap (each kind fades with one memory, so the
/// oldest is the lowest weight). True when any went.</summary>
template <typename record_type>
static bool prune_list(std::vector<record_type>& records, const shared_pool& pool, double memory, double min_weight, int cap)
{
	const std::size_t before = records.size();
	std::erase_if(records, [&](const record_type& record) { return pool.weight(record.clock, memory) < min_weight; });
	const auto limit = static_cast<std::size_t>(std::max(cap, 0));
	if (records.size() > limit)
	{
		std::stable_sort(records.begin(), records.end(), [](const record_type& a, const record_type& b) { return a.clock > b.clock; });
		records.resize(limit);
	}
	return records.size() != before;
}

/// <summary>prune_list for a keyed map of records.</summary>
template <typename map_type>
static bool prune_map(map_type& records, const shared_pool& pool, double memory, double min_weight, int cap)
{
	const std::size_t before = records.size();
	std::erase_if(records, [&](const auto& entry) { return pool.weight(entry.second.clock, memory) < min_weight; });
	const auto limit = static_cast<std::size_t>(std::max(cap, 0));
	if (records.size() > limit)
	{
		std::vector<typename map_type::iterator> order;
		order.reserve(records.size());
		for (auto it = records.begin(); it != records.end(); ++it) order.push_back(it);
		std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a->second.clock > b->second.clock; });
		for (std::size_t i = limit; i < order.size(); ++i) records.erase(order[i]);
	}
	return records.size() != before;
}

void shared_pool::prune()
{
	const double floor = m_settings.min_weight;
	bool dropped = prune_map(m_spots, *this, spot_memory(), floor, m_settings.max_spot_records);
	dropped |= prune_list(m_deaths, *this, danger_memory(), floor, m_settings.max_deaths);
	dropped |= prune_list(m_hazards, *this, hazard_memory(), floor, m_settings.max_hazards);
	dropped |= prune_list(m_box_ins, *this, box_in_memory(), floor, m_settings.max_box_ins);
	dropped |= prune_map(m_legs, *this, leg_memory(), floor, m_settings.max_legs);
	if (dropped) m_dirty = true;
}

void shared_pool::clear()
{
	m_spots.clear();
	m_deaths.clear();
	m_hazards.clear();
	m_box_ins.clear();
	m_legs.clear();
	m_dirty = false;
}

/// <summary>Writes compact JSON text straight into one string, without a json tree (HH-0713: building and dumping the tree of a pool at its
/// caps cost most of a save's time). Keys come out in the order they are written, like the ordered_json it replaced.</summary>
/// <remarks>
/// - Strings are escaped (quote, backslash, control characters); other UTF-8 is written as it is. A byte that is not well-formed UTF-8
///   becomes U+FFFD, so the file always parses (the tree refused such a name and the pool then never saved). Two keys (spot keys, leg
///   names) that differ only in their invalid bytes therefore collapse to the same key on reload; the later record replaces the earlier.
/// - Numbers are the shortest text that reads back to the same double (std::to_chars); a whole double keeps a ".0", as nlohmann wrote it;
///   one that is not finite is null, which the loader refuses, as it always did.
/// </remarks>
class json_text_writer
{
public:
	explicit json_text_writer(std::size_t reserve_bytes) { m_text.reserve(reserve_bytes); }

	void begin_object()
	{
		begin_value();
		m_text += '{';
		m_first = true;
	}
	void end_object()
	{
		m_text += '}';
		m_first = false;
	}
	void begin_array()
	{
		begin_value();
		m_text += '[';
		m_first = true;
	}
	void end_array()
	{
		m_text += ']';
		m_first = false;
	}
	/// <summary>A key; the next value written is its value.</summary>
	void key(std::string_view name)
	{
		begin_value();
		write_string(name);
		m_text += ':';
		m_after_key = true;
	}
	void value(std::string_view text)
	{
		begin_value();
		write_string(text);
	}
	void value(double number)
	{
		begin_value();
		if (!std::isfinite(number))
		{
			m_text += "null";
			return;
		}
		std::array<char, 40> digits;
		const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), number);
		const std::string_view written(digits.data(), result.ptr);
		m_text += written;
		if (written.find_first_of(".eE") == std::string_view::npos) m_text += ".0";
	}
	template <std::integral integer_type>
		requires (!std::same_as<integer_type, bool>)
	void value(integer_type number)
	{
		begin_value();
		std::array<char, 24> digits;
		const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), number);
		m_text.append(digits.data(), result.ptr);
	}
	template <typename value_type>
	void field(std::string_view name, const value_type& content)
	{
		key(name);
		value(content);
	}
	std::string take() { return std::move(m_text); }

private:
	/// <summary>The comma between two values of one list, none after a key.</summary>
	void begin_value()
	{
		if (m_after_key)
		{
			m_after_key = false;
			return;
		}
		if (!m_first) m_text += ',';
		m_first = false;
	}

	/// <summary>How many bytes of well-formed UTF-8 start at text[at] (multi-byte only: the lead is 0x80 or more); 0 when they are not
	/// (Unicode table 3-7: no overlong forms, surrogates or code points past U+10FFFF).</summary>
	static std::size_t utf8_length(std::string_view text, std::size_t at)
	{
		const auto byte_at = [&](std::size_t index) { return static_cast<unsigned char>(text[index]); };
		const unsigned char lead = byte_at(at);
		unsigned char low = 0x80;
		unsigned char high = 0xBF;
		std::size_t length = 0;
		if (lead >= 0xC2 && lead <= 0xDF)
		{
			length = 2;
		}
		else if (lead >= 0xE0 && lead <= 0xEF)
		{
			length = 3;
			if (lead == 0xE0) low = 0xA0;
			if (lead == 0xED) high = 0x9F;
		}
		else if (lead >= 0xF0 && lead <= 0xF4)
		{
			length = 4;
			if (lead == 0xF0) low = 0x90;
			if (lead == 0xF4) high = 0x8F;
		}
		else
		{
			return 0;
		}
		if (at + length > text.size()) return 0;
		if (byte_at(at + 1) < low || byte_at(at + 1) > high) return 0;
		for (std::size_t i = 2; i < length; ++i)
		{
			if ((byte_at(at + i) & 0xC0) != 0x80) return 0;
		}
		return length;
	}

	void write_string(std::string_view text)
	{
		m_text += '"';
		std::size_t run_start = 0;   // the bytes from here are written as they are, once the run ends
		std::size_t at = 0;
		while (at < text.size())
		{
			const auto lead = static_cast<unsigned char>(text[at]);
			if (lead >= 0x20 && lead < 0x80 && lead != '"' && lead != '\\')
			{
				++at;
				continue;
			}
			std::size_t length = 1;
			std::string_view replacement;
			if (lead >= 0x80)
			{
				length = utf8_length(text, at);
				if (length > 0)
				{
					at += length;
					continue;
				}
				length = 1;
				replacement = "\xEF\xBF\xBD";
			}
			m_text.append(text, run_start, at - run_start);
			if (!replacement.empty())
			{
				m_text += replacement;
			}
			else
			{
				switch (lead)
				{
				case '"': m_text += "\\\""; break;
				case '\\': m_text += "\\\\"; break;
				case '\b': m_text += "\\b"; break;
				case '\f': m_text += "\\f"; break;
				case '\n': m_text += "\\n"; break;
				case '\r': m_text += "\\r"; break;
				case '\t': m_text += "\\t"; break;
				default: m_text += std::format("\\u{:04x}", static_cast<unsigned>(lead)); break;
				}
			}
			at += length;
			run_start = at;
		}
		m_text.append(text, run_start, text.size() - run_start);
		m_text += '"';
	}

	std::string m_text;
	bool m_first = true;        // no value yet in the object or list being written
	bool m_after_key = false;   // a key was just written: its value follows with no comma
};

std::string shared_pool::to_file_text(std::int64_t saved_at_unix) const
{
	// About what a record takes, so the string rarely grows while it is written (a pool at the default caps is 3.0 MB)
	constexpr std::size_t spot_bytes = 320;
	constexpr std::size_t reporter_bytes = 120;
	constexpr std::size_t death_bytes = 130;
	constexpr std::size_t hazard_bytes = 130;
	constexpr std::size_t box_in_bytes = 140;
	constexpr std::size_t leg_bytes = 170;
	std::size_t reporter_count = 0;
	for (const auto& [id, lore] : m_spots) reporter_count += lore.reporters.size();
	json_text_writer out(512 + m_spots.size() * spot_bytes + reporter_count * reporter_bytes + m_deaths.size() * death_bytes
		+ m_hazards.size() * hazard_bytes + m_box_ins.size() * box_in_bytes + m_legs.size() * leg_bytes);
	out.begin_object();
	out.field("version", file_version);
	out.field("faction", m_faction);
	out.field("saved_at_unix", saved_at_unix);
	out.field("pool_clock", m_clock);
	out.key("spots");
	out.begin_array();
	for (const auto& [id, lore] : m_spots)
	{
		out.begin_object();
		out.field("key", lore.key);
		out.field("band", lore.band);
		out.field("build", build_name(lore.build));
		out.field("seconds", lore.seconds);
		out.field("exp", lore.exp);
		out.field("kills", lore.kills);
		out.field("deaths", lore.deaths);
		out.field("flights", lore.flights);
		out.field("bad_ends", lore.bad_ends);
		out.field("clock", lore.clock);
		out.key("reporters");
		out.begin_array();
		for (const spot_reporter& reporter : lore.reporters)
		{
			out.begin_object();
			out.field("bot", reporter.bot);
			out.field("seconds", reporter.seconds);
			out.field("exp", reporter.exp);
			out.field("bad_ends", reporter.bad_ends);
			out.field("clock", reporter.clock);
			out.end_object();
		}
		out.end_array();
		out.key("others");
		out.begin_object();
		out.field("seconds", lore.others.seconds);
		out.field("exp", lore.others.exp);
		out.field("bad_ends", lore.others.bad_ends);
		out.end_object();
		out.end_object();
	}
	out.end_array();
	out.key("deaths");
	out.begin_array();
	for (const death_lore& death : m_deaths)
	{
		out.begin_object();
		out.field("map", death.map);
		out.field("x", death.x);
		out.field("y", death.y);
		out.field("killer_config", death.killer_config);
		out.field("band", death.band);
		out.field("clock", death.clock);
		out.field("bot", death.bot);
		out.end_object();
	}
	out.end_array();
	out.key("hazards");
	out.begin_array();
	for (const hazard_lore& hazard : m_hazards)
	{
		out.begin_object();
		out.field("map", hazard.map);
		out.field("x", hazard.x);
		out.field("y", hazard.y);
		out.field("config_id", hazard.config_id);
		out.field("radius", hazard.radius);
		out.field("clock", hazard.clock);
		out.field("bot", hazard.bot);
		out.end_object();
	}
	out.end_array();
	out.key("box_ins");
	out.begin_array();
	for (const box_in_lore& box_in : m_box_ins)
	{
		out.begin_object();
		out.field("map", box_in.map);
		out.field("x", box_in.x);
		out.field("y", box_in.y);
		out.field("spot", box_in.spot);
		out.field("clock", box_in.clock);
		out.field("bot", box_in.bot);
		out.end_object();
	}
	out.end_array();
	out.key("legs");
	out.begin_array();
	for (const auto& [id, leg] : m_legs)
	{
		out.begin_object();
		out.field("from", leg.from);
		out.field("dest", leg.dest);
		out.field("mean_seconds", leg.mean_seconds);
		out.field("samples", leg.samples);
		out.field("deaths", leg.deaths);
		out.field("failures", leg.failures);
		out.field("clock", leg.clock);
		out.end_object();
	}
	out.end_array();
	out.end_object();
	return out.take();
}

constexpr double max_pool_clock = 1e10;   // seconds; far past any real run, and still exact in a double
constexpr int max_tile = 1023;
constexpr int max_radius = 64;
constexpr int max_band = 1000;
constexpr int max_config_id = 1000000;

/// <summary>A non-negative amount from a record (0 when missing); throws when it is not a finite number.</summary>
static double amount(const json& entry, const char* key)
{
	const auto found = entry.find(key);
	if (found == entry.end()) return 0.0;
	if (!found->is_number()) throw std::runtime_error(std::format("'{}' is not a number", key));
	const double value = found->get<double>();
	if (!std::isfinite(value)) throw std::runtime_error(std::format("'{}' is not finite", key));
	return std::max(value, 0.0);
}

/// <summary>A present key's whole number, 64-bit (an unsigned one past the signed range is held at its top); throws when it is not one.</summary>
static std::int64_t whole64(const json& entry, const char* key)
{
	const json& value = entry.at(key);
	if (!value.is_number_integer()) throw std::runtime_error(std::format("'{}' is not a whole number", key));
	if (!value.is_number_unsigned()) return value.get<std::int64_t>();
	return static_cast<std::int64_t>(std::min<std::uint64_t>(value.get<std::uint64_t>(),
		static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())));
}

/// <summary>A whole number from a record, clamped to [low, high] (fallback when missing); throws when it is not a whole number.</summary>
static int whole(const json& entry, const char* key, int fallback, int low, int high)
{
	if (!entry.contains(key)) return fallback;
	return static_cast<int>(std::clamp<std::int64_t>(whole64(entry, key), low, high));
}

/// <summary>A list of records (empty when missing); throws when the key holds anything but an array.</summary>
static const json& records(const json& root, const char* key)
{
	static const json none = json::array();
	const auto found = root.find(key);
	if (found == root.end()) return none;
	if (!found->is_array()) throw std::runtime_error(std::format("'{}' is not a list", key));
	return *found;
}

void shared_pool::from_file_text(const std::string& text)
{
	clear();
	const json root = json::parse(text);
	if (!root.is_object()) throw std::runtime_error("it is not an object");
	const int version = whole(root, "version", -1, -1, max_config_id);
	if (version != file_version) throw std::runtime_error(std::format("version {} (this host reads {})", version, file_version));
	const std::string faction = root.at("faction").get<std::string>();
	if (faction != m_faction) throw std::runtime_error(std::format("it is the {} pool, not {}", faction, m_faction));
	if (!root.contains("pool_clock")) throw std::runtime_error("it has no pool_clock");
	const double pool_clock = amount(root, "pool_clock");
	if (pool_clock > max_pool_clock) throw std::runtime_error(std::format("pool_clock {} is past {}", pool_clock, max_pool_clock));
	// A record clock past the pool's (a hand edit) would never fade: brought back to the pool clock
	const auto clock_of = [pool_clock](const json& entry) { return std::min(amount(entry, "clock"), pool_clock); };
	const auto tile = [](const json& entry, const char* key) { return whole(entry, key, 0, 0, max_tile); };

	decltype(m_spots) spots;
	for (const json& entry : records(root, "spots"))
	{
		const auto build = parse_build(entry.at("build").get<std::string>());
		if (!build) throw std::runtime_error(std::format("spot build '{}' is not one", entry.at("build").get<std::string>()));
		spot_lore lore;
		lore.key = entry.at("key").get<std::string>();
		lore.band = whole(entry, "band", 0, 0, max_band);
		lore.build = *build;
		lore.seconds = amount(entry, "seconds");
		lore.exp = amount(entry, "exp");
		lore.kills = amount(entry, "kills");
		lore.deaths = amount(entry, "deaths");
		lore.flights = amount(entry, "flights");
		lore.bad_ends = amount(entry, "bad_ends");
		lore.clock = clock_of(entry);
		for (const json& reporter : records(entry, "reporters"))
		{
			lore.reporters.push_back({reporter.at("bot").get<std::string>(), amount(reporter, "seconds"), amount(reporter, "exp"),
				amount(reporter, "bad_ends"), clock_of(reporter)});
		}
		const json others = entry.value("others", json::object());
		if (!others.is_object()) throw std::runtime_error("spot 'others' is not an object");
		lore.others = {amount(others, "seconds"), amount(others, "exp"), amount(others, "bad_ends")};
		spots[{lore.key, lore.band, lore.build}] = std::move(lore);
	}
	std::vector<death_lore> deaths;
	for (const json& entry : records(root, "deaths"))
	{
		deaths.push_back({entry.at("map").get<std::string>(), tile(entry, "x"), tile(entry, "y"), whole(entry, "killer_config", -1, -1, max_config_id),
			whole(entry, "band", 0, 0, max_band), clock_of(entry), entry.value("bot", std::string())});
	}
	std::vector<hazard_lore> hazards;
	for (const json& entry : records(root, "hazards"))
	{
		if (!entry.contains("config_id")) throw std::runtime_error("a hazard has no config_id");
		hazards.push_back({entry.at("map").get<std::string>(), tile(entry, "x"), tile(entry, "y"), whole(entry, "config_id", 0, 0, max_config_id),
			whole(entry, "radius", 0, 0, max_radius), clock_of(entry), entry.value("bot", std::string())});
	}
	std::vector<box_in_lore> box_ins;
	for (const json& entry : records(root, "box_ins"))
	{
		box_ins.push_back({entry.at("map").get<std::string>(), tile(entry, "x"), tile(entry, "y"), entry.value("spot", std::string()),
			clock_of(entry), entry.value("bot", std::string())});
	}
	decltype(m_legs) legs;
	for (const json& entry : records(root, "legs"))
	{
		leg_lore leg{entry.at("from").get<std::string>(), entry.at("dest").get<std::string>(), amount(entry, "mean_seconds"),
			amount(entry, "samples"), amount(entry, "deaths"), amount(entry, "failures"), clock_of(entry)};
		legs[{leg.from, leg.dest}] = std::move(leg);
	}

	// Whole or nothing: only a file read to the end replaces the pool
	m_clock = pool_clock;
	m_spots = std::move(spots);
	m_deaths = std::move(deaths);
	m_hazards = std::move(hazards);
	m_box_ins = std::move(box_ins);
	m_legs = std::move(legs);
	const auto keep = static_cast<std::size_t>(std::max(m_settings.max_reporters, 1));
	for (auto& [id, lore] : m_spots) fold_reporters(lore, keep);
	m_dirty = false;
	prune();   // bots.json may hold smaller caps than the file was written with
}

constexpr std::int64_t max_heartbeat_ahead = 86400;   // a heartbeat read further ahead than this is brought back to it

/// <summary>What a lock file says.</summary>
struct lock_owner
{
	enum class state
	{
		missing,
		unknown,   // there, but it could not be opened or read: treated as live
		garbage,   // it opens but does not parse
		held,
	};
	state status = state::missing;
	std::string token;
	std::int64_t heartbeat_unix = 0;
	bool old = false;   // garbage whose file is older than lock_stale_seconds
	std::uint32_t pid = 0;   // the holder's process (HH-0744); 0 in a lock written before it: judged by heartbeat age alone
};

/// <summary>A file's whole text; nullopt when it cannot be opened or read to the end (on Linux a folder opens, and its read throws).</summary>
static std::optional<std::string> read_whole_file(const std::filesystem::path& file)
{
	try
	{
		std::ifstream in(file, std::ios::binary);
		if (!in) return std::nullopt;
		std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		if (in.bad()) return std::nullopt;
		return text;
	}
	catch (const std::exception&)
	{
		return std::nullopt;
	}
}

static lock_owner read_lock(const std::filesystem::path& lock, std::int64_t unix_now, int stale_seconds)
{
	using state = lock_owner::state;
	std::error_code ec;
	const bool exists = std::filesystem::exists(lock, ec);
	if (ec) return {state::unknown};
	if (!exists) return {state::missing};
	const std::optional<std::string> text = read_whole_file(lock);
	if (!text) return {state::unknown};
	try
	{
		const json root = json::parse(*text);
		if (!root.is_object() || !root.contains("heartbeat_unix")) throw std::runtime_error("no heartbeat_unix");
		const std::int64_t beat = whole64(root, "heartbeat_unix");
		// A pid that is not a whole number is no pid: the lock keeps its token and is judged by heartbeat age alone
		const auto found_pid = root.find("pid");
		const std::int64_t pid = found_pid != root.end() && found_pid->is_number_integer() ? whole64(root, "pid") : 0;
		return {state::held, root.at("token").get<std::string>(), std::clamp<std::int64_t>(beat, 0, unix_now + max_heartbeat_ahead), false,
			pid > 0 && pid <= std::numeric_limits<std::uint32_t>::max() ? static_cast<std::uint32_t>(pid) : 0};
	}
	catch (const std::exception&)
	{
		// Half-written by a host that died mid-write, or a stray file: stale only once it has sat untouched as long as a stale lock
		const auto written = std::filesystem::last_write_time(lock, ec);
		const bool old = !ec && std::filesystem::file_time_type::clock::now() - written > std::chrono::seconds(stale_seconds);
		return {state::garbage, std::string(), 0, old};
	}
}

shared_store::shared_store(const shared_settings& settings, std::filesystem::path dir, std::int64_t unix_now)
	: m_settings(settings)
	, m_dir(std::move(dir))
	, m_started_unix(unix_now)
	, m_next_upkeep_seconds(settings.save_seconds)
{
	std::random_device device;
	const std::uint64_t salt = (static_cast<std::uint64_t>(device()) << 32) | device();
	m_token = std::format("{}-{:016x}", unix_now, salt);
	std::error_code ec;
	std::filesystem::create_directories(m_dir, ec);
	if (ec) hb::logger::warn("Shared pools: cannot make {} ({}); the pools run in memory only", m_dir.string(), ec.message());
	remove_stale_lock_temporaries();

	m_files.reserve(factions.size());
	try
	{
		for (const std::string_view faction : factions)
		{
			// Into the list first, so a throw below still has its lock released
			faction_file& entry = m_files.emplace_back();
			entry.pool = std::make_unique<shared_pool>(std::string(faction), m_settings);
			entry.file = m_dir / std::format("{}.json", faction);
			entry.lock = m_dir / std::format("{}.json.lock", faction);
			lock_and_load(entry, unix_now, true);
			if (!entry.locked && !entry.io_warned && !entry.load_warned)
			{
				hb::logger::warn("Shared pool {}: {} is held by another host (a live lock); this host reads the pool but never writes it, and "
					"tries for the lock every {} s", faction, entry.file.string(), m_settings.save_seconds);
			}
			entry.base_clock = entry.pool->clock();
		}
	}
	catch (...)
	{
		release();   // no destructor runs for a constructor that throws
		throw;
	}
}

void shared_store::remove_stale_lock_temporaries() const
{
	const auto now = std::filesystem::file_time_type::clock::now();
	try
	{
		std::error_code ec;
		for (const auto& item : std::filesystem::directory_iterator(m_dir, ec))
		{
			try
			{
				const std::string name = item.path().filename().string();
				const bool lock_temporary = name.ends_with(".tmp") && std::any_of(factions.begin(), factions.end(),
					[&name](std::string_view faction) { return name.starts_with(std::format("{}.json.lock.", faction)); });
				if (!lock_temporary) continue;
				std::error_code item_ec;
				const auto written = std::filesystem::last_write_time(item.path(), item_ec);
				if (item_ec || now - written <= std::chrono::seconds(m_settings.lock_stale_seconds)) continue;   // perhaps a live host's write
				if (std::filesystem::remove(item.path(), item_ec)) hb::logger::log("Shared pools: removed a leftover lock file {}", name);
			}
			catch (const std::exception& failure)
			{
				hb::logger::warn("Shared pools: cannot look at {} ({}); left alone", item.path().string(), failure.what());
			}
		}
	}
	catch (const std::exception& failure)
	{
		hb::logger::warn("Shared pools: cannot list {} for leftover lock files ({})", m_dir.string(), failure.what());
	}
}

void shared_store::lock_and_load(faction_file& entry, std::int64_t unix_now, bool load_unlocked)
{
	const lock_attempt attempt = try_lock(entry, unix_now);
	entry.locked = attempt == lock_attempt::taken;
	if (attempt == lock_attempt::failed && !entry.io_warned)
	{
		entry.io_warned = true;
		hb::logger::warn("Shared pool {}: the lock {} cannot be read or written; this host runs the pool read-only and tries again every {} s",
			entry.pool->faction(), entry.lock.string(), m_settings.save_seconds);
	}
	if (entry.locked) entry.io_warned = false;
	if (!entry.locked && !load_unlocked) return;
	if (!load(entry, unix_now)) drop_lock(entry);
}

void shared_store::drop_lock(faction_file& entry) const
{
	if (!entry.locked && !entry.maybe_locked) return;
	entry.locked = false;
	entry.maybe_locked = false;
	const lock_owner owner = read_lock(entry.lock, 0, m_settings.lock_stale_seconds);
	std::error_code ec;
	if (owner.status == lock_owner::state::held && owner.token == m_token) std::filesystem::remove(entry.lock, ec);
}

shared_store::~shared_store()
{
	release();
}

shared_store::faction_file* shared_store::find(std::string_view faction)
{
	const auto found = std::find_if(m_files.begin(), m_files.end(), [faction](const faction_file& entry) { return entry.pool->faction() == faction; });
	return found != m_files.end() ? &*found : nullptr;
}

const shared_store::faction_file* shared_store::find(std::string_view faction) const
{
	const auto found = std::find_if(m_files.begin(), m_files.end(), [faction](const faction_file& entry) { return entry.pool->faction() == faction; });
	return found != m_files.end() ? &*found : nullptr;
}

shared_pool* shared_store::pool(std::string_view faction)
{
	faction_file* entry = find(faction);
	return entry ? entry->pool.get() : nullptr;
}

const shared_pool* shared_store::pool(std::string_view faction) const
{
	const faction_file* entry = find(faction);
	return entry ? entry->pool.get() : nullptr;
}

bool shared_store::read_only(std::string_view faction) const
{
	const faction_file* entry = find(faction);
	return !entry || !entry->locked;
}

bool shared_store::write_lock(const faction_file& entry, std::int64_t unix_now) const
{
	std::filesystem::path temporary = entry.lock;
	temporary += std::format(".{}.tmp", m_token);
	const json root = {{"token", m_token}, {"started_unix", m_started_unix}, {"heartbeat_unix", unix_now}, {"pid", current_process_id()}};
	std::error_code ec;
	{
		std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
		out << root.dump() << '\n';
		out.close();
		if (!out)
		{
			std::filesystem::remove(temporary, ec);
			return false;
		}
	}
	std::filesystem::rename(temporary, entry.lock, ec);
	if (ec)
	{
		std::filesystem::remove(temporary, ec);
		return false;
	}
	return true;
}

shared_store::lock_attempt shared_store::try_lock(faction_file& entry, std::int64_t unix_now)
{
	using state = lock_owner::state;
	const lock_owner owner = read_lock(entry.lock, unix_now, m_settings.lock_stale_seconds);
	if (owner.status == state::unknown) return lock_attempt::failed;   // perhaps a live host's: never taken unread
	if (owner.status == state::garbage)
	{
		if (!owner.old) return lock_attempt::live;
		hb::logger::log("Shared pool {}: the lock {} does not parse and is older than {} s; taken over", entry.pool->faction(), entry.lock.string(),
			m_settings.lock_stale_seconds);
	}
	if (owner.status == state::held && owner.token != m_token)
	{
		const std::int64_t stale = m_settings.lock_stale_seconds;
		// A heartbeat far in the future (a clock set back) is not trusted to stay live either
		const bool fresh = !owner.token.empty() && owner.heartbeat_unix + stale > unix_now && owner.heartbeat_unix <= unix_now + stale;
		// A host stopped without its release (the 2-hourly recycle kills it) leaves a fresh lock whose process is gone: taken at once
		// (HH-0744). A lock with no pid keeps the age rule alone
		const bool process_gone = owner.pid != 0 && !process_alive(owner.pid);
		if (fresh && !process_gone) return lock_attempt::live;
		if (process_gone && fresh)
		{
			hb::logger::log("Shared pool {}: the lock {} belongs to process {}, which is gone (last heartbeat {} s ago); taken over",
				entry.pool->faction(), entry.lock.string(), owner.pid, unix_now - owner.heartbeat_unix);
		}
		else
		{
			hb::logger::log("Shared pool {}: the lock {} is stale (last heartbeat {} s ago); taken over", entry.pool->faction(), entry.lock.string(),
				unix_now - owner.heartbeat_unix);
		}
	}
	if (!write_lock(entry, unix_now)) return lock_attempt::failed;
	// Another host renaming its own in the same instant wins here
	const lock_owner check = read_lock(entry.lock, unix_now, m_settings.lock_stale_seconds);
	if (check.status == state::held)
	{
		entry.maybe_locked = false;
		return check.token == m_token ? lock_attempt::taken : lock_attempt::live;
	}
	// Written but not read back: the file may carry this host's token, so drop_lock (or the end) removes it if so
	entry.maybe_locked = true;
	drop_lock(entry);
	std::error_code ec;
	if (std::filesystem::exists(entry.lock, ec) || ec) entry.maybe_locked = true;   // still there, unread: tried again at the end
	return lock_attempt::failed;
}

bool shared_store::refresh_lock(faction_file& entry, std::int64_t unix_now)
{
	const lock_owner owner = read_lock(entry.lock, unix_now, m_settings.lock_stale_seconds);
	if (owner.status == lock_owner::state::held && !owner.token.empty() && owner.token != m_token)
	{
		entry.locked = false;
		hb::logger::warn("Shared pool {}: the lock {} now belongs to another host; this host stops writing the pool", entry.pool->faction(),
			entry.lock.string());
		return false;
	}
	if (write_lock(entry, unix_now))
	{
		entry.io_warned = false;
	}
	else if (!entry.io_warned)
	{
		entry.io_warned = true;
		hb::logger::warn("Shared pool {}: cannot refresh the lock {}; tried again every {} s", entry.pool->faction(), entry.lock.string(),
			m_settings.save_seconds);
	}
	return true;
}

bool shared_store::load(faction_file& entry, std::int64_t unix_now)
{
	shared_pool& pool = *entry.pool;
	pool.clear();
	// The file is there but this host cannot read it: it must never be written over (an empty pool would replace it)
	const auto unsafe = [&](std::string_view why)
	{
		if (!entry.load_warned)
		{
			hb::logger::warn("Shared pool {}: {} {}; this host leaves it alone, runs the pool read-only and tries again every {} s", pool.faction(),
				entry.file.string(), why, m_settings.save_seconds);
		}
		else
		{
			hb::logger::debug("Shared pool {}: {} {} (again)", pool.faction(), entry.file.string(), why);
		}
		entry.load_warned = true;
		return false;
	};
	std::error_code ec;
	const bool exists = std::filesystem::exists(entry.file, ec);
	if (ec) return unsafe(std::format("cannot be checked ({})", ec.message()));
	if (!exists)
	{
		entry.load_warned = false;
		hb::logger::log("Shared pool {}: no file yet ({}); starting empty{}", pool.faction(), entry.file.string(), entry.locked ? "" : " (read-only)");
		return true;
	}
	if (!std::filesystem::is_regular_file(entry.file, ec) || ec) return unsafe("is not a regular file");
	const std::uintmax_t size = std::filesystem::file_size(entry.file, ec);
	if (ec) return unsafe(std::format("has no readable size ({})", ec.message()));

	std::string why_bad;   // set when the file was read and is not a pool file: the corrupt path
	if (size > shared_pool::max_file_bytes)
	{
		why_bad = std::format("{} bytes, over the {} a pool file may be", size, shared_pool::max_file_bytes);
	}
	else
	{
		const std::optional<std::string> text = read_whole_file(entry.file);
		if (!text) return unsafe("cannot be opened or read to the end");
		if (text->size() != size) return unsafe(std::format("read {} of its {} bytes", text->size(), size));   // a short read is not a bad file
		try
		{
			pool.from_file_text(*text);
		}
		catch (const std::exception& failure)
		{
			why_bad = failure.what();
		}
	}
	if (!why_bad.empty())
	{
		pool.clear();
		if (!entry.locked)
		{
			// Another host's file: never moved by this one
			hb::logger::warn("Shared pool {}: {} is not a pool file ({}); held by another host, so left alone; this host starts empty (read-only)",
				pool.faction(), entry.file.string(), why_bad);
			return true;
		}
		std::filesystem::path aside = entry.file;
		aside += std::format(".corrupt-{}", unix_now);
		std::filesystem::rename(entry.file, aside, ec);
		if (ec) return unsafe(std::format("is not a pool file ({}) and cannot be moved aside ({})", why_bad, ec.message()));
		report_candidate(std::format("shared-{}", pool.faction()), "shared_file", std::format("shared pool file {} is unreadable ({}); moved to {}, "
			"starting empty", entry.file.string(), why_bad, aside.filename().string()), "was the shared pool file edited by hand or written by "
			"another version");
		entry.load_warned = false;
		return true;
	}
	entry.load_warned = false;
	const shared_counts counts = pool.counts();
	hb::logger::log("Shared pool {}: read {}: {} spot records, {} deaths, {} hazards, {} box-ins, {} legs, clock {:.0f} s{}", pool.faction(),
		entry.file.string(), counts.spots, counts.deaths, counts.hazards, counts.box_ins, counts.legs, pool.clock(),
		entry.locked ? "" : " (read-only)");
	return true;
}

bool shared_store::save(faction_file& entry, std::int64_t unix_now)
{
	shared_pool& pool = *entry.pool;
	const auto started = std::chrono::steady_clock::now();
	std::filesystem::path temporary = entry.file;
	temporary += ".tmp";
	std::error_code ec;
	std::size_t bytes = 0;
	try
	{
		const std::string text = pool.to_file_text(unix_now);
		bytes = text.size() + 1;   // with its newline
		if (bytes > shared_pool::max_file_bytes)
		{
			// Written, the next load would refuse it and move it aside: the old file stays, the pool is kept in memory
			if (!entry.oversize_warned)
			{
				entry.oversize_warned = true;
				report_candidate(std::format("shared-{}", pool.faction()), "shared_oversize", std::format("shared pool {} would be {} bytes, over "
					"the {} a pool file may be; not saved, {} kept as it was", pool.faction(), bytes, shared_pool::max_file_bytes,
					entry.file.string()), "are the shared caps in bots.json too high");
			}
			return false;
		}
		std::filesystem::create_directories(m_dir, ec);
		std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
		out << text << '\n';
		out.close();   // the flush on close can fail too: check after it
		if (!out)
		{
			hb::logger::warn("Shared pool {}: cannot write {}", pool.faction(), temporary.string());
			return false;
		}
	}
	catch (const std::exception& failure)
	{
		hb::logger::warn("Shared pool {}: cannot save ({}); kept in memory", pool.faction(), failure.what());
		return false;
	}
	std::filesystem::rename(temporary, entry.file, ec);   // replaces the old file on Windows and POSIX alike
	if (ec)
	{
		hb::logger::warn("Shared pool {}: cannot replace {} ({})", pool.faction(), entry.file.string(), ec.message());
		return false;
	}
	pool.mark_clean();
	entry.oversize_warned = false;
	hb::logger::debug("Shared pool {}: saved {} bytes in {} ms", pool.faction(), bytes,
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
	return true;
}

void shared_store::upkeep(std::int64_t unix_now, bool every_pool)
{
	++m_upkeeps;
	faction_file* due = nullptr;   // an ordinary upkeep saves one changed pool: the one tried longest ago
	for (faction_file& entry : m_files)
	{
		if (entry.locked)
		{
			refresh_lock(entry, unix_now);
		}
		else
		{
			// The other host is gone (or the file readable again): the file is the newer truth, so it replaces what this host learned
			// while read-only
			lock_and_load(entry, unix_now, false);
			if (entry.locked)
			{
				hb::logger::log("Shared pool {}: took the lock {}; the pool was read again and is written from now on", entry.pool->faction(),
					entry.lock.string());
				entry.base_clock = entry.pool->clock() - m_run_seconds;
			}
		}
		entry.pool->prune();
		if (!entry.locked) continue;
		if (every_pool)
		{
			save(entry, unix_now);
		}
		else if (entry.pool->dirty() && (!due || entry.tried_upkeep < due->tried_upkeep))
		{
			due = &entry;
		}
	}
	if (!due) return;
	due->tried_upkeep = m_upkeeps;   // tried, not saved: a file that will not save does not starve the other
	save(*due, unix_now);
}

void shared_store::update(double run_seconds, std::int64_t unix_now)
{
	m_run_seconds = run_seconds;
	for (faction_file& entry : m_files) entry.pool->set_clock(entry.base_clock + run_seconds);
	if (run_seconds < m_next_upkeep_seconds) return;
	m_next_upkeep_seconds = run_seconds + m_settings.save_seconds;
	try
	{
		upkeep(unix_now, false);
	}
	catch (const std::exception& failure)
	{
		hb::logger::warn("Shared pools: upkeep failed ({}); tried again in {} s", failure.what(), m_settings.save_seconds);
	}
}

void shared_store::save_all(std::int64_t unix_now)
{
	try
	{
		upkeep(unix_now, true);
		for (const faction_file& entry : m_files)
		{
			const shared_counts counts = entry.pool->counts();
			hb::logger::log("Shared pool {}: {} spot records, {} deaths, {} hazards, {} box-ins, {} legs, clock {:.0f} s{}", entry.pool->faction(),
				counts.spots, counts.deaths, counts.hazards, counts.box_ins, counts.legs, entry.pool->clock(),
				entry.locked ? std::format("; saved to {}", entry.file.string()) : std::string(" (read-only, not saved)"));
		}
	}
	catch (const std::exception& failure)
	{
		hb::logger::warn("Shared pools: the final save failed ({})", failure.what());
	}
}

void shared_store::release()
{
	for (faction_file& entry : m_files)
	{
		try
		{
			drop_lock(entry);
		}
		catch (...)
		{
			// The lock goes stale on its own after lock_stale_seconds
		}
	}
}

void shared_reporter::set_pool(shared_pool* pool)
{
	if (pool == m_pool) return;
	vacate();
	m_leg.reset();
	m_pool = pool;
}

void shared_reporter::set_player(int level, build_kind build)
{
	m_level = std::max(level, 1);
	m_build = build;
}

void shared_reporter::visit(const std::string& spot, const spot_visit& visit)
{
	if (!m_pool) return;
	m_pool->add_visit(spot, m_level, m_build, m_bot, visit);
	m_pool->vacate(m_number);
}

void shared_reporter::flight(const std::string& spot)
{
	if (m_pool) m_pool->add_flight(spot, m_level, m_build, m_bot);
}

void shared_reporter::spot_charge(const std::string& spot, double deaths, double bad_ends)
{
	if (m_pool) m_pool->add_spot_charge(spot, m_level, m_build, m_bot, deaths, bad_ends);
}

void shared_reporter::death(const std::string& map, int x, int y, int killer_config, int level)
{
	if (!m_pool) return;
	m_pool->add_death(lowercase_map_name(map), x, y, killer_config, level, m_bot);
	m_pool->vacate(m_number);
}

void shared_reporter::hazard(const std::string& map, int x, int y, int config_id, int radius)
{
	if (m_pool) m_pool->add_hazard(lowercase_map_name(map), x, y, config_id, radius, m_bot);
}

void shared_reporter::box_in(const std::string& map, int x, int y, const std::string& spot)
{
	if (m_pool) m_pool->add_box_in(lowercase_map_name(map), x, y, spot, m_bot);
}

void shared_reporter::occupy(const std::string& spot)
{
	if (m_pool) m_pool->occupy(spot, m_number);
}

void shared_reporter::vacate()
{
	if (m_pool) m_pool->vacate(m_number);
}

void shared_reporter::leg_started(const std::string& from, const std::string& dest, std::int64_t now_ms)
{
	m_leg.reset();
	if (m_pool && from != dest) m_leg = open_leg{lowercase_map_name(from), lowercase_map_name(dest), now_ms};
}

void shared_reporter::leg_arrived(const std::string& map, std::int64_t now_ms)
{
	if (!m_leg) return;
	const open_leg leg = std::move(*m_leg);
	m_leg.reset();
	if (m_pool && lowercase_map_name(map) == leg.dest) m_pool->add_leg(leg.from, leg.dest, static_cast<double>(now_ms - leg.started_ms) / 1000.0);
}

void shared_reporter::leg_failed()
{
	if (!m_leg) return;
	const open_leg leg = std::move(*m_leg);
	m_leg.reset();
	if (m_pool) m_pool->add_leg_failure(leg.from, leg.dest);
}

void shared_reporter::leg_died(const std::string& map, std::int64_t now_ms)
{
	if (!m_leg) return;
	const open_leg leg = std::move(*m_leg);
	m_leg.reset();
	const std::string where = lowercase_map_name(map);
	if (m_pool && (where == leg.from || where == leg.dest) && static_cast<double>(now_ms - leg.started_ms) / 1000.0 <= m_pool->max_leg_seconds())
	{
		m_pool->add_leg_death(leg.from, leg.dest);
	}
}

void shared_reporter::william_leg(const std::string& hall, const std::string& dest, double seconds)
{
	if (m_pool) m_pool->add_leg("william:" + lowercase_map_name(hall), lowercase_map_name(dest), seconds);
}

shared_reader shared_reporter::reader(double curiosity, double caution) const
{
	shared_reader out;
	out.pool = m_pool;
	out.bot = m_bot;
	out.number = m_number;
	out.level = m_level;
	out.build = m_build;
	out.curiosity = curiosity;
	out.caution = caution;
	return out;
}

/// <summary>The reader's band, a wrong-band slip's shift counted.</summary>
static int reader_band(const shared_pool& pool, const shared_reader& reader)
{
	return std::max(pool.band_of(reader.level) + (reader.mistakes.wrong_band ? reader.mistakes.band_shift : 0), 0);
}

/// <summary>What a band's records count for a reader of own_band: its own band whole, a neighbour neighbour_band_weight, others nothing.</summary>
static double band_share_of(const shared_settings& settings, int own_band, int band)
{
	const int gap = std::abs(band - own_band);
	return gap == 0 ? 1.0 : gap == 1 ? settings.neighbour_band_weight : 0.0;
}

/// <summary>Others' part of one spot record, faded to now (others_part).</summary>
struct others_sums
{
	double seconds = 0.0;
	double exp = 0.0;
	double bad_ends = 0.0;
};

/// <summary>A spot record's time, exp and bad ends faded to now with the reader's own reporter entry taken out (never under 0); the other
/// reporters' names go into names when it is given (folded ones as one empty name).</summary>
static others_sums others_part(const shared_pool& pool, const spot_lore& lore, std::string_view bot, std::set<std::string>* names)
{
	const double fade = pool.weight(lore.clock, pool.spot_memory());
	others_sums sums{lore.seconds * fade, lore.exp * fade, lore.bad_ends * fade};
	for (const spot_reporter& entry : lore.reporters)
	{
		const double entry_fade = pool.weight(entry.clock, pool.spot_memory());
		if (entry.bot == bot)
		{
			sums.seconds -= entry.seconds * entry_fade;
			sums.exp -= entry.exp * entry_fade;
			sums.bad_ends -= entry.bad_ends * entry_fade;
		}
		else if (names && entry.seconds * entry_fade > 0.0)
		{
			names->insert(entry.bot);
		}
	}
	if (names && lore.others.seconds > 0.0) names->insert(std::string());
	return {std::max(sums.seconds, 0.0), std::max(sums.exp, 0.0), std::max(sums.bad_ends, 0.0)};
}

std::map<std::string, double, std::less<>> shared_map_seconds(const shared_reader& reader)
{
	std::map<std::string, double, std::less<>> seconds;
	if (!reader.pool) return seconds;
	const shared_pool& pool = *reader.pool;
	const int own_band = reader_band(pool, reader);
	for (const auto& [id, lore] : pool.spots())
	{
		const double share = band_share_of(pool.settings(), own_band, lore.band);
		if (share <= 0.0 || lore.build != reader.build) continue;
		seconds[lore.key.substr(0, lore.key.find(' '))] += share * others_part(pool, lore, reader.bot, nullptr).seconds;
	}
	return seconds;
}

double bad_end_evidence(const shared_settings& settings, double map_seconds)
{
	if (settings.bad_end_confidence_seconds <= 0.0) return 1.0;
	const double seconds = std::max(map_seconds, 0.0);
	return seconds / (seconds + settings.bad_end_confidence_seconds);
}

shared_spot_read read_shared_spot(const shared_reader& reader, const hunting_spot& spot, int reach_tiles, std::optional<double> map_seconds)
{
	shared_spot_read read;
	if (!reader.pool) return read;
	const shared_pool& pool = *reader.pool;
	const shared_settings& settings = pool.settings();
	const shared_mistakes& slip = reader.mistakes;
	const std::string key = spot.key();
	const int own_band = reader_band(pool, reader);
	const auto band_share = [&](int band) { return band_share_of(settings, own_band, band); };

	// What others measured there: the three bands, faded to now, the reader's own reporter entry taken out of each record
	double seconds = 0.0;
	double exp = 0.0;
	double bad_ends = 0.0;
	double flights = 0.0;
	std::set<std::string> names;
	for (int band = std::max(own_band - 1, 0); band <= own_band + 1; ++band)
	{
		const double share = band_share(band);
		const spot_lore* lore = share > 0.0 ? pool.find_spot(key, band, reader.build) : nullptr;
		if (!lore) continue;
		const others_sums sums = others_part(pool, *lore, reader.bot, &names);
		seconds += share * sums.seconds;
		exp += share * sums.exp;
		bad_ends += share * sums.bad_ends;
		flights += share * lore->flights * pool.weight(lore->clock, pool.spot_memory());
	}
	read.seconds = seconds;
	read.exp_rate = seconds > 0.0 ? exp / seconds * seconds_per_hour : 0.0;
	read.reporters = static_cast<int>(names.size());
	read.support = slip.lucky_report ? 1.0 : std::min(1.0, static_cast<double>(read.reporters) / std::max(settings.min_support, 1));
	if (seconds > 0.0 && seconds >= settings.min_shared_seconds)
	{
		read.trust = settings.shared_weight * read.support * (1.0 - std::clamp(reader.curiosity, 0.0, 1.0) * settings.curiosity_discount);
		read.effective_seconds = std::min(seconds * read.trust, settings.max_shared_seconds);
	}

	// Danger: others' deaths and flights near it, hostile units reported over it; a cautious bot believes them more
	const double believes = slip.warning_ignored ? 0.0
		: std::clamp(settings.caution_danger_base + std::clamp(reader.caution, 0.0, 1.0) * settings.caution_danger_weight, 0.0, 1.0);
	if (believes > 0.0)
	{
		for (const death_lore& death : pool.deaths())
		{
			if (death.map != spot.map || death.bot == reader.bot) continue;
			const double share = band_share(death.band);
			if (share <= 0.0 || tiles_from_spot(spot, {death.x, death.y}) > reach_tiles) continue;
			read.deaths += share * pool.weight(death.clock, pool.danger_memory());
		}
		for (const hazard_lore& hazard : pool.hazards())
		{
			if (hazard.map == spot.map && tiles_from_spot(spot, {hazard.x, hazard.y}) <= hazard.radius) read.hazards += pool.weight(hazard.clock, pool.hazard_memory());
		}
	}
	// HH-0772: bad ends shrink by the time behind them on the spot's map; a well-measured deadly map keeps its weight
	read.map_seconds = map_seconds ? *map_seconds : [&]
	{
		const auto all = shared_map_seconds(reader);
		const auto found = all.find(spot.map);
		return found != all.end() ? found->second : 0.0;
	}();
	read.evidence = bad_end_evidence(settings, read.map_seconds);
	read.bad_ends = read.evidence * believes * settings.shared_bad_end_weight * (bad_ends + settings.shared_flight_weight * flights);
	read.danger = 1.0 / (1.0 + settings.shared_death_scale * believes * read.deaths) * (1.0 - settings.hazard_spot_factor * std::min(read.hazards, 1.0));

	read.others = pool.occupants(key, reader.number);
	read.crowd = slip.crowd_follow ? 1.0 + settings.crowd_weight * read.others
		: 1.0 / (1.0 + settings.crowd_weight * std::max(read.others - settings.crowd_free, 0));
	return read;
}

double blend_shared_prior(double prior, const shared_spot_read& read, double prior_weight_seconds)
{
	const double weight = std::max(prior_weight_seconds, 1.0);
	return (prior * weight + read.exp_rate * read.effective_seconds) / (weight + read.effective_seconds);
}

int blend_leg_cost(const shared_settings& settings, double mean_seconds, double samples, double deaths, int base)
{
	const double count = std::max(samples, 0.0) + std::max(deaths, 0.0);
	if (count <= 0.0) return base;
	const double mean = (mean_seconds * std::max(samples, 0.0) + settings.failed_leg_seconds * std::max(deaths, 0.0)) / count;
	const double learned = mean / std::max(settings.leg_seconds_per_cost, 1.0) + std::max(deaths, 0.0) / count * settings.leg_death_cost;
	const double blended = (base * settings.leg_prior_samples + learned * count) / (settings.leg_prior_samples + count);
	return std::max(static_cast<int>(std::lround(blended)), base);
}

edge_cost_fn shared_edge_costs(const shared_pool& pool)
{
	if (pool.legs().empty() && pool.hazards().empty()) return {};
	const auto hazards = std::make_shared<std::map<std::string, double, std::less<>>>();   // map -> its faded hazard weights, summed once
	return [&pool, hazards](const route_edge& edge)
	{
		const shared_settings& settings = pool.settings();
		int cost = edge.door;
		if (const leg_lore* leg = pool.find_leg(edge.from, edge.dest))
		{
			const double fade = pool.weight(leg->clock, pool.leg_memory());
			cost = blend_leg_cost(settings, leg->mean_seconds, leg->samples * fade, leg->deaths * fade, edge.door);
		}
		cost += edge.surcharge;
		if (edge.passes)
		{
			auto found = hazards->find(edge.dest);
			if (found == hazards->end())
			{
				double weight = 0.0;
				for (const hazard_lore& hazard : pool.hazards())
				{
					if (hazard.map == edge.dest) weight += pool.weight(hazard.clock, pool.hazard_memory());
				}
				found = hazards->emplace(std::string(edge.dest), weight).first;
			}
			cost += static_cast<int>(std::lround(settings.hazard_map_cost * std::min(found->second, 1.0)));
		}
		return cost;
	};
}

shared_mistakes draw_shared_mistakes(const wits& wit, std::mt19937& random, int max_band_shift)
{
	shared_mistakes mistakes;
	if (!wit.slips(random)) return mistakes;
	std::array<int, 4> kinds{0, 1, 2, 3};
	const int count = std::clamp(wit.count(random, static_cast<int>(kinds.size())), 1, static_cast<int>(kinds.size()));
	for (int i = 0; i < count; ++i)
	{
		std::uniform_int_distribution<int> pick(i, static_cast<int>(kinds.size()) - 1);
		std::swap(kinds[static_cast<std::size_t>(i)], kinds[static_cast<std::size_t>(pick(random))]);
		switch (kinds[static_cast<std::size_t>(i)])
		{
		case 0:
		{
			const int shift = std::max(static_cast<int>(std::lround(wit.grow(1.0, std::max(max_band_shift, 1)))), 1);
			mistakes.wrong_band = true;
			mistakes.band_shift = std::uniform_int_distribution<int>(0, 1)(random) == 0 ? -shift : shift;
			break;
		}
		case 1: mistakes.lucky_report = true; break;
		case 2: mistakes.warning_ignored = true; break;
		default: mistakes.crowd_follow = true; break;
		}
	}
	return mistakes;
}

std::vector<std::string> shared_mistake_texts(const shared_mistakes& mistakes)
{
	std::vector<std::string> texts;
	if (mistakes.wrong_band) texts.push_back(std::format("reads the pool {} bands {}: the wrong level band", std::abs(mistakes.band_shift), mistakes.band_shift < 0 ? "below" : "above"));
	if (mistakes.lucky_report) texts.push_back("takes a lone report for the whole pool's word");
	if (mistakes.warning_ignored) texts.push_back("ignores the pool's deaths and hazards at the spots");
	if (mistakes.crowd_follow) texts.push_back("follows the crowd: takes the bots there for a sign of a good spot");
	return texts;
}

} // namespace hb::bot_host
