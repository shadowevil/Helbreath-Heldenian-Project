// bot_knowledge.cpp: builds, personalities and the brain file. Notes: bot_knowledge.h.

#include "bot_knowledge.h"
#include "bot_log_channels.h"
#include "json.hpp"
#include "log.h"
#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>

namespace hb::bot_host
{

using json = nlohmann::ordered_json;

std::string_view build_name(build_kind build)
{
	return build == build_kind::mage ? "mage" : "warrior";
}

std::optional<build_kind> parse_build(std::string_view name)
{
	if (name == "warrior") return build_kind::warrior;
	if (name == "mage") return build_kind::mage;
	return std::nullopt;
}

build_kind infer_build(const stat_block& stats)
{
	return stats.intel + stats.mag > stats.str + stats.dex ? build_kind::mage : build_kind::warrior;
}

stat_block creation_stats(build_kind build, int base, int max_creation_stat, int points)
{
	stat_block stats{base, base, base, base, base, base};
	// In packet order: str, vit, dex, intel, mag, chr
	std::array<int*, 6> fields{&stats.str, &stats.vit, &stats.dex, &stats.intel, &stats.mag, &stats.chr};
	const std::array<int, 6> weights = build == build_kind::mage ? std::array<int, 6>{0, 2, 0, 4, 4, 0} : std::array<int, 6>{4, 3, 3, 0, 0, 0};
	const int cap = base + std::max(max_creation_stat, 0);

	for (int left = std::max(points, 0); left > 0; --left)
	{
		// The build stat furthest below its share: the largest weight / (given + 1); ties go to the earlier stat
		int best = -1;
		double best_need = 0.0;
		for (std::size_t i = 0; i < fields.size(); ++i)
		{
			if (weights[i] == 0 || *fields[i] >= cap) continue;
			const double need = weights[i] / static_cast<double>(*fields[i] - base + 1);
			if (best < 0 || need > best_need)
			{
				best = static_cast<int>(i);
				best_need = need;
			}
		}
		if (best < 0)
		{
			// Every build stat is full: the lowest other stat under its cap
			for (std::size_t i = 0; i < fields.size(); ++i)
			{
				if (*fields[i] < cap && (best < 0 || *fields[i] < *fields[static_cast<std::size_t>(best)])) best = static_cast<int>(i);
			}
		}
		if (best < 0) break;   // every stat is at its cap: the caller refused these rules
		++*fields[static_cast<std::size_t>(best)];
	}
	return stats;
}

/// <summary>splitmix64: a fixed, portable 64-bit mixer (the same numbers on every compiler).</summary>
static std::uint64_t next_mix(std::uint64_t& state)
{
	state += 0x9E3779B97F4A7C15ull;
	std::uint64_t z = state;
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
	return z ^ (z >> 31);
}

/// <summary>A number in [0, 1) from the mixer's top 53 bits.</summary>
static double next_unit(std::uint64_t& state)
{
	return static_cast<double>(next_mix(state) >> 11) * (1.0 / 9007199254740992.0);
}

static double draw(std::uint64_t& state, const trait_range& range)
{
	return range.min + (range.max - range.min) * next_unit(state);
}

personality personality::from_seed(int account_number, const brain_settings& settings)
{
	std::uint64_t state = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(account_number)) << 32)
		| static_cast<std::uint32_t>(settings.seed);
	next_mix(state);   // spread the two halves before the first draw

	personality traits;
	constexpr int max_build_weight = 1000000;   // keeps the sum far from overflow whatever bots.json says
	const int warrior = std::clamp(settings.warrior_weight, 0, max_build_weight);
	const int mage = std::clamp(settings.mage_weight, 0, max_build_weight);
	const double pick = next_unit(state) * (warrior + mage);
	traits.build = warrior + mage > 0 && pick >= warrior ? build_kind::mage : build_kind::warrior;
	const personality_ranges& ranges = settings.personality;
	traits.caution = draw(state, ranges.caution);
	traits.sociability = draw(state, ranges.sociability);
	traits.chattiness = draw(state, ranges.chattiness);
	traits.greed = draw(state, ranges.greed);
	traits.curiosity = draw(state, ranges.curiosity);
	traits.session_minutes = draw(state, ranges.session_minutes);
	traits.pause_scale = draw(state, ranges.pause_scale);
	return traits;
}

std::string personality::describe() const
{
	return std::format("{} caution {:.2f} sociability {:.2f} chattiness {:.2f} greed {:.2f} curiosity {:.2f} session {:.0f} min pauses x{:.2f}",
		build_name(build), caution, sociability, chattiness, greed, curiosity, session_minutes, pause_scale);
}

bot_knowledge::bot_knowledge(std::string account, int account_number, const brain_settings& settings)
	: m_account(std::move(account))
	, m_traits(personality::from_seed(account_number, settings))
{
}

void bot_knowledge::note_character(const std::string& name, int level, std::uint32_t exp, const std::string& map)
{
	m_character = name;
	m_level = level;
	m_exp = exp;
	m_map = map;
}

std::filesystem::path bot_knowledge::file_in(const std::filesystem::path& dir) const
{
	return dir / (m_account + ".json");
}

void bot_knowledge::reset()
{
	m_build.reset();
	m_sessions = 0;
	m_play_seconds = 0.0;
	m_character.clear();
	m_level = 0;
	m_exp = 0;
	m_map.clear();
	m_spots.clear();
	m_monsters.clear();
	m_deaths.clear();
}

const monster_stats* bot_knowledge::monster(int config_id) const
{
	const auto found = std::find_if(m_monsters.begin(), m_monsters.end(), [config_id](const monster_stats& entry) { return entry.config_id == config_id; });
	return found != m_monsters.end() ? &*found : nullptr;
}

void bot_knowledge::learn_kill(int config_id, int swings, double damage_per_hit_taken, bool was_hit)
{
	constexpr double weight_cap = 10.0;   // after ten kills each new one moves the average by a tenth
	auto found = std::find_if(m_monsters.begin(), m_monsters.end(), [config_id](const monster_stats& entry) { return entry.config_id == config_id; });
	if (found == m_monsters.end())
	{
		m_monsters.push_back({config_id, 0.0, 0.0, 0.0, 0});
		found = std::prev(m_monsters.end());
	}
	monster_stats& entry = *found;
	++entry.samples;
	const double share = 1.0 / std::min(static_cast<double>(entry.samples), weight_cap);
	entry.swings_to_kill += (swings - entry.swings_to_kill) * share;
	if (was_hit) entry.damage_per_hit = entry.damage_per_hit > 0.0 ? entry.damage_per_hit + (damage_per_hit_taken - entry.damage_per_hit) * share
		: damage_per_hit_taken;
}

bool bot_knowledge::load(const std::filesystem::path& dir)
{
	reset();
	const std::filesystem::path file = file_in(dir);
	std::error_code ec;
	if (!std::filesystem::exists(file, ec))
	{
		hb::logger::log<hb::log_channel::brain>("{}: no brain file yet; starting fresh ({})", m_account, m_traits.describe());
		return false;
	}

	try
	{
		std::ifstream in(file, std::ios::binary);
		const json root = json::parse(in);
		const int version = root.at("version").get<int>();
		if (version != file_version) throw std::runtime_error(std::format("version {} (this host reads {})", version, file_version));
		if (const auto build = parse_build(root.value("build", std::string()))) m_build = *build;
		m_sessions = root.value("sessions", 0);
		m_play_seconds = root.value("play_seconds", 0.0);
		if (const auto found = root.find("character"); found != root.end())
		{
			m_character = found->value("name", std::string());
			m_level = found->value("level", 0);
			m_exp = found->value("exp", std::uint32_t{0});
			m_map = found->value("map", std::string());
		}
		for (const auto& entry : root.value("spots", json::array()))
		{
			m_spots.push_back({entry.at("map").get<std::string>(), entry.value("cell_x", 0), entry.value("cell_y", 0), entry.value("seconds", 0.0),
				entry.value("kills", 0.0), entry.value("exp", 0.0), entry.value("deaths", 0.0), entry.value("damage_taken", 0.0),
				entry.value("potions_used", 0.0)});
		}
		for (const auto& entry : root.value("monsters", json::array()))
		{
			m_monsters.push_back({entry.at("config_id").get<int>(), entry.value("damage_per_hit", 0.0), entry.value("swings_to_kill", 0.0),
				entry.value("exp_seen", 0.0), entry.value("samples", 0)});
		}
		for (const auto& entry : root.value("deaths", json::array()))
		{
			m_deaths.push_back({entry.at("map").get<std::string>(), entry.value("x", 0), entry.value("y", 0), entry.value("killer", std::string()),
				entry.value("level", 0), entry.value("play_seconds", 0.0)});
		}
	}
	catch (const std::exception& failure)
	{
		reset();
		std::filesystem::path aside = file;
		// Timestamped, so a second bad file never replaces the first one kept for the report
		aside += std::format(".corrupt-{}",
			std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
		std::filesystem::rename(file, aside, ec);
		hb::logger::warn<hb::log_channel::brain>("{}: report candidate: brain file {} is unreadable ({}); moved to {}, starting fresh", m_account,
			file.string(), failure.what(), ec ? "nowhere (rename failed)" : aside.filename().string());
		return false;
	}
	hb::logger::log<hb::log_channel::brain>("{}: brain file read: build {}, {} sessions, {:.0f} s played, last level {}; {}", m_account,
		m_build ? build_name(*m_build) : "not chosen", m_sessions, m_play_seconds, m_level, m_traits.describe());
	return true;
}

bool bot_knowledge::save(const std::filesystem::path& dir) const
{
	json spots = json::array();
	for (const spot_stats& spot : m_spots)
	{
		spots.push_back({{"map", spot.map}, {"cell_x", spot.cell_x}, {"cell_y", spot.cell_y}, {"seconds", spot.seconds}, {"kills", spot.kills},
			{"exp", spot.exp}, {"deaths", spot.deaths}, {"damage_taken", spot.damage_taken}, {"potions_used", spot.potions_used}});
	}
	json monsters = json::array();
	for (const monster_stats& monster : m_monsters)
	{
		monsters.push_back({{"config_id", monster.config_id}, {"damage_per_hit", monster.damage_per_hit}, {"swings_to_kill", monster.swings_to_kill},
			{"exp_seen", monster.exp_seen}, {"samples", monster.samples}});
	}
	json deaths = json::array();
	for (const death_record& death : m_deaths)
	{
		deaths.push_back({{"map", death.map}, {"x", death.x}, {"y", death.y}, {"killer", death.killer}, {"level", death.level},
			{"play_seconds", death.play_seconds}});
	}
	const auto unix_seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	const json root = {
		{"version", file_version},
		{"account", m_account},
		{"saved_at_unix", unix_seconds},
		{"build", build_name(build())},
		{"build_chosen", m_build.has_value()},
		{"personality", {
			{"caution", m_traits.caution},
			{"sociability", m_traits.sociability},
			{"chattiness", m_traits.chattiness},
			{"greed", m_traits.greed},
			{"curiosity", m_traits.curiosity},
			{"session_minutes", m_traits.session_minutes},
			{"pause_scale", m_traits.pause_scale},
		}},
		{"sessions", m_sessions},
		{"play_seconds", m_play_seconds},
		{"character", {{"name", m_character}, {"level", m_level}, {"exp", m_exp}, {"map", m_map}}},
		{"spots", spots},
		{"monsters", monsters},
		{"deaths", deaths},
	};

	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	const std::filesystem::path file = file_in(dir);
	std::filesystem::path temporary = file;
	temporary += ".tmp";
	{
		std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
		out << root.dump(1, '\t') << '\n';
		out.close();   // the flush on close can fail too: check after it
		if (!out)
		{
			hb::logger::warn<hb::log_channel::brain>("{}: cannot write {}", m_account, temporary.string());
			return false;
		}
	}
	std::filesystem::rename(temporary, file, ec);   // replaces the old file on Windows and POSIX alike
	if (ec)
	{
		hb::logger::warn<hb::log_channel::brain>("{}: cannot replace {} ({})", m_account, file.string(), ec.message());
		return false;
	}
	return true;
}

} // namespace hb::bot_host
