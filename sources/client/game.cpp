#include "game.h"
#include "client_items.h"
#include "entity_updates.h"
#include "client_magic.h"
#include "client_npc_config.h"
#include "dialog_text_content.h"
#include "game_constants.h"
#include "common_types.h"
#include "text_lib.h"
#include "performance_monitor.h"
#include "frame_trace.h"
#include "packet/shared_packets.h"

#include "log.h"
#include "item_sprite_metadata.h"

#include <algorithm>
#include <vector>
#include <cstddef>
#include <cstdlib>
#include <cstring>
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
#include "sprite_loader.h"

// Manager singletons
#include "config_manager.h"
#include "audio_manager.h"
#include "weather_manager.h"
#include "chat_manager.h"
#include "item_name_formatter.h"
#include "combat_system.h"
#include "inventory_manager.h"
#include "map_names.h"
#include "screenshot.h"
#include "sprite_residency.h"
#include "network_message_manager.h"
#include "client_skills.h"
#include "config_sync.h"
#include "login_session.h"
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
#include "screen_on_game.h"
#include "screen_main_menu.h"
#include "screen_login.h"
#include "screen_select_character.h"
#include "screen_create_new_character.h"
#include "screen_create_account.h"
#include "screen_quit.h"
#include "screen_loading.h"
#include "screen_splash.h"
#include "input.h"

// Overlay system
#include "overlay_connecting.h"
#include "overlay_waiting_response.h"
#include "overlay_query_delete_character.h"
#include "overlay_log_res_msg.h"
#include "overlay_change_password.h"
#include "overlay_version_not_match.h"
#include "overlay_connection_lost.h"
#include "overlay_wait_init_data.h"

// Dialog boxes
#include "dialog_box_sys_menu.h"
#include "agent_bridge.h"
#include "agent_journal.h"
#include "client_log_observer.h"

using namespace hb::shared::net;
namespace sock = hb::shared::net::socket;
using namespace hb::shared::action;
using namespace hb::shared::direction;

using namespace hb::shared::item;
using namespace hb::client::config;
using namespace hb::client::sprite_id;

void CGame::read_settings()
{
	config_manager::get().initialize();
	config_manager::get().load();

	m_magic_short_cut = config_manager::get().get_magic_shortcut();
	m_recent_short_cut = config_manager::get().get_recent_shortcut();
	for (int i = 0; i < 5; i++)
	{
		m_short_cut[i] = config_manager::get().get_shortcut(i);
	}
	m_short_cut[5] = -1; // 6th slot unused

	audio_manager::get().set_master_volume(config_manager::get().get_master_volume());
	audio_manager::get().set_sound_volume(config_manager::get().get_sound_volume());
	audio_manager::get().set_music_volume(config_manager::get().get_music_volume());
	audio_manager::get().set_ambient_volume(config_manager::get().get_ambient_volume());
	audio_manager::get().set_ui_volume(config_manager::get().get_ui_volume());
	audio_manager::get().set_master_enabled(config_manager::get().is_master_enabled());
	audio_manager::get().set_sound_enabled(config_manager::get().is_sound_enabled());
	audio_manager::get().set_music_enabled(config_manager::get().is_music_enabled());
	audio_manager::get().set_ambient_enabled(config_manager::get().is_ambient_enabled());
	audio_manager::get().set_ui_enabled(config_manager::get().is_ui_enabled());
}

void CGame::write_settings()
{
	config_manager::get().set_magic_shortcut(m_magic_short_cut);
	for (int i = 0; i < 5; i++)
	{
		config_manager::get().set_shortcut(i, m_short_cut[i]);
	}

	config_manager::get().set_master_volume(audio_manager::get().get_master_volume());
	config_manager::get().set_sound_volume(audio_manager::get().get_sound_volume());
	config_manager::get().set_music_volume(audio_manager::get().get_music_volume());
	config_manager::get().set_ambient_volume(audio_manager::get().get_ambient_volume());
	config_manager::get().set_ui_volume(audio_manager::get().get_ui_volume());
	config_manager::get().set_master_enabled(audio_manager::get().is_master_enabled());
	config_manager::get().set_sound_enabled(audio_manager::get().is_sound_enabled());
	config_manager::get().set_music_enabled(audio_manager::get().is_music_enabled());
	config_manager::get().set_ambient_enabled(audio_manager::get().is_ambient_enabled());
	config_manager::get().set_ui_enabled(audio_manager::get().is_ui_enabled());

	config_manager::get().save();
}

CGame::CGame(hb::shared::types::NativeInstance native_instance, int icon_resource_id)
	: m_native_instance(native_instance)
	, m_icon_resource_id(icon_resource_id)
{
	m_Renderer = nullptr;
	read_settings();

	m_max_stats = 0;
	m_max_level = hb::shared::limits::PlayerMaxLevel;
	m_max_bank_items = 200; // Default soft cap, server overrides
	m_loading = 0;
	m_item_drop_cnt = 0;
	std::fill(std::begin(m_item_drop_id), std::end(m_item_drop_id), short{ 0 });
	m_item_drop = false;

	// Initialize attribute multiplier fallbacks (hardcoded defaults matching original values)
	std::memset(m_prefix_multiplier, 0, sizeof(m_prefix_multiplier));
	std::memset(m_secondary_multiplier, 0, sizeof(m_secondary_multiplier));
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

	m_time_left_sec_account = 0;
	m_time_left_sec_ip = 0;

}

CGame::~CGame() = default;

/// <summary>Pre-realize start-up: loads the config, stages the display model and window parameters, and loads the data that needs no OS window.</summary>
/// <tags>startup, config, display settings, recipes</tags>
/// <remarks>Called by application::initialize() before the OS window exists. Returns false when the manufacture recipes cannot load.</remarks>
bool CGame::on_initialize()
{
	config_manager::get().initialize();
	config_manager::get().load();

	hb::logger::initialize("logs");
	hb::logger::log("client {}", hb::shared::version::version_string(hb::shared::version::component::client));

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

	// The manufacture recipes, loaded once at startup as 3.82's bInit did (_bDecodeBuildItemContents), which also
	// refused to start without them (HH-0179). The parser logs the first malformed line and returns false (HH-0181)
	if (!build_item_manager::get().load_recipes())
	{
		hb::logger::error("contents/bitemcfg.txt is missing, unreadable or malformed: the manufacture recipes cannot load");
		hb::shared::render::Window::show_error("ERROR", "contents/bitemcfg.txt is missing, unreadable or malformed (see log).");
		return false;
	}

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

	if (!hb::shared::render::Renderer::Set(hb::shared::render::RendererType::SFML))
	{
		hb::shared::render::Window::show_error("ERROR", "Failed to create renderer!");
		return false;
	}

	m_Renderer = hb::shared::render::Renderer::get();
	if (m_Renderer->init(hb::shared::render::Window::get_handle()) == false)
	{
		hb::shared::render::Window::show_error("ERROR", "Failed to init renderer!");
		return false;
	}

	// The text renderer loads the bundled font (hb::shared::text::bundled_font_path) itself;
	// without it no text can render, so refuse to start.
	if (!hb::shared::text::GetTextRenderer() || !hb::shared::text::GetTextRenderer()->IsFontLoaded())
	{
		hb::logger::error("Unable to load default font {}", hb::shared::text::bundled_font_path);
		hb::shared::render::Window::show_error("ERROR", "Unable to load default font");
		return false;
	}

	m_sprite_factory.reset(hb::shared::render::CreateSpriteFactory(m_Renderer));
	hb::shared::sprite::Sprites::set_factory(m_sprite_factory.get());

	// The saved anti-aliasing strengths reach the renderer before any scaled draw (HH-0206, HH-0216); the system
	// menu applies later changes itself
	m_Renderer->set_anti_aliasing(config_manager::get().get_anti_aliasing());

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

/// <summary>Tears the game down: saves the settings, leaves the current screen, closes the network links and releases graphics resources in a safe order.</summary>
/// <tags>shutdown, teardown, cleanup, renderer</tags>
/// <remarks>The manager singletons outlive CGame (static storage), so their destructors run too late and they are shut down here. The sprite collections hold SFML textures that reference the RenderWindow and the factory holds a renderer pointer, so both go before the renderer; the renderer goes before Window::destroy() runs in application::run(), as destroying it after the window crashes on close. The remaining members are released by the destructor.</remarks>
void CGame::on_uninitialize()
{
#ifdef DEF_CLAUDE_TESTING
	m_agent_bridge.reset(); // closes the listener before the game it reads is torn down
	hb::logger::set_observer(nullptr, nullptr); // the journal and the logger outlive CGame: stop observing before teardown
#endif
	write_settings();
	change_game_mode(GameMode::Null);
	m_net.shutdown();   // close both links (their queued sends flushed) and join the network thread

	weather_manager::get().shutdown();
	ChatManager::get().shutdown();
	audio_manager::get().shutdown();
	config_manager::get().shutdown();

	m_sprite.clear();
	m_tile_spr.clear();
	m_effect_sprites.clear();
	m_cursor_art.unload();
	m_panel_kit.reset();
	m_copyright_notice.reset();
	m_hud_kit.reset();
	hb::shared::sprite::Sprites::set_factory(nullptr);
	m_sprite_factory.reset();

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
			change_game_mode(GameMode::Quit);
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
/// <tags>input, keyboard, modifier keys, enter</tags>
/// <remarks>Named handle_key_down/up (not on_key_down/up) so they do not override the virtual
/// application::on_key_down/up from IWindowEventHandler, which routes key events to the IInput edge-detect system.</remarks>
void CGame::on_key_event(KeyCode key, bool pressed)
{
	// Skip modifier keys — handled purely through IInput polling
	if (key == KeyCode::Shift || key == KeyCode::Control || key == KeyCode::Alt ||
		key == KeyCode::LShift || key == KeyCode::RShift ||
		key == KeyCode::LControl || key == KeyCode::RControl ||
		key == KeyCode::LAlt || key == KeyCode::RAlt)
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
	on_game_socket_event();
	on_log_socket_event();

	GameModeManager::update();

	teleport_manager::get().update();

	hb::client::update_holiday_tiles(this);

	update_alt_enter();
	FrameTiming::begin_profile(ProfileStage::update);
	GameModeManager::update_screens();
	FrameTiming::end_profile(ProfileStage::update);

}

/// <summary>Alt+Enter flips windowed to the last fullscreen mode (borderless when none).</summary>
/// <tags>window, fullscreen, alt enter, display mode</tags>
/// <remarks>The player's own act, so nothing is kept-or-reverted: the result is saved at once. Not while the system
/// menu's keep-or-revert popup asks. The Enter is hidden from the screens until it is released so it opens no chat
/// and submits no form.</remarks>
void CGame::update_alt_enter()
{
	namespace render = hb::shared::render;
	auto* input = hb::shared::input::get();
	auto* window = render::Window::get();
	if (!input || !window)
		return;

	if (m_alt_enter_latched)
	{
		if (!input->is_key_down(KeyCode::Enter))
		{
			m_alt_enter_latched = false;
			GameModeManager::set_input_swallowed(false);
		}
		return;
	}
	if (!input->is_key_pressed(KeyCode::Enter) || !input->is_alt_down())
		return;

	m_alt_enter_latched = true;
	GameModeManager::set_input_swallowed(true);

	// the dialog boxes live in the in-game screen only
	auto* game_screen = GameModeManager::get_active_screen_as<Screen_OnGame>();
	const auto* sys_menu = game_screen ? game_screen->get_dialog_box_manager().get_dialog_as<DialogBox_SysMenu>(DialogBoxId::SystemMenu) : nullptr;
	if (sys_menu && sys_menu->is_display_confirm_active())
		return;

	const render::display_settings saved = config_manager::get().get_display_settings();
	render::display_settings request = window->get_display_settings();
	if (render::is_fullscreen(request.mode))
	{
		request.mode = render::window_mode::windowed;
	}
	else
	{
		request.mode = config_manager::get().get_last_fullscreen_mode();
		if (!window->is_window_mode_supported(request.mode))
			request.mode = render::window_mode::borderless_fullscreen;
	}
	// the saved size is the one a windowed or exclusive window opens at
	request.width = saved.width;
	request.height = saved.height;
	window->apply_display_settings(request);
	input->set_window_active(true);

	render::display_settings effective = window->get_display_settings();
	effective.width = saved.width;
	effective.height = saved.height;
	config_manager::get().set_display_settings(effective);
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


void CGame::on_game_socket_event()
{
	dispatch_link_events(ServerType::Game);
}

void CGame::on_log_socket_event()
{
	dispatch_link_events(ServerType::Log);
}

/// <summary>Dispatches what the network thread has read for one link, in arrival order, within a budget per update.</summary>
/// <tags>network, packet, connection, network thread</tags>
/// <remarks>HH-0150. Connected runs connection_establish_handler, a packet its message handler, and closed (an error
/// or the server hanging up) loses the connection. Stops once a handler closes or replaces the link, since the events
/// still queued then belong to no live connection.</remarks>
void CGame::dispatch_link_events(ServerType server)
{
	constexpr int max_packets_per_update = 120;
	constexpr uint32_t max_time_ms = 3;

	const bool is_game = (server == ServerType::Game);
	hb::client::net_link& link = is_game ? game_link() : login_link();
	const uint32_t generation = link.generation();
	const uint32_t start_time = GameClock::get_time_ms();
	int processed = 0;

	hb::client::net_event event;
	while (link.generation() == generation && processed < max_packets_per_update
		&& GameClock::get_time_ms() - start_time <= max_time_ms && link.pop(event))
	{
		switch (event.type)
		{
		case hb::client::net_event::kind::connected:
			NetworkMessageHandlers::connection_establish_handler(this, static_cast<char>(server));
			break;

		case hb::client::net_event::kind::closed:
			if (event.code == sock::Event::SocketClosed)
			{
				hb::logger::log("{} server closed the connection", is_game ? "Game" : "Login");
			}
			else
			{
				hb::logger::error("{} socket error: event {}, os error {}", is_game ? "Game" : "Login", event.code, event.os_error);
			}
			change_game_mode(GameMode::ConnectionLost);
			link.close();
			return;

		case hb::client::net_event::kind::packet:
		{
			m_last_net_recv_time = event.recv_time_ms;   // when it arrived, not now: ping and time sync read it
			char* data = reinterpret_cast<char*>(event.packet.data.data());
			const auto size = static_cast<uint32_t>(event.packet.size());
			if (is_game)
			{
				m_time = GameClock::get_time_ms();
				game_recv_msg_handler(size, data);
			}
			else
			{
				hb::client::log_recv_msg_handler(this, data, size);
			}
			processed++;
			break;
		}
		}
	}
}


bool CGame::check_send_result(int result)
{
	switch (result) {
	case sock::Event::SocketClosed:
	case sock::Event::SocketError:
	case sock::Event::QueueFull:
		change_game_mode(GameMode::ConnectionLost);
		game_link().close();
		return false;

	case sock::Event::CriticalError:
		game_link().close();
		hb::shared::render::Window::close();
		return false;
	}
	return true;
}

bool CGame::send_game_packet_impl(const hb::net::packet_base& pkt, size_t size, bool encrypt)
{
	if (!game_link().is_open()) return false;
	uint8_t key = encrypt ? (static_cast<uint8_t>(rand() % 255) + 1) : 0;
	int result = game_link().send(reinterpret_cast<const char*>(&pkt), size, static_cast<char>(key));
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_note_packet("packet_out", "game", &pkt, size);
#endif
	return check_send_result(result);
}

bool CGame::send_game_packet_raw(const char* data, uint32_t size, bool encrypt)
{
	if (!game_link().is_open()) return false;
	uint8_t key = encrypt ? (static_cast<uint8_t>(rand() % 255) + 1) : 0;
	int result = game_link().send(data, size, static_cast<char>(key));
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_note_packet("packet_out", "game", data, size);
#endif
	return check_send_result(result);
}


void CGame::game_recv_msg_handler(uint32_t msg_size, char* data)
{
	// A message shorter than its header (an empty body included) is ignored (HH-0210).
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
	if (!header) return;
	m_last_net_msg_id = header->msg_id;
	m_last_net_msg_time = GameClock::get_time_ms();
	m_last_net_msg_size = msg_size;
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_note_packet("packet_in", "game", data, msg_size);
#endif

	IGameScreen* screen = GameModeManager::get_active_screen();
	if (screen && screen->on_game_msg(header->msg_id, header->msg_type, data, msg_size))
		return;

	switch (header->msg_id) {
	case MSGID_RESPONSE_CONFIGCACHESTATUS:
	{
		const auto* cachePkt = hb::net::PacketCast<hb::net::PacketResponseConfigCacheStatus>(data, msg_size);
		if (!cachePkt) break;

		struct ReplayCtx { CGame* game; };
		ReplayCtx ctx{ this };
		bool need_items = false, need_magic = false, need_skills = false, need_npcs = false;

		// Entries left from a previous login would make the replay verification report false positives
		for (auto& item : m_item_config_list) item.reset();
		for (auto& magic : m_magic_cfg_list) magic.reset();
		for (auto& skill : m_skill_cfg_list) skill.reset();

		if (cachePkt->itemCacheValid) {
			bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Items,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_item_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
			bool has_items = false;
			if (replay_ok) {
				for (int i = 1; i < 5000; i++) { if (m_item_config_list[i]) { has_items = true; break; } }
			}
			if (replay_ok && has_items) {
				m_config_retry[0] = ConfigRetryLevel::None;
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Items);
				m_config_retry[0] = ConfigRetryLevel::ServerRequested;
				need_items = true;
			}
		}
		else {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Items);
			m_config_retry[0] = ConfigRetryLevel::ServerRequested;
			need_items = true;
		}

		if (cachePkt->magicCacheValid) {
			bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Magic,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_magic_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
			bool has_magic = false;
			if (replay_ok) {
				for (int i = 0; i < hb::shared::limits::MaxMagicType; i++) { if (m_magic_cfg_list[i]) { has_magic = true; break; } }
			}
			if (replay_ok && has_magic) {
				m_config_retry[1] = ConfigRetryLevel::None;
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Magic);
				m_config_retry[1] = ConfigRetryLevel::ServerRequested;
				need_magic = true;
			}
		}
		else {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Magic);
			m_config_retry[1] = ConfigRetryLevel::ServerRequested;
			need_magic = true;
		}

		if (cachePkt->skillCacheValid) {
			bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Skills,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_skill_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
			bool has_skills = false;
			if (replay_ok) {
				for (int i = 0; i < hb::shared::limits::MaxSkillType; i++) { if (m_skill_cfg_list[i]) { has_skills = true; break; } }
			}
			if (replay_ok && has_skills) {
				m_config_retry[2] = ConfigRetryLevel::None;
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Skills);
				m_config_retry[2] = ConfigRetryLevel::ServerRequested;
				need_skills = true;
			}
		}
		else {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Skills);
			m_config_retry[2] = ConfigRetryLevel::ServerRequested;
			need_skills = true;
		}

		if (cachePkt->npcCacheValid) {
			bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Npcs,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_npc_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
			bool has_npcs = false;
			if (replay_ok) {
				for (int i = 0; i < hb::shared::limits::MaxNpcConfigs; i++) { if (m_npc_config_list[i].valid) { has_npcs = true; break; } }
			}
			if (replay_ok && has_npcs) {
				m_config_retry[3] = ConfigRetryLevel::None;
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Npcs);
				m_config_retry[3] = ConfigRetryLevel::ServerRequested;
				need_npcs = true;
			}
		}
		else {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Npcs);
			m_config_retry[3] = ConfigRetryLevel::ServerRequested;
			need_npcs = true;
		}

		bool need_maps = false;
		m_map_display_names.clear();
		if (cachePkt->mapCacheValid) {
			bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::Maps,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::map_names::cache_process_map_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
			if (replay_ok && !m_map_display_names.empty()) {
				m_config_retry[4] = ConfigRetryLevel::None;
			}
			else {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::Maps);
				m_config_retry[4] = ConfigRetryLevel::ServerRequested;
				need_maps = true;
			}
		}
		else {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Maps);
			m_config_retry[4] = ConfigRetryLevel::ServerRequested;
			need_maps = true;
		}

		bool need_balance = false;
		if (cachePkt->balanceCacheValid) {
			bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::BalanceConfig,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_balance_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
			if (!replay_ok || m_formula_engine.formula_count() == 0) {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::BalanceConfig);
				need_balance = true;
			}
		}
		else {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::BalanceConfig);
			need_balance = true;
		}

		bool need_color_palette = false;
		if (cachePkt->colorPaletteCacheValid) {
			bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::ColorPalette,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_color_palette(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
			if (!replay_ok || !m_color_palette_loaded) {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::ColorPalette);
				need_color_palette = true;
			}
		}
		else {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::ColorPalette);
			need_color_palette = true;
		}

		bool need_attribute_types = false;
		if (cachePkt->attributeTypeCacheValid) {
			bool replay_ok = LocalCacheManager::get().replay_from_cache(ConfigCacheType::AttributeTypes,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_attribute_types(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
			if (!replay_ok || !m_attribute_types_loaded) {
				LocalCacheManager::get().reset_accumulator(ConfigCacheType::AttributeTypes);
				need_attribute_types = true;
			}
		}
		else {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::AttributeTypes);
			need_attribute_types = true;
		}

		if (need_items || need_magic || need_skills || need_npcs || need_maps || need_balance || need_color_palette || need_attribute_types) {
			hb::client::request_configs_from_server(this, need_items, need_magic, need_skills, need_npcs, need_maps, need_balance, need_color_palette, need_attribute_types);
			m_config_request_time = GameClock::get_time_ms();
		}
		else {
			m_configs_ready = true;
			if (m_init_data_ready) {
				GameModeManager::clear_overlay();
			}
		}
	}
	break;

	case MsgId::NotifyConfigReload:
	{
		const auto* reloadPkt = hb::net::PacketCast<hb::net::PacketNotifyConfigReload>(data, msg_size);
		if (!reloadPkt) break;

		if (reloadPkt->reloadItems)
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Items);
		if (reloadPkt->reloadMagic)
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Magic);
		if (reloadPkt->reloadSkills)
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Skills);
		if (reloadPkt->reloadNpcs) {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Npcs);
			m_npc_config_list.fill({});
			m_npc_configs_received = 0;
		}
		if (reloadPkt->reloadMaps) {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::Maps);
			m_map_display_names.clear();
		}
		if (reloadPkt->reloadBalance) {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::BalanceConfig);
			m_formula_engine.clear();
		}
		if (reloadPkt->reloadColorPalette) {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::ColorPalette);
			m_color_palette_loaded = false;
		}
		if (reloadPkt->reloadAttributeTypes) {
			LocalCacheManager::get().reset_accumulator(ConfigCacheType::AttributeTypes);
			m_attribute_types_loaded = false;
		}

		hb::client::set_top_msg(this, (char*)"Administration kicked off a config reload, some lag may occur.", 5);
	}
	break;

	case MsgId::ItemConfigContents:
		hb::client::cache_process_item_config(this, data, msg_size);
		m_config_retry[0] = ConfigRetryLevel::None;
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::MagicConfigContents:
		hb::client::cache_process_magic_config(this, data, msg_size);
		m_config_retry[1] = ConfigRetryLevel::None;
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::SkillConfigContents:
		hb::client::cache_process_skill_config(this, data, msg_size);
		m_config_retry[2] = ConfigRetryLevel::None;
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::NpcConfigContents:
		hb::client::cache_process_npc_config(this, data, msg_size);
		m_config_retry[3] = ConfigRetryLevel::None;
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::MapConfigContents:
		hb::client::map_names::cache_process_map_config(this, data, msg_size);
		m_config_retry[4] = ConfigRetryLevel::None;
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::BalanceConfigContents:
		hb::client::cache_process_balance_config(this, data, msg_size);
		break;
	case MsgId::ColorPaletteConfigContents:
		hb::client::cache_process_color_palette(this, data, msg_size);
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::AttributeTypeConfigContents:
		hb::client::cache_process_attribute_types(this, data, msg_size);
		break;
	case MsgId::ResponseInitPlayer:
		NetworkMessageHandlers::init_player_response_handler(this, data, msg_size);
		break;

	case MsgId::ResponseInitData:
		NetworkMessageHandlers::init_data_response_handler(this, data, msg_size);
		break;

	case MsgId::CommandCheckConnection:
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketCommandCheckConnection>(data, msg_size);
		if (!pkt) return;
		uint32_t recv_time = m_last_net_recv_time;   // this packet's arrival, stamped on the network thread
		if (recv_time == 0) recv_time = GameClock::get_time_ms();
		if (recv_time >= pkt->time_ms)
		{
			m_latency_ms = static_cast<int>(recv_time - pkt->time_ms);
		}
	}
	break;

	case MsgId::ResponseServerTime:
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseServerTime>(data, msg_size);
		if (!pkt) return;
		uint32_t recv_time = m_last_net_recv_time;   // the same receive stamp the ping uses
		if (recv_time == 0) recv_time = GameClock::get_time_ms();
		const uint32_t sent_time = pkt->token;
		const uint64_t server_unix_ms = pkt->server_unix_ms;
		m_server_clock.on_sample(server_unix_ms, sent_time, recv_time);
	}
	break;
	}
}

void CGame::on_timer()
{
	if (GameModeManager::get_mode_value() < 0) return;
	uint32_t time = GameClock::get_time_ms();

	if (GameModeManager::get_mode() != GameMode::Loading) {
		if ((time - m_check_spr_time) > 30000)
		{
			m_check_spr_time = time;
			hb::client::release_unused_sprites(this);
		}
		if ((time - m_check_connection_time) > 1000)
		{
			m_check_connection_time = time;
			if (game_link().is_connected())
			{
				hb::net::PacketCommandCheckConnection pkt{};
				pkt.header.msg_id = MsgId::CommandCheckConnection;
				pkt.time_ms = GameClock::get_time_ms();
				static_assert(hb::shared::version::client_release.major <= 255
					&& hb::shared::version::client_release.minor <= 255
					&& hb::shared::version::client_release.patch <= 255,
					"the CheckConnection packet carries the client release as three u8 fields");
				pkt.client_major = static_cast<uint8_t>(hb::shared::version::client_release.major);
				pkt.client_minor = static_cast<uint8_t>(hb::shared::version::client_release.minor);
				pkt.client_patch = static_cast<uint8_t>(hb::shared::version::client_release.patch);
				pkt.build_id_high = hb::shared::version::build_id_high();
				pkt.build_id_low = hb::shared::version::build_id_low();
				send_game_packet(pkt);
			}
		}
	}

	if (GameModeManager::get_mode() == GameMode::MainGame)
	{
		if (game_link().is_connected() && m_server_clock.request_due(time))
		{
			hb::net::PacketRequestServerTime pkt{};
			pkt.header.msg_id = MsgId::RequestServerTime;
			pkt.token = time;   // our send time, echoed back, gives the round trip without keeping state
			m_server_clock.note_request(time);
			send_game_packet(pkt);
		}

		if ((time - m_check_conn_time) > 5000)
		{
			m_check_conn_time = time;
			if ((on_game()->m_is_crusade_mode) && (m_player->m_crusade_duty == 0)) get_dialog_box_manager().enable_dialog_box(DialogBoxId::CrusadeJob, 1, 0, 0);
		}

		if ((time - m_check_chat_time) > 2000)
		{
			m_check_chat_time = time;
			get_floating_text().release_expired(time);
			if (m_player->m_Controller.get_command_count() >= hb::client::action::max_in_flight)
			{
				m_net_lag_count++;
				if (m_net_lag_count >= 7)
				{
					const auto& lag_action = m_player->m_Controller.action();
					hb::logger::warn("Lag watchdog: closing link, in_flight={} oldest_age_ms={} hp={} dead={}",
						static_cast<int>(lag_action.in_flight()), lag_action.oldest_age_ms(time), m_player->m_hp,
						lag_action.is_dead());
					change_game_mode(GameMode::ConnectionLost);
					game_link().close();
					return;
				}
			}
			else m_net_lag_count = 0;
		}
	}
}


Screen_OnGame* CGame::on_game()
{
	return get_active_screen_as<Screen_OnGame>();
}

/// <summary>Switches the game to a mode: picks the screen or overlay for it, with or without a fade-out of the current one.</summary>
/// <tags>game mode, screen transition, fade, overlay</tags>
/// <remarks>The change is instant, with no fade-out, when the target is an error or notice state that needs immediate feedback, or when the current mode is a loading or waiting state that needs no fade. The manager's current mode is the source of truth.</remarks>
void CGame::change_game_mode(GameMode mode)
{
	bool instant = false;

	switch (mode)
	{
	case GameMode::ConnectionLost:  // Error - show immediately
	case GameMode::VersionNotMatch: // Error - show immediately
	case GameMode::Quit:            // Already fading out visually
		instant = true;
		break;
	default:
		break;
	}

	if (!instant)
	{
		switch (GameModeManager::get_mode())
		{
		case GameMode::Loading:         // Loading screen - no fade needed
		case GameMode::Connecting:      // Waiting screen - no fade needed
		case GameMode::WaitingInitData: // Waiting screen - no fade needed
		case GameMode::WaitingResponse: // Waiting screen - no fade needed
			instant = true;
			break;
		default:
			break;
		}
	}

	// Leaving the world for a menu screen: the last map's tiles need not stay loaded (HH-0141)
	switch (mode)
	{
	case GameMode::MainMenu:
	case GameMode::Login:
	case GameMode::SelectCharacter:
	case GameMode::CreateNewCharacter:
	case GameMode::CreateNewAccount:
	case GameMode::Quit:
	case GameMode::Null:
		m_map_tile_sprite_pins.clear();
		break;
	default:
		break;
	}

	switch (mode) {
	case GameMode::MainMenu:
		GameModeManager::set_screen<Screen_MainMenu>();
		break;
	case GameMode::Login:
		GameModeManager::set_screen<Screen_Login>();
		break;
	case GameMode::SelectCharacter:
		GameModeManager::set_screen<Screen_SelectCharacter>();
		break;
	case GameMode::CreateNewCharacter:
		GameModeManager::set_screen<Screen_CreateNewCharacter>();
		break;
	case GameMode::CreateNewAccount:
		GameModeManager::set_screen<Screen_CreateAccount>();
		break;
	case GameMode::Quit:
		GameModeManager::set_screen<Screen_Quit>();
		break;
	case GameMode::Loading:
		GameModeManager::set_screen<Screen_Loading>();
		break;

		// Overlays draw on top of the current base screen
	case GameMode::Connecting:
		GameModeManager::set_overlay<Overlay_Connecting>();
		break;
	case GameMode::WaitingResponse:
		GameModeManager::set_overlay<Overlay_WaitingResponse>();
		break;
	case GameMode::QueryDeleteCharacter:
		GameModeManager::set_overlay<Overlay_QueryDeleteCharacter>();
		break;
	case GameMode::LogResMsg:
		GameModeManager::set_overlay<Overlay_LogResMsg>();
		break;
	case GameMode::ChangePassword:
		GameModeManager::set_overlay<Overlay_ChangePassword>();
		break;
	case GameMode::VersionNotMatch:
		GameModeManager::set_overlay<Overlay_VersionNotMatch>();
		break;
	case GameMode::ConnectionLost:
		GameModeManager::set_overlay<Overlay_ConnectionLost>();
		break;
	case GameMode::WaitingInitData:
		GameModeManager::set_overlay<Overlay_WaitInitData>();
		break;

	case GameMode::MainGame:
		GameModeManager::set_screen<Screen_OnGame>();
		break;

	case GameMode::Null:
		GameModeManager::set_current_mode(GameMode::Null);
		request_quit();
		break;

	default:
		// Introduction, Agreement and InputKeyCode are unused
		break;
	}
}


bool CGame::load_ui_kits()
{
	const std::string sprite_dir = hb::shared::sprite::Sprites::get_sprite_path();
	auto panel = std::make_unique<hb::client::panel_kit>();
	if (!panel->load(*m_Renderer, sprite_dir))
	{
		hb::logger::error("Panel kit {}/panelkit failed to load; the client cannot draw its dialogs without it", sprite_dir);
		return false;
	}
	auto hud = std::make_unique<hb::client::hud_kit>();
	if (!hud->load(*m_Renderer, sprite_dir))
	{
		hb::logger::error("HUD kit {}/hudkit failed to load; the client cannot draw its action bar without it", sprite_dir);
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

void CGame::connect_to_game_server()
{
	game_link().open(m_log_server_addr, m_game_server_port);
}

std::string CGame::format_comma_number(uint64_t value)
{
	auto numStr = std::format("{}", value);
#ifdef DEF_COMMA_GOLD
	std::string result;
	int len = static_cast<int>(numStr.length());
	for (int i = 0; i < len; i++)
	{
		if (i > 0 && (len - i) % 3 == 0)
			result += ',';
		result += numStr[i];
	}
	return result;
#else
	return numStr;
#endif
}

void CGame::handle_key_up(KeyCode _key)
{
	auto* screen = GameModeManager::get().get_active_screen();
	if (screen) screen->on_key_up(_key);
}

/// <summary>Passes a key press to the active screen; while an overlay is up, only F11 (screenshot) is allowed.</summary>
/// <tags>input, keyboard, overlay, screenshot</tags>
void CGame::handle_key_down(KeyCode _key)
{
	if (GameModeManager::get_active_overlay() != nullptr)
	{
		if (_key == KeyCode::F11) hb::client::create_screen_shot(this);
		return;
	}
	auto* screen = GameModeManager::get().get_active_screen();
	if (screen) screen->on_key_down(_key);
}


