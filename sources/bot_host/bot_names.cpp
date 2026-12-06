// bot_names.cpp: generation and loading of bot-names.json (d-154).

#include "bot_names.h"
#include "log.h"
#include "json.hpp"
#include "game/credential_rules.h"
#include <array>
#include <cstdint>
#include <fstream>
#include <set>
#include <stdexcept>
#include <system_error>

namespace hb::bot_host
{

constexpr std::string_view names_file_name = "bot-names.json";
constexpr std::size_t min_name_length = 4;

constexpr std::array<std::string_view, 50> name_starts{
	"Al", "Bel", "Cor", "Dar", "El", "Fen", "Gal", "Har", "Is", "Jor",
	"Kel", "Lor", "Mor", "Nor", "Or", "Per", "Quel", "Ral", "Sar", "Tor",
	"Ul", "Val", "Wen", "Xan", "Yor", "Zan", "Ar", "Bran", "Cal", "Dra",
	"Eri", "Fal", "Gor", "Hal", "Ith", "Kas", "Lyr", "Mal", "Ner", "Ori",
	"Rhy", "Syl", "Thal", "Ven", "Wyn", "Ael", "Bor", "Cyr", "Dun", "Eld"};

constexpr std::array<std::string_view, 24> name_middles{
	"a", "e", "i", "o", "u", "an", "en", "in", "or", "ar", "el", "il",
	"ra", "ri", "ro", "la", "li", "na", "ne", "va", "da", "do", "th", "ma"};

constexpr std::array<std::string_view, 30> name_ends{
	"dor", "wen", "mir", "ric", "las", "ion", "ath", "dil", "gar", "wyn",
	"nar", "ros", "eth", "iel", "orn", "us", "an", "is", "or", "ia",
	"ra", "en", "ar", "ius", "ard", "ys", "yn", "ek", "on", "ir"};

/// <summary>splitmix64: a fixed, portable generator, so the name list is the same everywhere.</summary>
/// <tags>random, deterministic</tags>
class name_random
{
public:
	explicit name_random(std::uint64_t seed) : m_state(seed) {}

	std::size_t below(std::size_t bound)
	{
		m_state += 0x9E3779B97F4A7C15ull;
		std::uint64_t z = m_state;
		z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
		z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
		z ^= z >> 31;
		return static_cast<std::size_t>(z % bound);
	}

private:
	std::uint64_t m_state;
};

static std::string lowercase(std::string_view text)
{
	std::string out(text);
	for (char& letter : out)
	{
		if (letter >= 'A' && letter <= 'Z') letter = static_cast<char>(letter - 'A' + 'a');
	}
	return out;
}

bool is_valid_bot_name(std::string_view name)
{
	if (name.size() < min_name_length || name.size() > hb::shared::credentials::max_name_length) return false;
	if (name[0] < 'A' || name[0] > 'Z') return false;
	for (const char letter : name)
	{
		if (!((letter >= 'A' && letter <= 'Z') || (letter >= 'a' && letter <= 'z'))) return false;
	}
	return hb::shared::credentials::is_valid_new_name(name);
}

std::vector<std::string> generate_bot_names()
{
	constexpr std::uint64_t seed = 0x48424F544E414D45ull;   // "HBOTNAME"
	constexpr std::size_t max_draws = generated_name_count * 100;

	name_random random(seed);
	std::vector<std::string> names;
	std::set<std::string> seen;   // lowercase
	names.reserve(generated_name_count);

	for (std::size_t draw = 0; draw < max_draws && names.size() < generated_name_count; ++draw)
	{
		std::string name(name_starts[random.below(name_starts.size())]);
		if (random.below(2) == 0) name += name_middles[random.below(name_middles.size())];
		name += name_ends[random.below(name_ends.size())];
		if (!is_valid_bot_name(name)) continue;
		if (seen.insert(lowercase(name)).second) names.push_back(std::move(name));
	}

	if (names.size() != generated_name_count)
	{
		throw std::logic_error("the syllable tables cannot make enough distinct bot names");
	}
	return names;
}

std::optional<std::vector<std::string>> load_or_create_names(const std::filesystem::path& config_dir)
{
	const std::filesystem::path file = config_dir / names_file_name;
	std::error_code ec;
	const bool exists = std::filesystem::exists(file, ec);
	if (ec)
	{
		// Unknown is not missing: writing now could truncate a file that is there
		hb::logger::error("Cannot tell whether {} exists ({})", file.string(), ec.message());
		return std::nullopt;
	}
	if (!exists)
	{
		std::vector<std::string> names = generate_bot_names();
		const nlohmann::ordered_json root = {
			{"note", "Bot character names (d-154): 4 to 10 letters, first a capital, distinct ignoring case. Edit freely."},
			{"names", names},
		};
		std::ofstream out(file, std::ios::binary | std::ios::trunc);
		out << root.dump(1, '\t') << '\n';
		if (!out)
		{
			hb::logger::error("Could not write {}", file.string());
			return std::nullopt;
		}
		hb::logger::log("Wrote {} with {} generated names", file.string(), names.size());
		return names;
	}

	std::ifstream in(file, std::ios::binary);
	if (!in)
	{
		hb::logger::error("Could not read {}", file.string());
		return std::nullopt;
	}

	std::vector<std::string> raw;
	try
	{
		const nlohmann::json root = nlohmann::json::parse(in);
		raw = root.at("names").get<std::vector<std::string>>();
	}
	catch (const nlohmann::json::exception& e)
	{
		hb::logger::error("{} is not valid ({}); fix or delete it, it is never rewritten", file.string(), e.what());
		return std::nullopt;
	}

	std::vector<std::string> names;
	std::set<std::string> seen;
	std::size_t skipped = 0;
	for (auto& name : raw)
	{
		if (is_valid_bot_name(name) && seen.insert(lowercase(name)).second)
		{
			names.push_back(std::move(name));
		}
		else
		{
			++skipped;
		}
	}
	if (skipped > 0)
	{
		hb::logger::warn("{}: {} invalid or repeated name(s) skipped", file.string(), skipped);
	}
	if (names.empty())
	{
		hb::logger::error("{} holds no usable name", file.string());
		return std::nullopt;
	}
	hb::logger::log("Loaded {} names from {}", names.size(), file.string());
	return names;
}

} // namespace hb::bot_host
