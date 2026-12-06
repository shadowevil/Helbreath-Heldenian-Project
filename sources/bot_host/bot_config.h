// bot_config.h: bots.json, the bot host's settings (d-151), generated with defaults on first run.

#pragma once

#include <filesystem>
#include <map>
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
	double jitter = 0.1;                   // a fraction of the amplitude, drawn afresh once a minute
	int logins_per_minute = 10;            // also spaces the logins evenly (the staggered start)
	int relogin_cooldown_seconds = 60;     // a bot that logged out waits this long before it may log in again
	int drain_minutes = 15;                // at shutdown, how long the bots get to leave through a building before they log out where they stand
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

/// <summary>How a leaving bot logs out (d-149): inside one of its home town's buildings, untouched for idle_seconds.</summary>
/// <tags>bots.json, logout</tags>
struct logout_settings
{
	std::map<std::string, std::vector<std::string>> town_buildings;   // town map -> the building maps a bot of that town logs out in (barracks never)
	int idle_seconds = 12;               // never below 11 (the client's logout count)
	int task_timeout_seconds = 600;      // the whole walk to a building; past it the bot logs out where it stands
	int max_building_failures = 3;       // buildings tried before the bot logs out where it stands (a report candidate)
};

/// <summary>The wander task (the placeholder behaviour until HH-0655): random walks in the home town.</summary>
/// <tags>bots.json, wander, behaviour</tags>
struct wander_settings
{
	int min_minutes = 1;
	int max_minutes = 5;
	int leg_min_tiles = 6;
	int leg_max_tiles = 25;      // a short leg keeps a leaving bot's wait short
	int pause_min_seconds = 2;
	int pause_max_seconds = 8;
	double long_pause_chance = 0.15;     // a pause that runs long instead, as a player reading chat or the map
	int long_pause_max_seconds = 45;
	double stop_chance = 0.25;           // a leg that stops part way for a moment, then carries on
	int building_weight = 4;             // where a leg goes: near a listed building's entrance,
	int player_weight = 2;               // near another player in view,
	int random_weight = 4;               // or a random reachable tile
};

/// <summary>Joining a town (HH-0655 will request it): never below min_level (2.20 Game.cpp RequestCivilRightHandler: level 5).</summary>
/// <tags>bots.json, citizenship</tags>
/// <remarks>The bot host makes no citizenship request yet: every bot is a traveller with a home town derived from its number.</remarks>
struct citizenship_settings
{
	int min_level = 5;
};

/// <summary>Where the server's world files are, read-only (HH-0653): the .amd tile maps and world.db.</summary>
/// <tags>bots.json, world, map data</tags>
struct world_settings
{
	std::string mapdata_dir = "../mapdata";    // relative to the config folder unless absolute (game/server/bots -> game/server/mapdata)
	std::string world_db = "../db/world.db";
	std::string formulas_dir = "../formulas";  // the server's formula files: the level exp table and the HP/MP/SP maxima (HH-0663)
};

/// <summary>A personality trait's range: each bot draws its value once, from its account number and brain.seed.</summary>
/// <tags>bots.json, brain, personality</tags>
struct trait_range
{
	double min = 0.0;
	double max = 1.0;
};

/// <summary>The personality ranges (HH-0655 plan section 4); every bot's traits fall inside them.</summary>
/// <tags>bots.json, brain, personality</tags>
struct personality_ranges
{
	trait_range caution{0.2, 0.8};          // how early it drinks, flees and avoids danger
	trait_range sociability{0.1, 0.9};      // parties and idles near others
	trait_range chattiness{0.0, 0.6};       // how often it says something
	trait_range greed{0.2, 0.8};            // how much loot it carries before selling
	trait_range curiosity{0.1, 0.6};        // how often it tries a hunting spot it knows little about
	trait_range session_minutes{30.0, 180.0};   // how long it likes to play in one sitting
	trait_range pause_scale{0.7, 1.5};      // stretches every pause it makes
};

/// <summary>The brain (HH-0655): the seed its personalities come from, the build weights, the trait ranges, where each bot's knowledge
/// file lives and whether each decision is logged.</summary>
/// <tags>bots.json, brain</tags>
/// <remarks>An account keeps its personality from run to run while seed stays the same; change seed to deal every bot a new one
/// (a build once chosen is kept in the bot's knowledge file: stats cannot be reset).</remarks>
struct brain_settings
{
	int seed = 1;
	int warrior_weight = 60;                // builds.warrior
	int mage_weight = 40;                   // builds.mage
	personality_ranges personality;
	std::string knowledge_dir = "brains";   // relative to the config folder unless absolute
	bool decision_log = true;               // one line per decision on the brain log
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
	wander_settings wander;
	citizenship_settings citizenship;
	world_settings world;
	movement_settings movement;
	report_settings reports;
	brain_settings brain;
};

/// <summary>Reads bots.json from the config folder, writing it with defaults first when it does not exist.</summary>
/// <tags>bots.json, config, first run</tags>
/// <remarks>An existing file is never rewritten, not even when it fails to parse: the error is logged and nullopt returned, as when its existence cannot be checked or server.port is not 1 to 65535. Keys it lacks take their defaults.</remarks>
std::optional<bot_config> load_or_create_config(const std::filesystem::path& config_dir);

/// <summary>Resolves a path from bots.json: absolute as given, otherwise relative to the config folder.</summary>
/// <tags>bots.json, paths</tags>
std::filesystem::path resolve_config_path(const std::filesystem::path& config_dir, const std::string& path);

} // namespace hb::bot_host
