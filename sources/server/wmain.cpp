#include "common_types.h"
#include <cstdio>
#include <cstring>
#include <thread>
#include <chrono>
#include <ctime>
#include <csignal>
#include <atomic>
#ifdef _WIN32
#include <windows.h>
#endif

#include "game.h"
#include "login_server.h"
#include "bot_admission.h"
#include "server_console.h"
#include "server_command.h"
#include "game_chat_command.h"
#include "io_service_pool.h"
#include "concurrent_msg_queue.h"
#include "log.h"
#include "server_config.h"
#include "server_log_channels.h"
#include "server_perf.h"
#include "tick_pacer.h"
#include "version.h"
#include "util/sleep_until_precise.h"
#include "db/database_set.h"
#include "db/logistics_log.h"
#include "db/player_database.h"
#include "db/player_store.h"
#include "db/war_state.h"
#include "db/world_content.h"
#include "db/world_schema.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include "entity_stream.h"
#include "player_persistence.h"
#include "unsaved_sessions.h"

using namespace hb::server::config;
using hb::log_channel;


char            G_cData50000[50000];

class hb::shared::net::ASIOSocket* G_pListenSock = nullptr;
class hb::shared::net::ASIOSocket* G_pLogSock = nullptr;
class CGame* G_pGame = nullptr;
class hb::shared::net::ASIOSocket* G_pLoginSock = nullptr;
class LoginServer* g_login = nullptr;

hb::shared::net::IOServicePool* G_pIOPool = nullptr;

hb::shared::net::ConcurrentQueue<asio::ip::tcp::socket> G_gameAcceptQueue;
hb::shared::net::ConcurrentQueue<asio::ip::tcp::socket> G_loginAcceptQueue;
hb::shared::net::ConcurrentQueue<hb::shared::net::SocketErrorEvent> G_errorQueue;

bool G_bRunning = true;


/// <summary>Set by the signal and console handlers, which run on other threads; the main loop and the startup steps stop on it (HH-0443).</summary>
/// <tags>shutdown, signals</tags>
static std::atomic<bool> s_stop_requested{false};

/// <summary>Set by main once the players are saved and the databases closed; the Windows close handler waits for it.</summary>
/// <tags>shutdown, signals</tags>
static std::atomic<bool> s_shutdown_finished{false};

static_assert(std::atomic<bool>::is_always_lock_free, "the stop flags are written from signal handlers");

/// <summary>When the first close, logoff or shutdown event of Windows came, in steady_clock ticks; 0 before any. The other stops have no time limit (HH-0505).</summary>
/// <tags>shutdown, deadline</tags>
static std::atomic<std::chrono::steady_clock::rep> s_close_event{0};

/// <summary>When the saves must end once such an event came: the rest of close_wait_ms is for closing.</summary>
/// <tags>shutdown, deadline</tags>
static std::optional<std::chrono::steady_clock::time_point> close_deadline()
{
	constexpr std::chrono::milliseconds close_save_time{3000};
	const std::chrono::steady_clock::rep event = s_close_event.load();
	if (event == 0)
	{
		return std::nullopt;
	}
	return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(event)) + close_save_time;
}

namespace hb::server::lifecycle
{
	/// <summary>Sets s_shutdown_finished when main returns or unwinds; declared first in main so it is destroyed last. An exception nobody catches ends the process without running it.</summary>
	struct finished_guard
	{
		~finished_guard() { s_shutdown_finished = true; }
	};
}

/// <summary>Asks the server to stop; a second request (a second Ctrl-C) changes nothing.</summary>
/// <tags>shutdown, signals</tags>
static void request_stop()
{
	s_stop_requested = true;
}

static void signal_handler(int sig)
{
	request_stop();
}

#ifdef _WIN32
/// <summary>Starts the clock of close_deadline, the first time; set before the stop is asked for.</summary>
static void note_close_event()
{
	std::chrono::steady_clock::rep none = 0;
	s_close_event.compare_exchange_strong(none, std::chrono::steady_clock::now().time_since_epoch().count());
}

/// <summary>Longest the close, logoff and shutdown events wait for the main thread: Windows ends the process about 5 s after them.</summary>
static constexpr int close_wait_ms = 4500;

/// <summary>Ctrl-C and Ctrl-Break ask for a stop. Closing the window, logging off and shutting down ask for it too, and hold the handler until main has saved the players and closed the databases, because Windows ends the process when the handler returns.</summary>
/// <tags>shutdown, console</tags>
static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type)
{
	switch (ctrl_type)
	{
	case CTRL_C_EVENT:
	case CTRL_BREAK_EVENT:
		request_stop();
		return TRUE;
	case CTRL_CLOSE_EVENT:
	case CTRL_LOGOFF_EVENT:
	case CTRL_SHUTDOWN_EVENT:
		note_close_event();
		request_stop();
		for (int waited = 0; waited < close_wait_ms && !s_shutdown_finished.load(); waited += 20)
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		return TRUE;
	}
	return FALSE;
}
#endif


void DrainAcceptQueues()
{
	if (G_pGame == nullptr) return;

	asio::ip::tcp::socket peer(G_pIOPool->get_context());
	while (G_gameAcceptQueue.pop(peer)) {
		hb::server::login::accept_from_async(*G_pGame, std::move(peer));
	}

	asio::ip::tcp::socket loginPeer(G_pIOPool->get_context());
	while (G_loginAcceptQueue.pop(loginPeer)) {
		hb::server::login::accept_login_from_async(*G_pGame, std::move(loginPeer));
	}

	// The bot port's peers join the login and game connections once their handshake passes (HH-0651)
	hb::server::bot_admission::poll(*G_pGame);
}

void DrainErrorQueue()
{
	if (G_pGame == nullptr) return;

	hb::shared::net::SocketErrorEvent evt;
	while (G_errorQueue.pop(evt)) {
		if (evt.socket_index > 0 && evt.socket_index < MaxClients) {
			// An event from an earlier connection whose slot a new client now holds is stale: drop it
			const CClient* client = G_pGame->m_client_list[evt.socket_index];
			if (client != nullptr && evt.connection_id != 0 && evt.connection_id == client->m_connection_id) {
				hb::logger::log("Client {}: disconnected, async error={} ({}) char={}", evt.socket_index, evt.error_code, G_pGame->m_client_list[evt.socket_index]->m_ip_address, G_pGame->m_client_list[evt.socket_index]->m_char_name);
				hb::server::forced_logout::begin(*G_pGame, evt.socket_index, hb::server::forced_logout::cause_of(*client, evt.error_code));
			}
		}
		else if (evt.socket_index < 0) {
			int loginH = -(evt.socket_index + 1);
			if (loginH >= 0 && loginH < MaxClientLoginSock) {
				hb::server::login::delete_login_client(*G_pGame, loginH);
			}
		}
	}
}

void PollLoginClients()
{
	if (G_pGame == nullptr) return;

	for (int i = 0; i < MaxClientLoginSock; i++) {
		if (G_pGame->_lclients[i] != nullptr && G_pGame->_lclients[i]->sock != nullptr) {
			hb::server::login::on_login_client_socket_event(*G_pGame, i);
		}
	}
}

/// <summary>Drains the accept and error queues and polls the login clients; the entity manager calls it during NPC processing.</summary>
/// <tags>network, sockets, login</tags>
void PollAllSockets()
{
	DrainAcceptQueues();
	DrainErrorQueue();
	PollLoginClients();
}


/// <summary>Handles --write-config-template &lt;path&gt;: writes the template and returns the exit code, or nullopt when the flag is absent.</summary>
static std::optional<int> handle_write_config_template(int argc, char** argv)
{
	// `--write-config-template <path>`: write the commented server.json template and exit before the banner,
	// logger, databases or sockets start (HH-0156; sources/build_tools/check_server_template.py uses it).
	for (int i = 1; i < argc; ++i)
	{
		if (std::strcmp(argv[i], "--write-config-template") != 0)
			continue;
		if (i + 1 >= argc)
		{
			std::fprintf(stderr, "--write-config-template needs a path\n");
			return 1;
		}
		std::string error;
		if (!hb::server::config::write_config_template(argv[i + 1], error))
		{
			std::fprintf(stderr, "cannot write the template to %s: %s\n", argv[i + 1], error.c_str());
			return 1;
		}
		return 0;
	}
	return std::nullopt;
}

/// <summary>Reads --discard-bad-blocks and --accept-unsaved &lt;account&gt;:&lt;time&gt; (HH-0505); false, with a message, for an option without its value.</summary>
/// <tags>startup, failed save, block file</tags>
static bool read_unsaved_options(int argc, char** argv, hb::server::unsaved::start_options& options)
{
	const std::vector<std::string> arguments(argv + 1, argv + argc);
	for (std::size_t i = 0; i < arguments.size(); ++i)
	{
		if (arguments[i] == "--discard-bad-blocks")
		{
			options.discard_bad = true;
		}
		else if (arguments[i] == "--accept-unsaved")
		{
			if (++i >= arguments.size())
			{
				std::fprintf(stderr, "--accept-unsaved needs <account>:<time> as the log prints it\n");
				return false;
			}
			options.accept.push_back(arguments[i]);
		}
	}
	return true;
}

/// <summary>Opens the block file beside the player database; false when the start is refused.</summary>
static bool open_unsaved_sessions(const hb::server::unsaved::start_options& options)
{
	const std::filesystem::path folder = std::filesystem::path(hb::server::db::player_database_file()).parent_path();
	return G_pGame->m_unsaved_sessions->open(folder / "accounts.unsaved", options, static_cast<std::size_t>(count_account_stats().accounts));
}

/// <summary>Installs the SIGINT and SIGTERM handlers (SIGHUP too off Windows) and, on Windows, the console control handler.</summary>
static void install_signal_handlers()
{
	std::signal(SIGINT, signal_handler);
	std::signal(SIGTERM, signal_handler);
#ifndef _WIN32
	// nohup leaves SIGHUP ignored: query it and keep that; a dying stdout reader must not kill the save with SIGPIPE
	struct sigaction hup_current {};
	if (sigaction(SIGHUP, nullptr, &hup_current) != 0 || hup_current.sa_handler != SIG_IGN)
		std::signal(SIGHUP, signal_handler);
	std::signal(SIGPIPE, SIG_IGN);
#endif
#ifdef _WIN32
	SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#endif
}

/// <summary>Prints the banner, the version and build lines and the start time.</summary>
static void print_banner()
{
	auto now = std::chrono::system_clock::now();
	std::time_t t = std::chrono::system_clock::to_time_t(now);
	std::tm tm_buf;
#ifdef _WIN32
	localtime_s(&tm_buf, &t);
#else
	localtime_r(&t, &tm_buf);
#endif

	{
		const char* banner[] = {
			"  _  _ ___ _    ___ ___ ___   _ _____ _  _",
			" | || | __| |  | _ ) _ \\ __| /_\\_   _| || |",
			" | __ | _|| |__| _ \\   / _| / _ \\| | | __ |",
			" |_||_|___|____|___/_|_\\___/_/ \\_\\_| |_||_|",
		};
		const char* subtitle = "The Heldenian Project";
		constexpr int console_width = 80;

		int max_width = 0;
		for (const auto& line : banner)
		{
			int len = static_cast<int>(strlen(line));
			if (len > max_width) max_width = len;
		}

		int left_pad = (console_width - max_width) / 2;
		if (left_pad < 0) left_pad = 0;

		printf("\n\033[1;36m");
		for (const auto& line : banner)
			printf("%*s%s\n", left_pad, "", line);

		int subtitle_len = static_cast<int>(strlen(subtitle));
		int subtitle_pad = left_pad + max_width - subtitle_len;
		printf("\033[1;37m%*s%s\033[0m\n", subtitle_pad, "", subtitle);

		namespace version = hb::shared::version;
		const std::string server_version(version::version_string(version::component::server));
		const std::string build_id(version::build_id());
		const std::string commit(version::commit_sha().substr(0, 8));
		const std::string sql_release(version::release_version(version::component::sql));
		printf("\033[0;90m  Version: %s\n", server_version.c_str());
		printf("  Build:   %s (%s, %s)\n", build_id.c_str(), version::source_clean() ? "clean" : "dirty", commit.c_str());
		printf("  SQL:     %s\n", sql_release.c_str());
		printf("  Started: %d/%d/%d %02d:%02d\033[0m\n\n",
			tm_buf.tm_mon + 1, tm_buf.tm_mday, tm_buf.tm_year + 1900,
			tm_buf.tm_hour, tm_buf.tm_min);
	}
}

/// <summary>Starts the console and the logger and logs the version.</summary>
static void start_logging()
{
	GetServerConsole().init();

	hb::logger::initialize("gamelogs/");
	hb::logger::log("Server {} (sql {}, {} tree, commit {})",
		hb::shared::version::version_string(hb::shared::version::component::server),
		hb::shared::version::release_version(hb::shared::version::component::sql),
		hb::shared::version::source_clean() ? "clean" : "dirty", hb::shared::version::commit_sha().substr(0, 8));
}

/// <summary>Opens the four databases and hands their connections to the content, war state, logistics and player stores; false (logged, logger shut down) when they do not open.</summary>
static bool open_databases(hb::server::db::database_set& schemata_databases, const hb::server::config::loaded_server_config& boot_config)
{
	// The four Schemata SQLite databases (HH-0143); world is created and seeded from its model and migrations
	// (HH-0144) and holds all game content, so a failed open refuses the start.
	hb::server::db::database_paths database_files;
	database_files.files = boot_config.values.paths.databases;
	if (!schemata_databases.open(database_files, hb::server::db::schema_hook()))
	{
		hb::logger::error("Cannot start server: the databases did not open (see the error above)");
		hb::logger::shutdown();
		return false;
	}
	// the content loaders read world.db, the war state lives in gamedata.db and the chat and audit logs in
	// logistics.db, through these connections; all are taken back before every schemata_databases.close()
	hb::server::db::set_world_content(schemata_databases.connection(hb::server::db::schema_kind::world),
		database_files.path(hb::server::db::schema_kind::world));
	hb::server::db::set_gamedata_connection(schemata_databases.connection(hb::server::db::schema_kind::gamedata),
		database_files.path(hb::server::db::schema_kind::gamedata));
	hb::server::db::set_logistics_connection(schemata_databases.connection(hb::server::db::schema_kind::logistics),
		database_files.path(hb::server::db::schema_kind::logistics));
	// accounts, characters and the operator tables (HH-0146)
	hb::server::db::set_player_connection(schemata_databases.connection(hb::server::db::schema_kind::player),
		database_files.path(hb::server::db::schema_kind::player));
	return true;
}

/// <summary>Takes the world, gamedata, player and logistics connections back and closes the databases.</summary>
static void close_databases(hb::server::db::database_set& schemata_databases)
{
	hb::server::db::set_world_content(nullptr, {});
	hb::server::db::set_gamedata_connection(nullptr, {});
	hb::server::db::set_player_connection(nullptr, {});
	hb::server::db::close_logistics();
	schemata_databases.close();
}

/// <summary>Creates the IO pool and the game, adopts the config and initializes it; false (everything released) when init fails.</summary>
static bool create_game(hb::server::db::database_set& schemata_databases, hb::server::config::loaded_server_config& boot_config)
{
	G_pIOPool = new hb::shared::net::IOServicePool(4);

	G_pGame = new CGame();
	hb::server::config::adopt_server_config(*G_pGame, std::move(boot_config));
	if (!G_pGame->init()) {
		hb::logger::error("Server initialization failed");
		close_databases(schemata_databases);
		hb::logger::shutdown();
		delete G_pGame;
		delete G_pIOPool;
		return false;
	}
	return true;
}

/// <summary>Initializes the command managers, opens the game and login listeners (and the bot port when bots.enabled) and starts the IO pool.</summary>
static void start_listening()
{
	ServerCommandManager::get().initialize(G_pGame);
	GameChatCommandManager::get().initialize(G_pGame);

	G_pListenSock = new hb::shared::net::ASIOSocket(G_pIOPool->get_context(), ServerSocketBlockLimit);
	G_pListenSock->listen(G_pGame->m_game_listen_ip, G_pGame->m_game_listen_port);

	G_pLoginSock = new hb::shared::net::ASIOSocket(G_pIOPool->get_context(), ServerSocketBlockLimit);
	G_pLoginSock->listen(G_pGame->m_login_listen_ip, G_pGame->m_login_listen_port);

	G_pListenSock->start_async_accept([](asio::ip::tcp::socket peer) {
		G_gameAcceptQueue.push(std::move(peer));
	});
	G_pLoginSock->start_async_accept([](asio::ip::tcp::socket peer) {
		G_loginAcceptQueue.push(std::move(peer));
	});

	const auto& bots = G_pGame->m_loaded_server_config.values.bots;
	hb::server::bot_admission::start(bots.enabled, bots.port);

	G_pIOPool->start();
}

/// <summary>Runs the main loop (timer, game process, sockets, console, entity batches) until the server is told to stop.</summary>
static void run_game_loop()
{
	constexpr std::chrono::milliseconds tick_interval(300 / GameTickMultiplier);
	constexpr std::chrono::milliseconds max_poll_wait(5);
	const auto& config = G_pGame->m_loaded_server_config.values;

	using perf_clock = hb::server::perf::tick_perf::clock;
	hb::server::perf::tick_perf& perf = hb::server::perf::server_tick_perf();
	perf.configure(config.perf.window_ticks, tick_interval);

	hb::server::loop::tick_pacer pacer;
	pacer.start(perf_clock::now(), tick_interval);

	while (G_bRunning && !s_stop_requested.load()) {
		const perf_clock::time_point pass_start = perf_clock::now();

		if (pacer.take_tick(pass_start, config.tick.max_catch_up_ticks)) {
			perf.tick_started(pass_start);
			G_pGame->on_timer(0);
			G_pGame->game_process();
			perf.add_tick(perf_clock::now() - pass_start);
		}

		DrainAcceptQueues();
		DrainErrorQueue();
		PollLoginClients();
		hb::server::db::maintain_logistics();

		char cmd[256];
		if (GetServerConsole().poll_input(cmd, sizeof(cmd))) {
			ServerCommandManager::get().process_command(cmd);
		}

		// Last in the pass: every entity update the pass made (game_process, console commands) leaves in one
		// EntityUpdates message per client (HH-0207)
		hb::server::entity_stream::flush_entity_batches(*G_pGame);

		// After everything that may end a session in this pass: one batch of blocks for all of them (HH-0505)
		G_pGame->m_unsaved_sessions->tick(hb::server::db::open_player_database(), std::chrono::steady_clock::now());

		const perf_clock::time_point pass_end = perf_clock::now();
		perf.add_pass(pass_end - pass_start);
		perf.report_if_due(pass_end, config.perf.report_seconds);

		// No sleep while the next tick is already due (a tick ran long): it runs on the next pass (HH-0721). Otherwise wait for the
		// tick, at most max_poll_wait so the sockets and the console are served in between (HH-0742)
		if (!pacer.tick_due(pass_end))
		{
			const perf_clock::time_point poll_due = pass_end + max_poll_wait;
			hb::shared::platform::sleep_until_precise(pacer.next_due() < poll_due ? pacer.next_due() : poll_due);
		}
	}
}

/// <summary>Saves every player, stops the IO pool, releases the sockets and the game, and closes the databases.</summary>
static void shut_down_game(hb::server::db::database_set& schemata_databases)
{
	hb::logger::log("Saving all player data before shutdown...");
	hb::server::player_persistence::save_all_at_stop(*G_pGame, close_deadline);

	G_pIOPool->stop();

	hb::server::bot_admission::stop();

	delete G_pListenSock;
	G_pListenSock = nullptr;

	delete G_pLogSock;
	G_pLogSock = nullptr;

	delete G_pLoginSock;
	G_pLoginSock = nullptr;

	G_pGame->quit();
	delete G_pGame;
	G_pGame = nullptr;

	delete g_login;
	g_login = nullptr;

	delete G_pIOPool;
	G_pIOPool = nullptr;

	close_databases(schemata_databases);
}

int main(int argc, char** argv)
{
	if (const std::optional<int> exit_code = handle_write_config_template(argc, argv))
		return *exit_code;

	hb::server::unsaved::start_options unsaved_options;
	if (!read_unsaved_options(argc, argv, unsaved_options))
		return 1;

	const hb::server::lifecycle::finished_guard finished_guard;

	install_signal_handlers();

	print_banner();

	start_logging();

	// server.json + server.local.json (HH-0145): a refused file stops the server before anything opens
	std::optional<hb::server::config::loaded_server_config> boot_config = hb::server::config::load_server_config_at_boot();
	if (!boot_config)
	{
		hb::logger::shutdown();
		return hb::server::config::config_refused_exit_code;
	}

	hb::server::db::database_set schemata_databases;
	if (!open_databases(schemata_databases, *boot_config))
		return 1;

	// A stop that arrived while the databases were opening: nothing to save yet, close and leave
	if (s_stop_requested.load())
	{
		hb::logger::log("Stop requested during startup; closing the databases");
		close_databases(schemata_databases);
		hb::logger::shutdown();
		return 0;
	}

	if (!create_game(schemata_databases, *boot_config))
		return 1;

	const bool admitted = open_unsaved_sessions(unsaved_options);

	// A stop during init skips the listeners and the loop; shut_down_game still saves and closes
	if (admitted && !s_stop_requested.load())
	{
		start_listening();
		run_game_loop();
	}

	shut_down_game(schemata_databases);

	hb::logger::shutdown();

	return admitted ? 0 : 1;
}
