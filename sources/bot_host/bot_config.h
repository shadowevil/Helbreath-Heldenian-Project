// bot_config.h: bots.json, the bot host's settings (d-151), generated with defaults on first run.

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace hb::bot_host
{

/// <summary>Where the server's bot socket is and which file holds the shared secret.</summary>
/// <tags>bots.json, server, secret</tags>
struct server_settings
{
	std::string host = "127.0.0.1";   // IPv4 literal: the server's bot port listens on 127.0.0.1 only
	int port = 9909;                  // the server's bots.port default (server.local.json)
	std::string secret_path = "bot_secret.key";   // relative to the config folder unless absolute
};

/// <summary>The bot account names: prefix plus a zero-padded number (d-148), and the pool the host draws from.</summary>
/// <tags>bots.json, accounts</tags>
struct account_settings
{
	std::string prefix = "bot-";
	int digits = 6;
	int start = 1;
	int pool_size = 300;
};

/// <summary>The sine-wave population (d-149): online count between min and max over period_minutes.</summary>
/// <tags>bots.json, population, sine wave</tags>
struct population_settings
{
	int min = 20;
	int max = 200;
	double period_minutes = 1440.0;
	double phase_minutes = 0.0;
	double jitter = 0.1;
	int logins_per_minute = 10;
};

/// <summary>One weighted behaviour type, with the maps and level range it plays in.</summary>
/// <tags>bots.json, behaviours</tags>
struct behaviour_settings
{
	std::string name;
	int weight = 0;
	std::vector<std::string> maps;
	int level_min = 1;
	int level_max = 180;
};

/// <summary>How a leaving bot logs out (d-149): inside one of the buildings, untouched for idle_seconds.</summary>
/// <tags>bots.json, logout</tags>
struct logout_settings
{
	std::vector<std::string> buildings;
	int idle_seconds = 12;
	int task_timeout_seconds = 600;
};

/// <summary>Where the server's world files are, read-only (HH-0653): the .amd tile maps and world.db.</summary>
/// <tags>bots.json, world, map data</tags>
struct world_settings
{
	std::string mapdata_dir = "../mapdata";    // relative to the config folder unless absolute (game/server/bots -> game/server/mapdata)
	std::string world_db = "../db/world.db";
};

/// <summary>How the bots walk (HH-0653).</summary>
/// <tags>bots.json, movement, pacing</tags>
struct movement_settings
{
	int step_interval_ms = 560;          // between walk steps; raised to the honest minimum (532) when lower
	int task_timeout_seconds = 300;      // one walk or door task
};

/// <summary>Where the bot reports go (d-156).</summary>
/// <tags>bots.json, reports</tags>
struct report_settings
{
	std::string dir = "reports";   // relative to the config folder unless absolute
};

/// <summary>The whole of bots.json.</summary>
/// <tags>bots.json, config</tags>
struct bot_config
{
	server_settings server;
	account_settings accounts;
	population_settings population;
	std::vector<behaviour_settings> behaviours;
	logout_settings logout;
	world_settings world;
	movement_settings movement;
	report_settings reports;
};

/// <summary>Reads bots.json from the config folder, writing it with defaults first when it does not exist.</summary>
/// <tags>bots.json, config, first run</tags>
/// <remarks>An existing file is never rewritten, not even when it fails to parse: the error is logged and nullopt returned, as when its existence cannot be checked or server.port is not 1 to 65535. Keys it lacks take their defaults.</remarks>
std::optional<bot_config> load_or_create_config(const std::filesystem::path& config_dir);

/// <summary>Resolves a path from bots.json: absolute as given, otherwise relative to the config folder.</summary>
/// <tags>bots.json, paths</tags>
std::filesystem::path resolve_config_path(const std::filesystem::path& config_dir, const std::string& path);

} // namespace hb::bot_host
