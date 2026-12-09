// main.cpp: the bot host (HH-0649): simulated players for the server, run on the server's machine (d-147, d-150).
//
//   BotHost [--config-dir <dir>] [--wave] [--duration-minutes <n>] [--min <n>] [--max <n>] [--period-minutes <n>]
//   BotHost [--config-dir <dir>] --once [--walk-test [--door <map>]] [--bot <number>]
//     --config-dir  the folder holding bots.json, bot-names.json, bot-chat.json, the logs and reports (default: bots, beside the
//                   server when run from game/server); bots.json, bot-names.json and bot-chat.json are generated there on first run
//     --wave        the population (the default without --once, HH-0654): bots log in and leave on the sine wave of bots.json's
//                   population section until stopped (Ctrl+C: they leave through buildings; twice: where they stand)
//     --duration-minutes  with the wave: drain and exit after this long
//     --min, --max, --period-minutes  with the wave: override population.min, .max and .period_minutes for this run
//     --once        logs one bot in, stands 30 s in the game, logs it out and exits (a test of the login path)
//     --walk-test   with --once: instead of standing, goes through a door of its map, walks 25 steps on the other side and
//                   logs out (HH-0653); --door names the destination map, else the nearest usable door is taken
//     --bot         the account number --once uses (default: accounts.start in bots.json)
//   BotHost [--config-dir <dir>] --brain-check
//     --brain-check checks the brain against the real game data (world.db, formulas), no server; exit 0 when every check passed
//   Debug builds only: --inject-fault <number> with the wave: that bot throws from its update now and then (HH-0663 isolation test)

#include "bot_brain_check.h"
#include "bot_chat.h"
#include "bot_config.h"
#include "bot_clock.h"
#include "bot_credentials.h"
#include "bot_exploit.h"
#include "bot_exploit_probes_balance.h"
#include "bot_game_data.h"
#include "bot_knowledge.h"
#include "bot_log_channels.h"
#include "bot_map.h"
#include "bot_names.h"
#include "bot_net.h"
#include "bot_population.h"
#include "bot_reports.h"
#include "bot_session.h"
#include "bot_spots.h"
#include "bot_thought_server.h"
#include "bot_thoughts.h"
#include "bot_walk_test.h"
#include "log.h"
#include "util/sleep_until_precise.h"
#include "version.h"
#include <algorithm>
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

constexpr bot_time once_stay_ms = 30000;
constexpr bot_time walk_test_limit_ms = 15 * 60 * 1000;   // the walk test logs out after this whatever happened
constexpr int walk_test_steps = 25;
constexpr auto tick = std::chrono::milliseconds(20);

/// <summary>Paces the host's loop on a deadline (HH-0721): each wait ends one tick after the last deadline, so the time an update takes
/// is not added to the tick. A loop more than max_catch_up_ticks late restarts the deadline from now instead of rushing to catch up.</summary>
/// <tags>bot host, tick, pacing</tags>
class tick_pacer
{
public:
	explicit tick_pacer(int max_catch_up_ticks) : m_max_late(tick * max_catch_up_ticks) {}

	void wait()
	{
		const auto now = std::chrono::steady_clock::now();
		m_deadline += tick;
		if (now - m_deadline > m_max_late) m_deadline = now;
		hb::shared::platform::sleep_until_precise(m_deadline);
	}

private:
	std::chrono::steady_clock::duration m_max_late;
	std::chrono::steady_clock::time_point m_deadline = std::chrono::steady_clock::now();
};

/// <summary>The command line.</summary>
struct options
{
	std::filesystem::path config_dir = "bots";
	bool once = false;
	bool wave = false;
	bool walk_test = false;
	bool brain_check = false;
	std::optional<int> inject_fault;   // Debug builds only
	std::optional<std::string> door_to;
	std::optional<int> bot_number;
	std::optional<int> duration_minutes;
	std::optional<int> population_min;
	std::optional<int> population_max;
	std::optional<int> period_minutes;
};

static volatile std::sig_atomic_t s_stop_requests = 0;

static void on_stop_signal(int signal_number)
{
	s_stop_requests = s_stop_requests + 1;
	std::signal(signal_number, on_stop_signal);   // some platforms reset the handler after one signal
}

static void print_usage()
{
	std::cout << "Usage: BotHost [--config-dir <dir>] [--wave] [--duration-minutes <n>] [--min <n>] [--max <n>] [--period-minutes <n>]\n"
		"       BotHost [--config-dir <dir>] --once [--walk-test [--door <map>]] [--bot <number>]\n"
		"  --config-dir        folder for bots.json, bot-names.json, logs and reports (default: bots)\n"
		"  --wave              run the population on bots.json's wave (the default without --once)\n"
		"  --duration-minutes  with the wave: let the bots leave and exit after this many minutes\n"
		"  --min, --max        with the wave: override population.min and population.max for this run\n"
		"  --period-minutes    with the wave: override population.period_minutes for this run\n"
		"  --once              log one bot in, stand 30 s, log it out and exit\n"
		"  --walk-test         with --once: go through a door, walk 25 steps beyond it, log out\n"
		"  --door              the walk test's destination map (default: the nearest usable door)\n"
		"  --bot               account number for --once (default: accounts.start)\n"
		"       BotHost [--config-dir <dir>] --brain-check\n"
		"  --brain-check       check the brain against world.db and the formulas (no server) and exit\n"
#ifndef NDEBUG
		"  --inject-fault <n>  with the wave (Debug builds only): bot n throws from its update now and then\n"
#endif
		;
}

/// <summary>A whole number of at least minimum; nullopt when the text is not one.</summary>
static std::optional<int> parse_number(std::string_view text, int minimum)
{
	int number = 0;
	const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), number);
	if (ec != std::errc{} || end != text.data() + text.size() || number < minimum) return std::nullopt;
	return number;
}

/// <summary>Parses the command line; nullopt (usage printed) when it is not understood.</summary>
static std::optional<options> parse_options(int argc, char** argv)
{
	options parsed;
	const auto number_option = [&](int& i, int minimum, std::optional<int>& out)
	{
		if (i + 1 >= argc) return false;
		out = parse_number(argv[++i], minimum);
		return out.has_value();
	};
	for (int i = 1; i < argc; ++i)
	{
		const std::string_view arg = argv[i];
		bool understood = true;
		if (arg == "--once")
		{
			parsed.once = true;
		}
		else if (arg == "--wave")
		{
			parsed.wave = true;
		}
		else if (arg == "--walk-test")
		{
			parsed.walk_test = true;
		}
		else if (arg == "--brain-check")
		{
			parsed.brain_check = true;
		}
#ifndef NDEBUG
		else if (arg == "--inject-fault")
		{
			understood = number_option(i, 0, parsed.inject_fault);
		}
#endif
		else if (arg == "--door" && i + 1 < argc)
		{
			parsed.door_to = argv[++i];
		}
		else if (arg == "--config-dir" && i + 1 < argc)
		{
			parsed.config_dir = argv[++i];
		}
		else if (arg == "--bot")
		{
			understood = number_option(i, 0, parsed.bot_number);
		}
		else if (arg == "--duration-minutes")
		{
			understood = number_option(i, 1, parsed.duration_minutes);
		}
		else if (arg == "--min")
		{
			understood = number_option(i, 0, parsed.population_min);
		}
		else if (arg == "--max")
		{
			understood = number_option(i, 1, parsed.population_max);
		}
		else if (arg == "--period-minutes")
		{
			understood = number_option(i, 1, parsed.period_minutes);
		}
		else
		{
			understood = false;
		}
		if (!understood)
		{
			print_usage();
			return std::nullopt;
		}
	}
	if ((parsed.once && parsed.wave) || (parsed.brain_check && (parsed.once || parsed.wave)) || (parsed.inject_fault && parsed.once))
	{
		print_usage();
		return std::nullopt;
	}
	return parsed;
}

/// <summary>Logs one bot in, keeps it in the game for once_stay_ms (or runs the walk test), logs it out cleanly. 0 when all of that worked.</summary>
/// <tags>bot host, test, login, logout, walk test</tags>
static int run_once(const bot_config& config, const std::vector<std::string>& names, const chat_book& chat, std::shared_ptr<const bot_secret> secret,
	const navigation_world& world, const game_data& data, const std::filesystem::path& knowledge_dir, int number, const options& parsed)
{
	net_service net;
	const session_context context{config, names, std::move(secret), net, world, data, knowledge_dir, chat};
	// No brain runs here; a character it creates still spends its stats by the bot's build (read only, never saved)
	bot_knowledge knowledge(bot_account_name(config.accounts, number), number, config.brain);
	knowledge.load(knowledge_dir);
	bot_session session(context, number, knowledge.build());
	std::optional<walk_test> test;
	if (parsed.walk_test) test.emplace(session, world, parsed.door_to, walk_test_steps);
	const bot_time stay_ms = parsed.walk_test ? walk_test_limit_ms : once_stay_ms;
	session.start();

	bool reached_game = false;
	bot_time in_game_since = 0;
	tick_pacer next_tick(config.population.max_catch_up_ticks);
	while (!session.finished())
	{
		session.update();
		if (session.current_state() == bot_session::state::in_game && !reached_game)
		{
			reached_game = true;
			in_game_since = now_ms();
		}
		if (test) test->update();
		if (s_stop_requests > 0 || (reached_game && now_ms() - in_game_since >= stay_ms))
		{
			session.request_logout();
		}
		reports().flush_if_due(unix_ms_now());
		next_tick.wait();
	}

	net.shutdown();   // lets the closing game connection flush and send its FIN
	const bool clean = reached_game && session.current_state() == bot_session::state::done && (!test || test->passed());
	hb::logger::log("--once{} finished: {}", parsed.walk_test ? " --walk-test" : "", clean ? "passed, logged out cleanly" : "failed");
	return clean ? 0 : 1;
}

/// <summary>Runs the population until the duration is up or a stop signal came, then lets every bot leave: through a building until
/// drain_minutes have passed (or a second signal), then where it stands. 0 when it ended without a forced logout. The shared pools
/// (HH-0699) load here and are saved once more after the drain.</summary>
/// <tags>bot host, population, wave</tags>
static int run_wave(const bot_config& config, const std::vector<std::string>& names, const chat_book& chat, std::shared_ptr<const bot_secret> secret,
	const navigation_world& world, const game_data& data, const std::filesystem::path& knowledge_dir, const std::filesystem::path& log_dir,
	const std::filesystem::path& shared_dir, const options& parsed)
{
	net_service net;
	const session_context context{config, names, std::move(secret), net, world, data, knowledge_dir, chat};
	bot_population population(context, log_dir, shared_dir);
	// The thought stream's endpoint (HH-0698): 127.0.0.1 only; a port it cannot have is a warning, the run goes on
	thought_server thought_endpoint(thoughts(), log_dir);
	if (config.thoughts.enabled) thought_endpoint.start();
#ifndef NDEBUG
	if (parsed.inject_fault)
	{
		hb::logger::warn("Debug test: bot {} will throw from its update 20 s into each session and every 70 s after (--inject-fault)",
			*parsed.inject_fault);
		population.inject_faults(*parsed.inject_fault);
	}
#endif
	const std::optional<int> duration_minutes = parsed.duration_minutes;
	const bot_time started = now_ms();
	const bot_time drain_ms = static_cast<bot_time>(std::clamp(config.population.drain_minutes, 1, 24 * 60)) * 60000;

	tick_pacer next_tick(config.population.max_catch_up_ticks);
	while (!population.draining() || !population.empty())
	{
		population.update();
		const bot_time now = now_ms();
		if (!population.draining())
		{
			if (s_stop_requests > 0) population.drain("stop signal");
			else if (duration_minutes && now - started >= static_cast<bot_time>(*duration_minutes) * 60000) population.drain("duration over");
		}
		// A second signal forces at once; so does the end of the drain time (force_logout is idempotent)
		if (population.draining() && (s_stop_requests > 1 || now - population.drain_started_ms() >= drain_ms)) population.force_logout();
		reports().flush_if_due(unix_ms_now());
		next_tick.wait();
	}

	net.shutdown();   // lets the closing game connections flush and send their FIN
	population.finish_shared();
	population.log_summary();
	hb::logger::log("--wave finished{}", population.forced() ? " (bots were logged out where they stood)" : "");
	return population.forced() ? 1 : 0;
}

/// <summary>Applies the command line's population overrides; false (logged) when the result is not a usable wave.</summary>
static bool apply_population_overrides(bot_config& config, const options& parsed)
{
	population_settings& wave = config.population;
	if (parsed.population_min) wave.min = *parsed.population_min;
	if (parsed.population_max) wave.max = *parsed.population_max;
	if (parsed.period_minutes) wave.period_minutes = *parsed.period_minutes;
	if (wave.min < 0 || wave.max < 1 || wave.min > wave.max || wave.period_minutes <= 0.0)
	{
		hb::logger::error("Population min {}, max {}, period {} min is not a wave (0 <= min <= max, max >= 1, period > 0)", wave.min,
			wave.max, wave.period_minutes);
		return false;
	}
	if (wave.max > config.accounts.pool_size)
	{
		hb::logger::warn("Population max {} is above accounts.pool_size {}; only {} bots will run", wave.max, config.accounts.pool_size,
			config.accounts.pool_size);
	}
	return true;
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
	auto config = load_or_create_config(config_dir);
	if (!config) return 1;
	thoughts().configure(config->thoughts);
	const auto names = load_or_create_names(config_dir);
	if (!names) return 1;
	const auto chat = load_or_create_chat_book(config_dir);
	if (!chat) return 1;

	if (parsed->brain_check) return run_brain_check(*config, config_dir);   // no server, no secret

	const std::filesystem::path reports_dir = resolve_config_path(config_dir, config->reports.dir);
	std::filesystem::create_directories(reports_dir, ec);
	// The report book (HH-0735): the files already there load, and every way out of run() writes the last changes
	reports().configure(config->reports, reports_dir);
	const report_flush_guard flush_reports;
	// The probe journal and summary (HH-0757) sit beside the reports, and only when the exploit layer is on
	if (config->exploit.enabled)
	{
		journal().configure(reports_dir, static_cast<std::uintmax_t>(config->exploit.journal_max_mb) * 1024 * 1024, config->exploit.journal_keep,
			unix_ms_now());
		balance_scans().configure(resolve_config_path(config_dir, config->world.world_db), config->exploit, now_ms());   // P1b (HH-0776)
	}

	const int number = parsed->bot_number.value_or(config->accounts.start);
	if (parsed->once && number >= 1000000)
	{
		hb::logger::error("Bot number {} does not fit six digits", number);
		return 2;
	}
	if (!parsed->once && !apply_population_overrides(*config, *parsed)) return 2;

	const auto secret = load_bot_secret(resolve_config_path(config_dir, config->server.secret_path));
	if (!secret) return 1;

	// The server's world files, read-only; the tile maps load as bots first need them
	const auto data = game_data::load(resolve_config_path(config_dir, config->world.world_db),
		resolve_config_path(config_dir, config->world.formulas_dir));
	if (!data) return 1;
	for (const std::string& kind : unknown_npc_kinds(*data, config->travel.map_refused_kinds))
	{
		hb::logger::warn("travel.map_refused_kinds: \"{}\" is no npc's unique name (npc_configs); it refuses nothing", kind);
	}
	map_cache maps(resolve_config_path(config_dir, config->world.mapdata_dir));
	path_finder finder;
	// The spot catalogue is built here, before any session, so no bot's first hunt waits for it (HH-0669)
	spot_catalogue spots(*data, maps, config->travel);
	const auto catalogue_start = std::chrono::steady_clock::now();
	const std::size_t spot_count = spots.spots().size();
	hb::logger::log("Spot catalogue: {} spots in {} ms", spot_count,
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - catalogue_start).count());
	const navigation_world navigation{maps, data->world(), finder, spots};
	const std::filesystem::path knowledge_dir = resolve_config_path(config_dir, config->brain.knowledge_dir);

	std::signal(SIGINT, on_stop_signal);
	std::signal(SIGTERM, on_stop_signal);
	if (!parsed->once)
	{
		return run_wave(*config, *names, *chat, secret, navigation, *data, knowledge_dir, config_dir / "logs",
			resolve_config_path(config_dir, config->shared.dir), *parsed);
	}
	return run_once(*config, *names, *chat, secret, navigation, *data, knowledge_dir, number, *parsed);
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
