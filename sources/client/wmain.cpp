#include "native_types.h"
#include "game.h"
#include "application.h"
#include "renderer_factory.h"
#include "resource.h"
#include "auto_updater.h"
#include "asset_library.h"
#include "localization.h"
#include "log.h"
#include "version.h"
#include <memory>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <string>
#include <string_view>
#include "benchmark.h"
#include "server_address_flags.h"

// --------------------------------------------------------------
// Platform-independent core
/// <summary>Runs the client from startup to shutdown; cmd_line holds every argument after the program name, space-separated (WinMain's lpCmdLine form).</summary>
int GameMain(hb::shared::types::NativeInstance native_instance, int icon_resource_id, [[maybe_unused]] std::string_view cmd_line)
{
#ifdef _DEBUG
	DebugConsole::allocate();
#endif

#ifndef _DEBUG
	// Check for updates before any SFML initialization
	auto update_status = hb::updater::check_for_updates();
	if (update_status == hb::updater::update_result::restart_required)
		hb::updater::relaunch(); // Re-exec; next launch swaps .update → exe
#endif

	using namespace hb::shared::render;
    srand(static_cast<unsigned>(time(0)));

	hb::logger::initialize("logs");
	hb::logger::log("client {}", hb::shared::version::version_string(hb::shared::version::component::client));

	try
	{
		hb::client::asset_library::get().open("data");
	}
	catch (const std::exception& error)
	{
		hb::logger::error("asset archives not opened: {}", error.what());
		const auto text = hb::client::tr("ui.loading.error.asset_archives", {{"detail", error.what()}});
		Window::show_error(hb::client::tr("ui.loading.error.title").c_str(), text.c_str());
		return 1;
	}

	auto game = application::create<CGame>(native_instance, icon_resource_id);

	IWindow* window = nullptr;
	try
	{
		window = Window::create();
	}
	catch (const std::exception& error)
	{
		hb::logger::error("window allocation failed: {}", error.what());
	}
	if (!window)
	{
		Window::show_error(hb::client::tr("ui.loading.error.title").c_str(),
			hb::client::tr("ui.loading.error.window_allocate").c_str());
		return 1;
	}
    game->attach_window(window);

    // Initialize configuration and stage window parameters before realizing the window.
    if (!game->initialize())
    {
        Window::destroy();
        game->attach_window(nullptr);
        return 1;
    }

#ifdef DEF_CLAUDE_TESTING
    // Parsed after initialize() so a bad value reaches the log; the bridge starts inside run()
    game->m_agent_bridge_config = hb::client::parse_agent_bridge_flags(cmd_line);

    // HH-0169: scratch-server address; initialize() set the built-in defaults, a flag overrides one field
    const auto address = hb::client::parse_server_address_flags(cmd_line);
    if (address.login_host) game->m_log_server_addr = *address.login_host;
    if (address.login_port) game->m_log_server_port = *address.login_port;
    if (address.game_port) game->m_game_server_port = *address.game_port;
    if (address.login_host || address.login_port || address.game_port)
    {
        hb::logger::log("server address override: {}:{} (login), game port {}",
            game->m_log_server_addr, game->m_log_server_port, game->m_game_server_port);
    }
#endif

    return game->run();
}

// --------------------------------------------------------------
// Platform-specific entry points

/// <summary>Joins argv[1..argc) with single spaces, the form WinMain's lpCmdLine already has.</summary>
/// <remarks>Argument boundaries are lost here, so a later flag must not take a value that contains spaces.</remarks>
static std::string join_arguments(int argc, char* argv[])
{
	std::string joined;
	for (int i = 1; i < argc; ++i)
	{
		if (i > 1)
		{
			joined += ' ';
		}
		joined += argv[i];
	}
	return joined;
}

#ifdef _WIN32
#include "platform_headers.h" // included here for WinMain types; unconditional include is in native_types.h

// GPU Selection - Force discrete GPU on hybrid systems
extern "C"
{
    __declspec(dllexport) DWORD NvOptimusEnablement = 0x00000001;
    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

static void InitDpiAwareness()
{
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        SetProcessDPIAware();
    }
}

int APIENTRY WinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPSTR lpCmdLine, _In_ int nCmdShow)
{
    return GameMain(hInstance, IDI_ICON1, lpCmdLine ? lpCmdLine : "");
}

int main(int argc, char* argv[])
{
    return GameMain(GetModuleHandle(nullptr), IDI_ICON1, join_arguments(argc, argv));
}
#else
int main(int argc, char* argv[])
{
    return GameMain(nullptr, 0, join_arguments(argc, argv));
}
#endif
