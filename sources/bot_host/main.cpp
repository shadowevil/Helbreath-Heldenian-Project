// main.cpp: the bot host (HH-0649): simulated players for the server, run on the server's machine (d-147, d-150).
//
//   BotHost [--config-dir <dir>] --once [--walk-test [--door <map>]] [--bot <number>]
//     --config-dir  the folder holding bots.json, bot-names.json, the logs and reports (default: bots, beside the
//                   server when run from game/server); bots.json and bot-names.json are generated there on first run
//     --once        logs one bot in, stands 30 s in the game, logs it out and exits (a test of the login path)
//     --walk-test   with --once: instead of standing, goes through a door of its map, walks 25 steps on the other side and
//                   logs out (HH-0653); --door names the destination map, else the nearest usable door is taken
//     --bot         the account number --once uses (default: accounts.start in bots.json)
//   Without --once the host would run the population, which is not built yet (HH-0654).

#include "bot_config.h"
#include "bot_clock.h"
#include "bot_credentials.h"
#include "bot_log_channels.h"
#include "bot_map.h"
#include "bot_names.h"
#include "bot_net.h"
#include "bot_session.h"
#include "bot_walk_test.h"
#include "bot_world_db.h"
#include "log.h"
#include "version.h"
#include <charconv>
#include <chrono>
#include <csignal>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

namespace hb::bot_host
{

constexpr std::uint32_t once_stay_ms = 30000;
constexpr std::uint32_t walk_test_limit_ms = 15 * 60 * 1000;   // the walk test logs out after this whatever happened
constexpr int walk_test_steps = 25;
constexpr auto tick = std::chrono::milliseconds(20);

/// <summary>The command line.</summary>
struct options
{
	std::filesystem::path config_dir = "bots";
	bool once = false;
	bool walk_test = false;
	std::optional<std::string> door_to;
	std::optional<int> bot_number;
};

static volatile std::sig_atomic_t s_stop_requested = 0;

static void on_stop_signal(int)
{
	s_stop_requested = 1;
}

static void print_usage()
{
	std::cout << "Usage: BotHost [--config-dir <dir>] --once [--walk-test [--door <map>]] [--bot <number>]\n"
		"  --config-dir  folder for bots.json, bot-names.json, logs and reports (default: bots)\n"
		"  --once        log one bot in, stand 30 s, log it out and exit\n"
		"  --walk-test   with --once: go through a door, walk 25 steps beyond it, log out\n"
		"  --door        the walk test's destination map (default: the nearest usable door)\n"
		"  --bot         account number for --once (default: accounts.start)\n";
}

/// <summary>Parses the command line; nullopt (usage printed) when it is not understood.</summary>
static std::optional<options> parse_options(int argc, char** argv)
{
	options parsed;
	for (int i = 1; i < argc; ++i)
	{
		const std::string_view arg = argv[i];
		if (arg == "--once")
		{
			parsed.once = true;
		}
		else if (arg == "--walk-test")
		{
			parsed.walk_test = true;
		}
		else if (arg == "--door" && i + 1 < argc)
		{
			parsed.door_to = argv[++i];
		}
		else if (arg == "--config-dir" && i + 1 < argc)
		{
			parsed.config_dir = argv[++i];
		}
		else if (arg == "--bot" && i + 1 < argc)
		{
			const std::string_view text = argv[++i];
			int number = 0;
			const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), number);
			if (ec != std::errc{} || end != text.data() + text.size() || number < 0)
			{
				print_usage();
				return std::nullopt;
			}
			parsed.bot_number = number;
		}
		else
		{
			print_usage();
			return std::nullopt;
		}
	}
	return parsed;
}

/// <summary>Logs one bot in, keeps it in the game for once_stay_ms (or runs the walk test), logs it out cleanly. 0 when all of that worked.</summary>
/// <tags>bot host, test, login, logout, walk test</tags>
static int run_once(const bot_config& config, const std::vector<std::string>& names, std::shared_ptr<const bot_secret> secret,
	const navigation_world& world, int number, const options& parsed)
{
	net_service net;
	const session_context context{config, names, std::move(secret), net, world};
	bot_session session(context, number);
	std::optional<walk_test> test;
	if (parsed.walk_test) test.emplace(session, world, parsed.door_to, walk_test_steps);
	const std::uint32_t stay_ms = parsed.walk_test ? walk_test_limit_ms : once_stay_ms;
	session.start();

	bool reached_game = false;
	std::uint32_t in_game_since = 0;
	while (!session.finished())
	{
		session.update();
		if (session.current_state() == bot_session::state::in_game && !reached_game)
		{
			reached_game = true;
			in_game_since = now_ms();
		}
		if (test) test->update();
		if (s_stop_requested || (reached_game && now_ms() - in_game_since >= stay_ms))
		{
			session.request_logout();
		}
		std::this_thread::sleep_for(tick);
	}

	net.shutdown();   // lets the closing game connection flush and send its FIN
	const bool clean = reached_game && session.current_state() == bot_session::state::done && (!test || test->passed());
	hb::logger::log("--once{} finished: {}", parsed.walk_test ? " --walk-test" : "", clean ? "passed, logged out cleanly" : "failed");
	return clean ? 0 : 1;
}

static int run(int argc, char** argv)
{
	const auto parsed = parse_options(argc, argv);
	if (!parsed) return 2;

	std::error_code ec;
	const std::filesystem::path config_dir = std::filesystem::absolute(parsed->config_dir, ec);
	if (!ec) std::filesystem::create_directories(config_dir, ec);
	if (ec)
	{
		std::cerr << "Cannot use the config folder " << parsed->config_dir.string() << "\n";
		return 1;
	}

	hb::logger::initialize((config_dir / "logs").string());
	hb::logger::log("Bot host starting (protocol {}), config folder {}", hb::shared::version::protocol_version, config_dir.string());

	// Settings first, so a first run writes them even when the secret is not there yet
	const auto config = load_or_create_config(config_dir);
	if (!config) return 1;
	const auto names = load_or_create_names(config_dir);
	if (!names) return 1;

	const std::filesystem::path reports_dir = resolve_config_path(config_dir, config->reports.dir);
	std::filesystem::create_directories(reports_dir, ec);

	if (!parsed->once)
	{
		hb::logger::log("The population mode is not built yet (HH-0654); run with --once to test one bot");
		return 2;
	}

	const int number = parsed->bot_number.value_or(config->accounts.start);
	if (number >= 1000000)
	{
		hb::logger::error("Bot number {} does not fit six digits", number);
		return 2;
	}

	const auto secret = load_bot_secret(resolve_config_path(config_dir, config->server.secret_path));
	if (!secret) return 1;

	// The server's world files, read-only; the tile maps load as bots first need them
	const auto world = world_data::load(resolve_config_path(config_dir, config->world.world_db));
	if (!world) return 1;
	map_cache maps(resolve_config_path(config_dir, config->world.mapdata_dir));
	path_finder finder;
	const navigation_world navigation{maps, *world, finder};

	std::signal(SIGINT, on_stop_signal);
	std::signal(SIGTERM, on_stop_signal);
	return run_once(*config, *names, secret, navigation, number, *parsed);
}

} // namespace hb::bot_host

int main(int argc, char** argv)
{
	int result = 1;
	try
	{
		result = hb::bot_host::run(argc, argv);
	}
	catch (const std::exception& e)
	{
		hb::logger::error("Bot host stopped on an exception: {}", e.what());
		std::cerr << "Bot host stopped on an exception: " << e.what() << "\n";
	}
	hb::logger::shutdown();
	return result;
}
