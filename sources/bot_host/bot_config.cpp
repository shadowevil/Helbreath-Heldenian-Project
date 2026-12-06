// bot_config.cpp: bots.json defaults, generation and parsing (d-151, d-006 pattern).

#include "bot_config.h"
#include "log.h"
#include "json.hpp"
#include "net/bot_handshake.h"
#include <cstdint>
#include <format>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace hb::bot_host
{

using ordered_json = nlohmann::ordered_json;

constexpr std::string_view config_file_name = "bots.json";

/// <summary>The behaviour types bots.json starts with; the hoster edits weights, maps and levels.</summary>
/// <tags>bots.json, behaviours, defaults</tags>
static std::vector<behaviour_settings> default_behaviours()
{
	return {
		{"hunter", 35, {"huntzone1", "huntzone2", "huntzone3", "huntzone4", "aresdend1", "elvined1", "middleland"}, 1, 180},
		{"party_hunter", 15, {"middleland", "dglv2", "dglv3"}, 30, 180},
		{"trader", 10, {"aresden", "elvine"}, 1, 180},
		{"shopper", 10, {"aresden", "elvine"}, 1, 180},
		{"banker", 10, {"aresden", "elvine"}, 1, 180},
		{"crusader", 10, {"middleland", "btfield"}, 20, 180},
		{"idler", 10, {"aresden", "elvine"}, 1, 180},
	};
}

/// <summary>The indoor maps of both towns a bot may log out in (research: no indoor flag, so a curated list).</summary>
/// <tags>bots.json, logout, buildings, defaults</tags>
static std::vector<std::string> default_buildings()
{
	return {"cityhall_1", "gshop_1", "bsmith_1", "wrhus_1", "cath_1", "gldhall_1", "arewrhus",
		"cityhall_2", "gshop_2", "bsmith_2", "wrhus_2", "cath_2", "gldhall_2", "elvwrhus"};
}

/// <summary>The settings bots.json starts with, and what a key it lacks falls back to.</summary>
/// <tags>bots.json, defaults</tags>
static bot_config default_config()
{
	bot_config config;
	config.behaviours = default_behaviours();
	config.logout.buildings = default_buildings();
	return config;
}

/// <summary>bots.json as written on first run, from default_config().</summary>
/// <tags>bots.json, defaults, serialization</tags>
static ordered_json to_json(const bot_config& config)
{
	ordered_json behaviours = ordered_json::array();
	for (const auto& behaviour : config.behaviours)
	{
		behaviours.push_back({
			{"name", behaviour.name},
			{"weight", behaviour.weight},
			{"maps", behaviour.maps},
			{"level_min", behaviour.level_min},
			{"level_max", behaviour.level_max},
		});
	}

	return {
		{"server", {
			{"host", config.server.host},
			{"port", config.server.port},
			{"secret_path", config.server.secret_path},
		}},
		{"accounts", {
			{"prefix", config.accounts.prefix},
			{"digits", config.accounts.digits},
			{"start", config.accounts.start},
			{"pool_size", config.accounts.pool_size},
			{"password", "derived per account as HMAC-SHA256(secret, \"bot-password:\" + account name), 10 letters and digits; never stored"},
		}},
		{"population", {
			{"min", config.population.min},
			{"max", config.population.max},
			{"period_minutes", config.population.period_minutes},
			{"phase_minutes", config.population.phase_minutes},
			{"jitter", config.population.jitter},
			{"logins_per_minute", config.population.logins_per_minute},
		}},
		{"behaviours", behaviours},
		{"logout", {
			{"buildings", config.logout.buildings},
			{"idle_seconds", config.logout.idle_seconds},
			{"task_timeout_seconds", config.logout.task_timeout_seconds},
		}},
		{"world", {
			{"mapdata_dir", config.world.mapdata_dir},
			{"world_db", config.world.world_db},
		}},
		{"movement", {
			{"step_interval_ms", config.movement.step_interval_ms},
			{"task_timeout_seconds", config.movement.task_timeout_seconds},
		}},
		{"reports", {
			{"dir", config.reports.dir},
		}},
		{"safety", {
			{"note", "the server decides: its bot socket opens only when bots.enabled is true in server.local.json (d-153)"},
		}},
	};
}

/// <summary>Reads a key of an object, keeping the default when the key is missing or the object is not one.</summary>
/// <remarks>An int is read wide and refused (std::out_of_range) when it does not fit, so a huge value can never narrow into a valid-looking one.</remarks>
template <typename value_type>
static void read_key(const ordered_json& object, std::string_view key, value_type& out)
{
	const auto found = object.is_object() ? object.find(key) : object.end();
	if (found == object.end()) return;
	if constexpr (std::is_same_v<value_type, int>)
	{
		const auto wide = found->get<std::int64_t>();
		if (wide < std::numeric_limits<int>::min() || wide > std::numeric_limits<int>::max())
		{
			throw std::out_of_range(std::format("{} = {} does not fit an int", key, wide));
		}
		out = static_cast<int>(wide);
	}
	else
	{
		out = found->get<value_type>();
	}
}

/// <summary>A bot_config from parsed bots.json; keys it lacks keep their defaults.</summary>
/// <tags>bots.json, parsing</tags>
/// <remarks>Throws nlohmann::json::exception when a key holds the wrong type.</remarks>
static bot_config from_json(const ordered_json& root)
{
	bot_config config = default_config();

	const auto section = [&root](std::string_view name) -> ordered_json
	{
		const auto found = root.find(name);
		return found != root.end() ? *found : ordered_json::object();
	};

	const ordered_json server = section("server");
	read_key(server, "host", config.server.host);
	read_key(server, "port", config.server.port);
	read_key(server, "secret_path", config.server.secret_path);

	const ordered_json accounts = section("accounts");
	read_key(accounts, "prefix", config.accounts.prefix);
	read_key(accounts, "digits", config.accounts.digits);
	read_key(accounts, "start", config.accounts.start);
	read_key(accounts, "pool_size", config.accounts.pool_size);

	const ordered_json population = section("population");
	read_key(population, "min", config.population.min);
	read_key(population, "max", config.population.max);
	read_key(population, "period_minutes", config.population.period_minutes);
	read_key(population, "phase_minutes", config.population.phase_minutes);
	read_key(population, "jitter", config.population.jitter);
	read_key(population, "logins_per_minute", config.population.logins_per_minute);

	if (root.contains("behaviours"))
	{
		config.behaviours.clear();
		for (const auto& entry : root.at("behaviours"))
		{
			behaviour_settings behaviour;
			read_key(entry, "name", behaviour.name);
			read_key(entry, "weight", behaviour.weight);
			read_key(entry, "maps", behaviour.maps);
			read_key(entry, "level_min", behaviour.level_min);
			read_key(entry, "level_max", behaviour.level_max);
			config.behaviours.push_back(std::move(behaviour));
		}
	}

	const ordered_json logout = section("logout");
	read_key(logout, "buildings", config.logout.buildings);
	read_key(logout, "idle_seconds", config.logout.idle_seconds);
	read_key(logout, "task_timeout_seconds", config.logout.task_timeout_seconds);

	const ordered_json world = section("world");
	read_key(world, "mapdata_dir", config.world.mapdata_dir);
	read_key(world, "world_db", config.world.world_db);

	const ordered_json movement = section("movement");
	read_key(movement, "step_interval_ms", config.movement.step_interval_ms);
	read_key(movement, "task_timeout_seconds", config.movement.task_timeout_seconds);

	read_key(section("reports"), "dir", config.reports.dir);
	return config;
}

/// <summary>Whether the account settings can make a name the server's bot rule accepts: bot- plus six digits (d-148).</summary>
/// <tags>bots.json, accounts, validation</tags>
static bool accounts_valid(const account_settings& accounts)
{
	namespace wire = hb::shared::net::bot;
	if (accounts.prefix != wire::account_prefix || accounts.digits != static_cast<int>(wire::account_digits))
	{
		hb::logger::error("bots.json: accounts must be prefix \"{}\" with {} digits (d-148); found \"{}\" with {}",
			wire::account_prefix, wire::account_digits, accounts.prefix, accounts.digits);
		return false;
	}
	if (accounts.start < 0 || accounts.pool_size < 1 || accounts.start + accounts.pool_size > 1000000)
	{
		hb::logger::error("bots.json: accounts start {} and pool_size {} leave the six-digit range", accounts.start, accounts.pool_size);
		return false;
	}
	return true;
}

std::filesystem::path resolve_config_path(const std::filesystem::path& config_dir, const std::string& path)
{
	const std::filesystem::path given(path);
	return given.is_absolute() ? given : config_dir / given;
}

std::optional<bot_config> load_or_create_config(const std::filesystem::path& config_dir)
{
	const std::filesystem::path file = config_dir / config_file_name;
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
		const bot_config defaults = default_config();
		std::ofstream out(file, std::ios::binary | std::ios::trunc);
		out << to_json(defaults).dump(1, '\t') << '\n';
		if (!out)
		{
			hb::logger::error("Could not write {}", file.string());
			return std::nullopt;
		}
		hb::logger::log("Wrote {} with defaults", file.string());
		return defaults;
	}

	std::ifstream in(file, std::ios::binary);
	if (!in)
	{
		hb::logger::error("Could not read {}", file.string());
		return std::nullopt;
	}

	try
	{
		const ordered_json root = ordered_json::parse(in);
		bot_config config = from_json(root);
		if (!accounts_valid(config.accounts)) return std::nullopt;
		if (config.server.port < 1 || config.server.port > 65535)
		{
			hb::logger::error("bots.json: server.port {} is not a TCP port (1 to 65535)", config.server.port);
			return std::nullopt;
		}
		hb::logger::log("Loaded {}", file.string());
		return config;
	}
	catch (const nlohmann::json::exception& e)
	{
		hb::logger::error("{} is not valid ({}); fix or delete it, it is never rewritten", file.string(), e.what());
		return std::nullopt;
	}
	catch (const std::out_of_range& e)
	{
		hb::logger::error("{} is not valid ({}); fix or delete it, it is never rewritten", file.string(), e.what());
		return std::nullopt;
	}
}

} // namespace hb::bot_host
