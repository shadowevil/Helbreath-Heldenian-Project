#include "game.h"
#include "asset_library.h"
#include "localization.h"
#include "game_mode_manager.h"
#include "net_link.h"
#include "network_message_manager.h"
#include "window_state.h"
#include "action/action_controller.h"
#include "entity_updates.h"
#include "dialog_text_content.h"
#include "game_constants.h"
#include "common_types.h"
#include "text_lib.h"
#include "performance_monitor.h"
#include "frame_trace.h"

#include "log.h"
#include "item_sprite_metadata.h"

#include <algorithm>
#include <vector>
#include <cstddef>
#include <exception>
#include <format>
#include <iterator>
#include <stdexcept>
#include <string>

#include "platform_headers.h"
#include "embedded_icon.h"

#ifdef _WIN32
#include <windowsx.h>
#endif

// hb::shared::render::Renderer
#include "renderer_factory.h"
#include "sprite_builder.h"

// Manager singletons
#include "config_manager.h"
#include "audio_manager.h"
#include "weather_manager.h"
#include "object_shadows.h"
#include "chat_manager.h"
#include "item_name_formatter.h"
#include "combat_system.h"
#include "inventory_manager.h"
#include "screenshot.h"
#include "hotkey_bindings.h"
#include "text_input_manager.h"
#include "sprite_residency.h"
#include "magic_casting_system.h"
#include "build_item_manager.h"
#include "shop_manager.h"
#include "teleport_manager.h"
#include "event_list_manager.h"
#include "chat_command_manager.h"
#include "local_cache_manager.h"

// Cursor targeting
#include "cursor_target.h"
#include "input_state_helper.h"

// Screen system
#include "game_screen.h"
#include "screen_loading.h"
#include "screen_on_game.h"
#include "screen_splash.h"
#include "input.h"

#include "agent_bridge.h"
#include "agent_journal.h"
#include "client_log_observer.h"

using namespace hb::shared::net;
using namespace hb::shared::action;
using namespace hb::shared::direction;

using namespace hb::shared::item;
using namespace hb::client::config;
using namespace hb::client::sprite_id;

CGame::CGame(hb::shared::types::NativeInstance native_instance, int icon_resource_id)
	: m_native_instance(native_instance)
	, m_icon_resource_id(icon_resource_id)
{
	m_Renderer = nullptr;
	hb::client::read_settings(this);

	m_max_stats = 0;
	m_max_level = hb::shared::limits::PlayerMaxLevel;
	m_max_bank_items = hb::shared::limits::DefaultBankItems; // Default soft cap, server overrides
	m_loading = 0;
	m_item_drop_cnt = 0;
	std::fill(std::begin(m_item_drop_id), std::end(m_item_drop_id), short{ 0 });
	m_item_drop = false;

	// Initialize attribute multiplier fallbacks (hardcoded defaults matching original values)
	std::ranges::fill(m_prefix_multiplier, uint8_t{ 0 });
	std::ranges::fill(m_secondary_multiplier, uint8_t{ 0 });
	m_prefix_multiplier[1] = 1; m_prefix_multiplier[2] = 5; m_prefix_multiplier[6] = 4;
	m_prefix_multiplier[7] = 1; m_prefix_multiplier[8] = 7; m_prefix_multiplier[9] = 1;
	m_prefix_multiplier[10] = 3; m_prefix_multiplier[11] = 1; m_prefix_multiplier[12] = 1;
	for (int i = 1; i <= 7; i++) m_secondary_multiplier[i] = 7;
	m_secondary_multiplier[8] = 3; m_secondary_multiplier[9] = 3; m_secondary_multiplier[10] = 1;
	m_secondary_multiplier[11] = 10; m_secondary_multiplier[12] = 10;

	combat_system::get().set_game(*this);
	inventory_manager::get().set_game(this);
	magic_casting_system::get().set_game(this);
	build_item_manager::get().set_game(this);
	shop_manager::get().set_game(this);
	teleport_manager::get().set_game(this);
	event_list_manager::get().set_game(this);
	m_vdl_x = 0;
	m_vdl_y = 0;
	m_comm_object_id = 0;
	m_last_attack_target_id = 0;
	m_enter_game_type = 0;

	m_effect_manager = std::make_unique<effect_manager>(this);

	CursorTarget::reset_selection_click_time();

}

CGame::~CGame() = default;

/// <summary>Pre-realize start-up: loads the config, stages the display model and window parameters, and loads the data that needs no OS window.</summary>
/// <tags>startup, config, display settings, recipes</tags>
/// <remarks>Called by application::initialize() before the OS window exists and after the archives are open.</remarks>
bool CGame::on_initialize()
{
	config_manager::get().initialize();
	config_manager::get().load();

	auto* window = get_window();
	window->set_title(std::format("Helbreath {}", hb::shared::version::version_string(hb::shared::version::component::client)).c_str());

	// The display model, staged: realize() creates the window from it. The size snaps to the offered
	// list (capped at the desktop) for this session only, so a smaller desktop never shrinks the saved
	// size; the window folds a mode this platform lacks (a saved exclusive loads as borderless on Linux).
	// The logical size the list is filtered by is the compile-time base, valid before initialize.
	hb::shared::render::display_settings display = config_manager::get().get_display_settings();
	const std::vector<hb::shared::render::resolution_option> resolutions = window->get_resolution_options();
	if (const hb::shared::render::resolution_option* nearest = hb::shared::render::nearest_resolution(resolutions, display.width, display.height))
	{
		display.width = nearest->width;
		display.height = nearest->height;
	}
	hb::shared::render::ResolutionConfig::initialize(display.width, display.height);
	window->apply_display_settings(display);

	window->set_mouse_capture_enabled(config_manager::get().is_mouse_capture_enabled());
	window->set_native_instance(m_native_instance);
	window->set_icon_resource_id(m_icon_resource_id);

	m_time = GameClock::get_time_ms();

	audio_manager::get().initialize();
	ChatCommandManager::get().initialize(this);
	GameModeManager::initialize(this);
	GameModeManager::set_screen<Screen_Splash>();
	m_hide_local_cursor = false;

	m_log_server_addr = DEF_SERVER_IP;
	m_log_server_port = DEF_SERVER_PORT;
	m_game_server_port = DEF_GSERVER_PORT;

	m_map_data = std::make_unique<CMapData>(this);

	m_menu_dir = direction::southeast;
	m_menu_dir_cnt = 0;
	m_menu_frame = 0;

	hb::client::load_game_msg_text_contents(this);
	m_world_server_name = NAME_WORLDNAME1;

	weather_manager::get().initialize();
	ChatManager::get().initialize();
	item_name_formatter::get().set_item_configs(m_item_config_list);
	item_name_formatter::get().set_multipliers(m_prefix_multiplier, m_secondary_multiplier);
	LocalCacheManager::get().initialize();

	return true;
}

/// <summary>Post-realize start-up: sets the window icon, creates the renderer, text renderer and sprite factory, and persists the display settings that took effect.</summary>
/// <tags>startup, renderer, display settings, anti-aliasing</tags>
/// <remarks>Called by application::run() after the OS window is created. Returns false when the renderer or the bundled font fails to load.</remarks>
bool CGame::on_start()
{
	// On Windows the .rc resource sets the exe icon; this sets the SFML window's icon, for Linux and macOS.
	get_window()->set_icon(hb::embedded_icon::width, hb::embedded_icon::height, hb::embedded_icon::pixels);

	FrameTiming::initialize();

	bool renderer_created = false;
	try
	{
		renderer_created = hb::shared::render::Renderer::Set(hb::shared::render::RendererType::SFML);
	}
	catch (const std::exception& error)
	{
		hb::logger::error("renderer creation failed: {}", error.what());
	}
	if (!renderer_created)
	{
		hb::shared::render::Window::show_error(hb::client::tr("ui.loading.error.title").c_str(),
			hb::client::tr("ui.loading.error.renderer_create").c_str());
		return false;
	}

	m_Renderer = hb::shared::render::Renderer::get();
	bool renderer_initialized = false;
	try
	{
		renderer_initialized = m_Renderer->init(hb::shared::render::Window::get_handle());
	}
	catch (const std::exception& error)
	{
		hb::logger::error("renderer initialization failed: {}", error.what());
	}
	if (!renderer_initialized)
	{
		hb::shared::render::Window::show_error(hb::client::tr("ui.loading.error.title").c_str(),
			hb::client::tr("ui.loading.error.renderer_init").c_str());
		return false;
	}

	// Every font is read from the asset archives; setting the byte source loads the bundled font
	// (hb::shared::text::bundled_font_path). Without it no text can render, so refuse to start.
	if (hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer())
	{
		text->set_byte_source([](std::string_view path) { return hb::client::asset_library::get().read_shared(path); });
	}
	if (!hb::shared::text::GetTextRenderer() || !hb::shared::text::GetTextRenderer()->IsFontLoaded())
	{
		hb::logger::error("Unable to load default font {}", hb::shared::text::bundled_font_path);
		hb::shared::render::Window::show_error(hb::client::tr("ui.loading.error.title").c_str(),
			hb::client::tr("ui.loading.error.default_font").c_str());
		return false;
	}

	m_sprite_factory.reset(hb::shared::render::CreateSpriteFactory(m_Renderer));
	hb::shared::sprite::Sprites::set_factory(m_sprite_factory.get());
	hb::client::install_sheet_source(*m_sprite_factory);

	// The saved anti-aliasing strengths reach the renderer before any scaled draw (HH-0206, HH-0216); the system
	// menu applies later changes itself
	m_Renderer->set_anti_aliasing(config_manager::get().get_anti_aliasing());
	// And the Font Hinting setting before the loading screen rasterises the pixel faces (HH-0621)
	hb::shared::text::GetTextRenderer()->set_font_hinting(config_manager::get().is_font_hinting_enabled());

	// The display model was applied at realize (and mirrored into the renderer when it linked). Persist
	// what took effect (a folded mode, an exclusive rate), but keep the saved size: the start-up snap and
	// an exclusive fallback size are for this session. Never save when the file failed to load: its
	// values are partial and a save would overwrite the player's file
	if (config_manager::get().is_loaded())
	{
		hb::shared::render::display_settings effective = get_window()->get_display_settings();
		effective.width = config_manager::get().get_display_settings().width;
		effective.height = config_manager::get().get_display_settings().height;
		config_manager::get().set_display_settings(effective);
	}
	hb::shared::render::Window::get()->set_background_fps_limit(
		config_manager::get().is_background_fps_throttle_enabled() ? 5 : 0);

	// Draw counts in every build; Debug profiles always, other builds only while the performance panel is open
	FrameTiming::set_draw_source(m_Renderer);
#ifdef _DEBUG
	FrameTiming::set_profiling_enabled(true);
#endif

#ifdef DEF_CLAUDE_TESTING
	// on_start runs inside run(), after GameMain filled m_agent_bridge_config; a failed bind runs without it
	if (m_agent_bridge_config.enabled)
	{
		m_agent_bridge = std::make_unique<hb::client::agent_bridge>();
		if (!m_agent_bridge->start(m_agent_bridge_config.port))
		{
			m_agent_bridge.reset();
		}
	}
#endif

	return true;
}

/// <summary>One main-loop iteration: a logic update and, when a frame is due, one drawn and presented frame, then the engine paces to the frame cap.</summary>
/// <tags>main loop, frame cap, background throttle</tags>
/// <remarks>Called every iteration by application::run() (HH-0239). A frame is always due except under the unfocused background throttle.</remarks>
void CGame::on_run()
{
	on_update();

	// Timing spans every iteration, so updates step with the real loop delta (GameModeManager fades)
	FrameTiming::begin_frame();
	const bool rendered = m_Renderer->frame_due();
	if (rendered)
	{
		on_render();
	}
	FrameTiming::end_frame(rendered);

	m_Renderer->wait_frame();
}

/// <summary>Reports a native window realization failure with any platform exception detail in the log.</summary>
void CGame::on_window_realization_failed(std::string_view detail)
{
	if (detail.empty()) hb::logger::error("native window could not be created");
	else hb::logger::error("native window creation failed: {}", detail);
	hb::shared::render::Window::show_error(hb::client::tr("ui.loading.error.title").c_str(),
		hb::client::tr("ui.loading.error.window_create").c_str());
}

/// <summary>Tears the game down: saves the settings, leaves the current screen, closes the network links and releases graphics resources in a safe order.</summary>
/// <tags>shutdown, teardown, cleanup, renderer</tags>
/// <remarks>The manager singletons outlive CGame (static storage), so their destructors run too late and they are shut down here. The sprite collections hold SFML textures that reference the RenderWindow and the factory holds a renderer pointer, so both go before the renderer; the renderer goes before Window::destroy() runs in application::run(), as destroying it after the window crashes on close. The remaining members are released by the destructor.</remarks>
void CGame::on_uninitialize()
{
	// A quit during the loading screen: its worker reads the asset library and fills results the teardown below frees, so
	// it stops first (change_game_mode does not leave the screen at once)
	if (Screen_Loading* loading = get_active_screen_as<Screen_Loading>())
		loading->stop_loading();
#ifdef DEF_CLAUDE_TESTING
	m_agent_bridge.reset(); // closes the listener before the game it reads is torn down
	hb::logger::set_observer(nullptr, nullptr); // the journal and the logger outlive CGame: stop observing before teardown
#endif
	hb::client::write_settings(this);
	hb::client::change_game_mode(this, GameMode::Null);
	m_net.shutdown();   // close both links (their queued sends flushed) and join the network thread

	weather_manager::get().shutdown();
	ChatManager::get().shutdown();
	audio_manager::get().shutdown();
	config_manager::get().shutdown();

	m_sprite.clear();
	m_tile_spr.clear();
	hb::client::unload_object_shadows();
	m_effect_sprites.clear();
	m_cursor_art.unload();
	m_panel_kit.reset();
	m_copyright_notice.reset();
	m_hud_kit.reset();
	hb::shared::sprite::Sprites::set_factory(nullptr);
	m_sprite_factory.reset();

	FrameTiming::set_draw_source(nullptr);
	hb::shared::render::Renderer::Destroy();
	m_Renderer = nullptr;
}

/// <summary>Handles the window lifecycle events the application routes to the game: a close request (X or Alt+F4) and focus changes.</summary>
/// <tags>window, close, logout countdown, focus</tags>
/// <remarks>In the main game a close request starts the logout countdown instead of quitting at once; from the main menu it quits, and elsewhere it asks the application to quit.</remarks>
void CGame::on_event(const hb::shared::render::event& e)
{
	switch (e.id)
	{
	case hb::shared::render::event_id::closed:
		if ((GameModeManager::get_mode() == GameMode::MainGame) && (m_force_disconn == false))
		{
			if (Screen_OnGame::effect_refuses_window_close && !on_game()->logout_refusal().empty())
				break;
			if (on_game()->m_logout_count == -1) on_game()->m_logout_by_window = true;
#ifdef _DEBUG
			if (on_game()->m_logout_count == -1 || on_game()->m_logout_count > 2)
			{
				on_game()->m_logout_count = 1;
				on_game()->m_logout_count_time = GameClock::get_time_ms();
			}
#else
			if (on_game()->m_logout_count == -1 || on_game()->m_logout_count > 11)
			{
				on_game()->m_logout_count = 11;
				on_game()->m_logout_count_time = GameClock::get_time_ms();
			}
#endif
		}
		else if (GameModeManager::get_mode() == GameMode::MainMenu)
		{
			hb::client::change_game_mode(this, GameMode::Quit);
		}
		else
		{
			request_quit();
		}
		break;

	case hb::shared::render::event_id::focus_gained:
		if (hb::shared::input::get())
			hb::shared::input::get()->set_window_active(true);
		break;

	case hb::shared::render::event_id::focus_lost:
		if (hb::shared::input::get())
			hb::shared::input::get()->set_window_active(false);
		break;

	default:
		break;
	}
}

/// <summary>Routes a key press or release to handle_key_down or handle_key_up, ignoring modifier keys and Enter.</summary>
/// <tags>input, keyboard, modifier keys, enter, hotkey capture</tags>
/// <remarks>Named handle_key_down/up (not on_key_down/up) so they do not override the virtual
/// application::on_key_down/up from IWindowEventHandler, which routes key events to the IInput edge-detect system.
/// A Hotkeys-page key capture takes every key first (Enter included, so it can be refused), and nothing reaches the game.</remarks>
void CGame::on_key_event(KeyCode key, bool pressed)
{
	// Skip modifier keys — handled purely through IInput polling
	if (key == KeyCode::Shift || key == KeyCode::Control || key == KeyCode::Alt ||
		key == KeyCode::LShift || key == KeyCode::RShift ||
		key == KeyCode::LControl || key == KeyCode::RControl ||
		key == KeyCode::LAlt || key == KeyCode::RAlt)
		return;

	if (hb::client::hotkey_capture::get().route_key_event(key, pressed))
		return;

	if (pressed)
	{
		if (key != KeyCode::Enter)
			handle_key_down(key);
	}
	else
	{
		// Enter is handled purely through IInput, not handle_key_up
		if (key != KeyCode::Enter)
			handle_key_up(key);
	}
}

/// <summary>Windows only: keeps the OS cursor hidden, mirrors focus changes into the input system and turns a left double-click into a mouse move and press.</summary>
/// <tags>windows, cursor, focus, double click</tags>
bool CGame::on_native_message(uint32_t message, uintptr_t wparam, intptr_t lparam)
{
#ifdef _WIN32
	switch (message)
	{
	case WM_SETCURSOR:
		if (hb::shared::render::Window::get())
			hb::shared::render::Window::get()->set_mouse_cursor_visible(false);
		return true;

	case WM_SETFOCUS:
		if (hb::shared::input::get())
			hb::shared::input::get()->set_window_active(true);
		return true;

	case WM_KILLFOCUS:
		if (hb::shared::input::get())
			hb::shared::input::get()->set_window_active(false);
		return true;

	case WM_LBUTTONDBLCLK:
		if (hb::shared::input::get())
		{
			hb::shared::input::get()->on_mouse_move(GET_X_LPARAM(static_cast<LPARAM>(lparam)), GET_Y_LPARAM(static_cast<LPARAM>(lparam)));
			hb::shared::input::get()->on_mouse_down(hb::shared::input::MouseButton::Left);
		}
		return true;
	}
#endif
	return false;
}

/// <summary>Handles text and IME input: the active screen gets it first, then every character goes through the engine input system for CControls.</summary>
/// <tags>input, text, ime, keyboard</tags>
bool CGame::on_text_input(hb::shared::types::NativeWindowHandle hwnd,
	uint32_t message, uintptr_t wparam, intptr_t lparam)
{
	if (message != 0x0102 /*WM_CHAR*/)
		return false;

	uint32_t codepoint = static_cast<uint32_t>(wparam);

	// Alt-Enter toggles the window (update_alt_enter); its Enter, which some platforms also deliver as a '\r'
	// character, must not reach a screen or a text field
	if (m_alt_enter_latched && codepoint == '\r')
		return true;
	// A key taken by the Hotkeys page's capture types nothing
	if (hb::client::hotkey_capture::get().swallows_text())
		return true;

	IGameScreen* screen = GameModeManager::get_active_screen();
	if (screen) screen->on_text_input(codepoint);

	hb::shared::input::on_text_char(codepoint);
	return true;
}


/// <summary>Logic update, run every iteration and decoupled from the frame rate: audio, timers, network and game state transitions.</summary>
/// <tags>update, loop, network, timers</tags>
void CGame::on_update()
{
#ifdef DEF_CLAUDE_TESTING
	// first, so a command sees (and later injects into) this iteration's state
	if (m_agent_bridge)
	{
		hb::client::agent_journal::get().begin_frame(); // events of this iteration carry its frame number
		m_agent_bridge->poll(*this);
	}
	hb::client::entity_test_pump(this);
	hb::client::frame_trace::get().note_update();
#endif

	audio_manager::get().update();

	// Timer and network events come before any update logic
	if (m_game_timer.check_and_reset()) {
		on_timer();
	}
	hb::client::on_game_socket_event(this);
	hb::client::on_log_socket_event(this);

	GameModeManager::update();

	teleport_manager::get().update();

	hb::client::update_holiday_tiles(this);

	hb::client::update_alt_enter(this);
	hb::client::hotkey_capture::get().update(m_alt_enter_latched);
	FrameTiming::begin_profile(ProfileStage::update);
	GameModeManager::update_screens();
	FrameTiming::end_profile(ProfileStage::update);

}

/// <summary>Draws one frame: clears the backbuffer, draws the screens, the fade overlays and the cursor, takes any pending screenshot and presents.</summary>
/// <tags>render, frame, fade, screenshot, present</tags>
/// <remarks>Render only; the engine paces after the present (on_run). The screenshot reads back the finished frame, so it is taken before the present.</remarks>
void CGame::on_render()
{
	FrameTiming::begin_profile(ProfileStage::ClearBuffer);
	m_Renderer->begin_frame();
	FrameTiming::end_profile(ProfileStage::ClearBuffer);

#ifdef DEF_CLAUDE_TESTING
	hb::client::frame_trace::get().begin_render();
#endif

	// Skipped while a screen switch is in its Switching phase
	if (GameModeManager::get_transition_state() != TransitionState::Switching)
	{
		GameModeManager::render();
	}

	// Everything below is screen space; close a world pass a screen left open
	m_Renderer->end_world();

	// The fade covers the whole window, bars included
	if (GameModeManager::is_transitioning())
	{
		float alpha = GameModeManager::get_fade_alpha();
		m_Renderer->fill_output(hb::shared::render::Color::Black(static_cast<uint8_t>(alpha * 255.0f)));
	}

	float tp_alpha = teleport_manager::get().get_fade_alpha();
	if (tp_alpha > 0.0f) {
		m_Renderer->fill_output(hb::shared::render::Color::Black(static_cast<uint8_t>(tp_alpha * 255.0f)));
	}

	performance_monitor::get().render(m_Renderer, m_latency_ms);

	hb::client::draw_cursor(this);

	if (m_screenshot_pending)
	{
		m_screenshot_pending = false;
		hb::client::save_screen_shot(this);
	}
#ifdef DEF_CLAUDE_TESTING
	// agent screenshots read back the same finished frame, at the same point
	if (m_agent_bridge)
	{
		m_agent_bridge->on_pre_present(*m_Renderer);
	}
#endif

#ifdef DEF_CLAUDE_TESTING
	hb::client::frame_trace::get().before_present();
#endif
	FrameTiming::begin_profile(ProfileStage::Flip);
	m_Renderer->end_frame_check_lost_surface();
	FrameTiming::end_profile(ProfileStage::Flip);
#ifdef DEF_CLAUDE_TESTING
	hb::client::frame_trace::get().after_present(m_Renderer->get_delta_time_ms(),
		m_Renderer->get_texture_load_count(), m_Renderer->get_texture_load_ms(), m_Renderer->get_pacing_spin_ms(),
		m_Renderer->get_resident_gpu_bytes(), m_Renderer->get_resident_cpu_bytes());
	if (m_agent_bridge)
	{
		m_agent_bridge->frame_presented();
	}
#endif

	// Scroll accumulates across skipped frames until a rendered frame has let the dialogs consume it
	hb::client::commit_mouse_wheel();
}


void CGame::on_timer()
{
	if (GameModeManager::get_mode_value() < 0) return;
	uint32_t time = GameClock::get_time_ms();

	if (GameModeManager::get_mode() != GameMode::Loading) {
		hb::client::release_unused_sprites_when_due(this, time);
		NetworkMessageHandlers::send_connection_check(this, time);
	}

	if (GameModeManager::get_mode() == GameMode::MainGame)
	{
		NetworkMessageHandlers::request_server_time(this, time);
		NetworkMessageHandlers::offer_crusade_job(this, time);

		if ((time - m_check_chat_time) > 2000)
		{
			m_check_chat_time = time;
			get_floating_text().release_expired(time);
			hb::client::action::check_lag_watchdog(this, time);
		}
	}
}


Screen_OnGame* CGame::on_game()
{
	return get_active_screen_as<Screen_OnGame>();
}


bool CGame::load_ui_kits()
{
	auto panel = std::make_unique<hb::client::panel_kit>();
	if (!panel->load(*m_Renderer))
	{
		hb::logger::error("Panel kit failed to load (general/config/panel_kit.json); the client cannot draw its dialogs without it");
		return false;
	}
	auto hud = std::make_unique<hb::client::hud_kit>();
	if (!hud->load(*m_Renderer))
	{
		hb::logger::error("HUD kit failed to load (user_interface.json hud); the client cannot draw its action bar without it");
		return false;
	}
	m_panel_kit = std::move(panel);
	m_hud_kit = std::move(hud);
	return true;
}

hb::client::copyright_notice& CGame::get_copyright_notice()
{
	if (!m_copyright_notice)
		m_copyright_notice = std::make_unique<hb::client::copyright_notice>();
	return *m_copyright_notice;
}

hb::client::panel_kit& CGame::get_panel_kit()
{
	if (!m_panel_kit)
		throw std::logic_error("panel kit used before Screen_Loading loaded it");
	return *m_panel_kit;
}

hb::client::hud_kit& CGame::get_hud_kit()
{
	if (!m_hud_kit)
		throw std::logic_error("HUD kit used before Screen_Loading loaded it");
	return *m_hud_kit;
}

DialogBoxManager& CGame::get_dialog_box_manager()
{
	auto* screen = get_active_screen_as<Screen_OnGame>();
	return screen->get_dialog_box_manager();
}

floating_text_manager& CGame::get_floating_text()
{
	auto* screen = get_active_screen_as<Screen_OnGame>();
	return screen->get_floating_text();
}

/// <summary>Passes a key release to the active screen; the screenshot key (Print Screen unless rebound) takes a screenshot on any screen, overlay or not (Windows sends only Print Screen's release), except while typing in chat (d-178).</summary>
/// <tags>input, keyboard, screenshot, print screen, hotkey</tags>
void CGame::handle_key_up(KeyCode _key)
{
	// Matched as HotkeyManager matches the press, so the two agree
	const hb::client::key_combo& shot = hb::client::hotkey_bindings::get().combo(hb::client::hotkey_action::screenshot);
	if (hb::client::combo_matches(shot, hb::client::hotkey_info_of(hb::client::hotkey_action::screenshot).trigger, _key,
		hb::shared::input::is_ctrl_down(), hb::shared::input::is_shift_down(), hb::shared::input::is_alt_down()))
	{
		if (!text_input_manager::get().is_active())
			hb::client::create_screen_shot(this);
		return;
	}
	auto* screen = GameModeManager::get().get_active_screen();
	if (screen) screen->on_key_up(_key);
}

/// <summary>Passes a key press to the active screen; while an overlay is up, no key reaches it.</summary>
/// <tags>input, keyboard, overlay</tags>
void CGame::handle_key_down(KeyCode _key)
{
	if (GameModeManager::get_active_overlay() != nullptr)
		return;
	auto* screen = GameModeManager::get().get_active_screen();
	if (screen) screen->on_key_down(_key);
}


