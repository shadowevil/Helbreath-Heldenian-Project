#include "game.h"
#include "dialog_text_content.h"
#include "button_frames.h"
#include "game_constants.h"
#include "object_id_range.h"
#include "common_types.h"
#include "render_helpers.h"
#include "game_fonts.h"
#include "text_field_renderer.h"
#include "text_lib_ext.h"
#include "benchmark.h"
#include "performance_monitor.h"
#include "frame_trace.h"
#include "lan_eng.h"
#include "packet/shared_packets.h"
#include "packet_send_helpers.h"

#include "shared_calculations.h"
#include "balance_constants.h"
#include "game/action/action_def.h"
#include "game/action/action_result.h"
#include "game/action/action_timing.h"
#include "log.h"
#include "client_log_channels.h"
#include "item_sprite_metadata.h"
#include "item/item_instance_data.h"

#include <algorithm>
#include <vector>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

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
#include "action/action_handlers.h"
#include "action/intent_resolver.h"
#include "action/reconcile.h"
#include "inventory_manager.h"
#include "map_names.h"
#include "screenshot.h"
#include "sprite_residency.h"
#include "network_message_manager.h"
#include "client_skills.h"
#include "magic_casting_system.h"
#include "build_item_manager.h"
#include "shop_manager.h"
#include "teleport_manager.h"
#include "text_input_manager.h"
#include "event_list_manager.h"
#include "chat_command_manager.h"
#include "local_cache_manager.h"

// DialogBox system
#include "dialog_box.h"

// Entity render state
#include "entity_render_state.h"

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
#include "screen_test.h"
#include "screen_test_primitives.h"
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
#include "dialog_box_guide_map.h"
#include "dialog_box_skill.h"
#include "dialog_box_bank.h"
#include "dialog_box_magic.h"
#include "dialog_box_sell_list.h"
#include "dialog_box_party.h"
#include "dialog_box_item_drop_amount.h"
#include "dialog_box_slates.h"
#include "dialog_box_npc_action_query.h"
#include "dialog_box_manufacture.h"
#include "agent_bridge.h"
#include "agent_journal.h"
#include "client_log_observer.h"
#include "ui_edges.h"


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
	entity_test_pump();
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


bool CGame::cache_process_item_config(char* data, uint32_t msg_size)
{
	LocalCacheManager::get().accumulate_packet(ConfigCacheType::Items, data, msg_size);

	constexpr size_t headerSize = sizeof(hb::net::PacketItemConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketItemConfigEntry);

	if (msg_size < headerSize) {
		return false;
	}

	const auto* pktHeader = reinterpret_cast<const hb::net::PacketItemConfigHeader*>(data);
	uint16_t itemCount = pktHeader->itemCount;
	uint16_t totalItems = pktHeader->totalItems;

	if (msg_size < headerSize + (itemCount * entrySize)) {
		return false;
	}

	const auto* entries = reinterpret_cast<const hb::net::PacketItemConfigEntry*>(data + headerSize);

	for (uint16_t i = 0; i < itemCount; i++) {
		const auto& entry = entries[i];
		int itemId = entry.itemId;

		if (itemId <= 0 || itemId >= 5000) {
			continue;
		}

		if (m_item_config_list[itemId] != 0) {
			m_item_config_list[itemId].reset();
		}

		m_item_config_list[itemId] = std::make_unique<CItem>();
		CItem* item = m_item_config_list[itemId].get();

		item->m_id_num = entry.itemId;
		std::snprintf(item->m_name, sizeof(item->m_name), "%s", entry.name);
		item->m_item_type = entry.itemType;
		item->m_item_sub_type = entry.itemSubType;
		item->m_equip_pos = entry.equipPos;
		item->m_weapon_class = entry.weaponClass;
		item->m_item_effect_type = entry.effectType;
		item->m_item_effect_value1 = entry.effectValue1;
		item->m_item_effect_value2 = entry.effectValue2;
		item->m_item_effect_value3 = entry.effectValue3;
		item->m_item_effect_value4 = entry.effectValue4;
		item->m_item_effect_value5 = entry.effectValue5;
		item->m_item_effect_value6 = entry.effectValue6;
		item->m_durability = entry.durability;
		item->m_special_effect = entry.specialEffect;
		item->m_sell_price = entry.sellPrice;
		item->m_weight = entry.weight;
		item->m_swing_speed = entry.swingSpeed;
		item->m_level_requirement = entry.levelRequirement;
		item->m_gender_requirement = entry.genderRequirement;
		item->m_special_effect_value1 = entry.specialEffectValue1;
		item->m_special_effect_value2 = entry.specialEffectValue2;
		item->m_related_skill = entry.relatedSkill;
		item->m_hide_armor = entry.hideArmor;
		item->m_is_skirt = entry.isSkirt;
		item->m_stackable = entry.stackable;
		item->m_is_dyeable = entry.isDyeable;
		item->m_armor_class = entry.armorClass;
		item->m_set_id = entry.setId;
		item->m_instance.item_color = entry.itemColor;
		item->m_display_id = entry.displayId;
	}

	int totalLoaded = 0;
	for (int j = 0; j < 5000; j++) {
		if (m_item_config_list[j] != 0) totalLoaded++;
	}
	if (totalLoaded >= totalItems && !LocalCacheManager::get().is_replaying()) {
		if (LocalCacheManager::get().finalize_and_save(ConfigCacheType::Items)) {
		}
		else {
		}
	}

	return true;
}

bool CGame::cache_process_magic_config(char* data, uint32_t msg_size)
{
	LocalCacheManager::get().accumulate_packet(ConfigCacheType::Magic, data, msg_size);

	constexpr size_t headerSize = sizeof(hb::net::PacketMagicConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketMagicConfigEntry);

	if (msg_size < headerSize) {
		return false;
	}

	const auto* pktHeader = reinterpret_cast<const hb::net::PacketMagicConfigHeader*>(data);
	uint16_t magicCount = pktHeader->magicCount;
	uint16_t totalMagics = pktHeader->totalMagics;

	if (msg_size < headerSize + (magicCount * entrySize)) {
		return false;
	}

	const auto* entries = reinterpret_cast<const hb::net::PacketMagicConfigEntry*>(data + headerSize);

	for (uint16_t i = 0; i < magicCount; i++) {
		const auto& entry = entries[i];
		int magicId = entry.magicId;

		if (magicId < 0 || magicId >= hb::shared::limits::MaxMagicType) {
			continue;
		}

		if (m_magic_cfg_list[magicId] != 0) {
			m_magic_cfg_list[magicId].reset();
		}

		m_magic_cfg_list[magicId] = std::make_unique<CMagic>();
		CMagic* magic = m_magic_cfg_list[magicId].get();
		magic->m_name = entry.name;
		magic->m_value_1 = entry.manaCost;
		magic->m_value_2 = entry.intLimit;
		magic->m_value_3 = (entry.goldCost >= 0) ? entry.goldCost : -entry.goldCost;
		magic->m_is_visible = (entry.visible != 0);
		magic->m_type = entry.magicType;
		magic->m_aoe_radius_x = entry.aoeRadiusX;
		magic->m_aoe_radius_y = entry.aoeRadiusY;
		magic->m_dynamic_pattern = entry.dynamicPattern;
		magic->m_dynamic_radius = entry.dynamicRadius;
	}

	int totalLoaded = 0;
	for (int j = 0; j < hb::shared::limits::MaxMagicType; j++) {
		if (m_magic_cfg_list[j] != 0) totalLoaded++;
	}
	if (totalLoaded >= totalMagics && !LocalCacheManager::get().is_replaying()) {
		if (LocalCacheManager::get().finalize_and_save(ConfigCacheType::Magic)) {
		}
		else {
		}
	}

	return true;
}

bool CGame::cache_process_npc_config(char* data, uint32_t msg_size)
{
	LocalCacheManager::get().accumulate_packet(ConfigCacheType::Npcs, data, msg_size);

	constexpr size_t headerSize = sizeof(hb::net::PacketNpcConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketNpcConfigEntry);

	if (msg_size < headerSize) {
		return false;
	}

	const auto* pktHeader = reinterpret_cast<const hb::net::PacketNpcConfigHeader*>(data);
	uint16_t npcCount = pktHeader->npcCount;
	uint16_t totalNpcs = pktHeader->totalNpcs;

	if (msg_size < headerSize + (npcCount * entrySize)) {
		return false;
	}

	const auto* entries = reinterpret_cast<const hb::net::PacketNpcConfigEntry*>(data + headerSize);

	for (uint16_t i = 0; i < npcCount; i++) {
		const auto& entry = entries[i];
		int npcId = entry.npcId;
		int npcType = entry.npcType;

		if (npcId >= 0 && npcId < hb::shared::limits::MaxNpcConfigs) {
			m_npc_config_list[npcId].npcType = static_cast<short>(npcType);
			m_npc_config_list[npcId].name = entry.name;
			m_npc_config_list[npcId].valid = true;
		}

	}

	if (pktHeader->packetIndex == 0) m_npc_configs_received = 0;
	m_npc_configs_received += npcCount;

	if (m_npc_configs_received >= totalNpcs && !LocalCacheManager::get().is_replaying()) {
		if (LocalCacheManager::get().finalize_and_save(ConfigCacheType::Npcs)) {
		}
		else {
		}
	}

	return true;
}

const char* CGame::get_npc_config_name_by_id(short npcConfigId) const
{
	if (npcConfigId >= 0 && npcConfigId < hb::shared::limits::MaxNpcConfigs && m_npc_config_list[npcConfigId].valid) {
		return m_npc_config_list[npcConfigId].name.c_str();
	}
	return "Unknown";
}

short CGame::resolve_npc_type(short npcConfigId) const
{
	if (npcConfigId >= 0 && npcConfigId < hb::shared::limits::MaxNpcConfigs && m_npc_config_list[npcConfigId].valid)
		return m_npc_config_list[npcConfigId].npcType;
	return 0;
}

bool CGame::cache_process_map_config(char* data, uint32_t msg_size)
{
	LocalCacheManager::get().accumulate_packet(ConfigCacheType::Maps, data, msg_size);

	constexpr size_t headerSize = sizeof(hb::net::PacketMapConfigHeader);
	constexpr size_t entrySize = sizeof(hb::net::PacketMapConfigEntry);

	if (msg_size < headerSize) {
		return false;
	}

	const auto* pktHeader = reinterpret_cast<const hb::net::PacketMapConfigHeader*>(data);
	uint16_t mapCount = pktHeader->mapCount;
	uint16_t totalMaps = pktHeader->totalMaps;

	if (msg_size < headerSize + (mapCount * entrySize)) {
		return false;
	}

	const auto* entries = reinterpret_cast<const hb::net::PacketMapConfigEntry*>(data + headerSize);

	for (uint16_t i = 0; i < mapCount; i++) {
		const auto& entry = entries[i];
		std::string map_name(entry.map_name, strnlen(entry.map_name, sizeof(entry.map_name)));
		std::string display_name(entry.display_name, strnlen(entry.display_name, sizeof(entry.display_name)));
		if (!map_name.empty() && !display_name.empty()) {
			m_map_display_names[map_name] = display_name;
		}
	}

	if (pktHeader->packetIndex == 0) m_map_configs_received = 0;
	m_map_configs_received += mapCount;

	if (m_map_configs_received >= totalMaps && !LocalCacheManager::get().is_replaying()) {
		LocalCacheManager::get().finalize_and_save(ConfigCacheType::Maps);
	}

	return true;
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
					return static_cast<ReplayCtx*>(c)->game->cache_process_item_config(p, s);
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
					return static_cast<ReplayCtx*>(c)->game->cache_process_magic_config(p, s);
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
					return static_cast<ReplayCtx*>(c)->game->cache_process_npc_config(p, s);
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
					return static_cast<ReplayCtx*>(c)->game->cache_process_map_config(p, s);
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

		set_top_msg((char*)"Administration kicked off a config reload, some lag may occur.", 5);
	}
	break;

	case MsgId::ItemConfigContents:
		cache_process_item_config(data, msg_size);
		m_config_retry[0] = ConfigRetryLevel::None;
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::MagicConfigContents:
		cache_process_magic_config(data, msg_size);
		m_config_retry[1] = ConfigRetryLevel::None;
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::SkillConfigContents:
		hb::client::cache_process_skill_config(this, data, msg_size);
		m_config_retry[2] = ConfigRetryLevel::None;
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::NpcConfigContents:
		cache_process_npc_config(data, msg_size);
		m_config_retry[3] = ConfigRetryLevel::None;
		hb::client::check_configs_ready_and_enter_game(this);
		break;
	case MsgId::MapConfigContents:
		cache_process_map_config(data, msg_size);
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

void CGame::add_event_list(const char* txt, char color, bool dup_allow)
{
	event_list_manager::get().add_event(txt, color, dup_allow);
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

/// <summary>Applies the item-list reply: rebuilds the pack and bank lists, the equipped slots, the angelic pendant stats, and the magic and skill mastery.</summary>
/// <tags>inventory, bank, mastery, angelic pendant, login, item list</tags>
/// <remarks>The layout is the header, item_count entries, the bank header, bank_item_count entries and the mastery data. A message too short for it, or with more items than the lists hold, is ignored before any of it applies.</remarks>
void CGame::init_item_list(char* packet_data, uint32_t msg_size)
{
	int angel_value = 0;
	uint16_t total_items = 0;

	const auto* header = hb::net::PacketCast<hb::net::PacketResponseItemListHeader>(packet_data, msg_size);
	if (!header) return;
	total_items = header->item_count;

	const std::size_t bank_offset = sizeof(hb::net::PacketResponseItemListHeader)
		+ std::size_t{total_items} * sizeof(hb::net::PacketItemListEntry);
	if (total_items > hb::shared::limits::MaxItems || msg_size < bank_offset) return;
	const auto* bank_check = hb::net::PacketCast<hb::net::PacketResponseBankItemListHeader>(packet_data + bank_offset, msg_size - bank_offset);
	if (!bank_check || bank_check->bank_item_count > hb::shared::limits::MaxBankItems) return;
	const std::size_t mastery_offset = bank_offset + sizeof(hb::net::PacketResponseBankItemListHeader)
		+ std::size_t{bank_check->bank_item_count} * sizeof(hb::net::PacketBankListEntry);
	if (msg_size < mastery_offset + sizeof(hb::net::PacketResponseMasteryData)) return;

	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
		m_item_order[i] = -1;

	for (int i = 0; i < DEF_MAXITEMEQUIPPOS; i++)
		m_item_equipment_status[i] = -1;

	inventory_manager::get().unlock_all();

	for (int i = 0; i < hb::shared::limits::MaxItems; i++)
		if (m_player->m_item_list[i] != 0)
		{
			m_player->m_item_list[i].reset();
		}

	for (int i = 0; i < hb::shared::limits::MaxBankItems; i++)
		if (m_player->m_bank_list[i] != 0)
		{
			m_player->m_bank_list[i].reset();
		}

	const auto* itemEntries = reinterpret_cast<const hb::net::PacketItemListEntry*>(header + 1);
	for (int i = 0; i < total_items; i++)
	{
		const auto& entry = itemEntries[i];
		m_player->m_item_list[i] = std::make_unique<CItem>();
		m_player->m_item_list[i]->m_id_num = entry.item.item_id;
		m_player->m_item_list[i]->m_instance.count = entry.item.count;
		m_player->m_item_list[i]->m_x = 40;
		m_player->m_item_list[i]->m_y = 30;
		if (entry.is_equipped == 0) m_is_item_equipped[i] = false;
		else m_is_item_equipped[i] = true;
		CItem* cfg = get_item_config(entry.item.item_id);
		if (m_is_item_equipped[i] == true && cfg)
		{
			m_item_equipment_status[cfg->m_equip_pos] = i;
		}
		m_player->m_item_list[i]->m_instance.cur_durability = entry.item.cur_durability;
		m_player->m_item_list[i]->m_instance.item_color = entry.item.item_color;
		m_player->m_item_list[i]->m_instance.special_effect_value1 = entry.item.special_effect_value1;
		m_player->m_item_list[i]->m_instance.special_effect_value2 = entry.item.special_effect_value2;
		m_player->m_item_list[i]->load_attributes_from(entry.item);
		m_item_order[i] = i;
		// An equipped angelic pendant adds its enchant bonus to its stat
		if (cfg && (cfg->get_item_type() == hb::shared::item::item_type::equipment)
			&& (m_is_item_equipped[i] == true)
			&& (cfg->get_equip_pos() >= EquipPos::LeftFinger))
		{
			angel_value = m_player->m_item_list[i]->m_instance.enchant_bonus;
			if (m_player->m_item_list[i]->m_id_num == hb::shared::item::ItemId::AngelicPendantSTR)
				m_player->m_angelic_str = 1 + angel_value;
			else if (m_player->m_item_list[i]->m_id_num == hb::shared::item::ItemId::AngelicPendantDEX)
				m_player->m_angelic_dex = 1 + angel_value;
			else if (m_player->m_item_list[i]->m_id_num == hb::shared::item::ItemId::AngelicPendantINT)
				m_player->m_angelic_int = 1 + angel_value;
			else if (m_player->m_item_list[i]->m_id_num == hb::shared::item::ItemId::AngelicPendantMAG)
				m_player->m_angelic_mag = 1 + angel_value;
		}
	}

	const auto* bank_header = reinterpret_cast<const hb::net::PacketResponseBankItemListHeader*>(itemEntries + total_items);
	total_items = bank_header->bank_item_count;

	for (int i = 0; i < hb::shared::limits::MaxBankItems; i++)
		if (m_player->m_bank_list[i] != 0)
		{
			m_player->m_bank_list[i].reset();
		}

	const auto* bankEntries = reinterpret_cast<const hb::net::PacketBankListEntry*>(bank_header + 1);
	for (int i = 0; i < total_items; i++)
	{
		const auto& entry = bankEntries[i];
		m_player->m_bank_list[i] = std::make_unique<CItem>();
		m_player->m_bank_list[i]->m_id_num = entry.item.item_id;
		m_player->m_bank_list[i]->m_instance.count = entry.item.count;
		m_player->m_bank_list[i]->m_x = 40;
		m_player->m_bank_list[i]->m_y = 30;
		m_player->m_bank_list[i]->m_instance.cur_durability = entry.item.cur_durability;
		m_player->m_bank_list[i]->m_instance.item_color = entry.item.item_color;
		m_player->m_bank_list[i]->m_instance.special_effect_value1 = entry.item.special_effect_value1;
		m_player->m_bank_list[i]->m_instance.special_effect_value2 = entry.item.special_effect_value2;
		m_player->m_bank_list[i]->load_attributes_from(entry.item);
	}

	const auto* mastery = reinterpret_cast<const hb::net::PacketResponseMasteryData*>(bankEntries + total_items);

	for (int i = 0; i < hb::shared::limits::MaxMagicType; i++)
		m_player->m_magic_mastery[i] = mastery->magic_mastery[i];

	for (int i = 0; i < hb::shared::limits::MaxSkillType; i++)
	{
		m_player->m_skill_mastery[i] = static_cast<unsigned char>(mastery->skill_mastery[i]);
		if (m_skill_cfg_list[i] != 0)
			m_skill_cfg_list[i]->m_level = static_cast<int>(mastery->skill_mastery[i]);
	}

	int nItems = 0, nBank = 0, nMagic = 0, nSkills = 0;
	for (int i = 0; i < hb::shared::limits::MaxItems; i++) if (m_player->m_item_list[i]) nItems++;
	for (int i = 0; i < hb::shared::limits::MaxBankItems; i++) if (m_player->m_bank_list[i]) nBank++;
	for (int i = 0; i < hb::shared::limits::MaxMagicType; i++) if (m_player->m_magic_mastery[i] != 0) nMagic++;
	for (int i = 0; i < hb::shared::limits::MaxSkillType; i++) if (m_player->m_skill_mastery[i] != 0) nSkills++;
}


/// <summary>Asks the server for the crusade structure map of a map; only mode 3 sends, the wire request has no mode.</summary>
/// <tags>crusade, map status, structures, request</tags>
void CGame::request_map_status(const char* map_name, int mode)
{
	if (mode != 3) return;

	auto pkt = hb::net::make_common_request<hb::net::PacketRequestCrusadeMap>(CommonType::RequestMapStatus);
	std::snprintf(pkt.map_name, sizeof(pkt.map_name), "%s", map_name);
	send_game_packet(pkt);
}

namespace
{
	// The text buttons of the old Button sheet, by frame: their label and whether the frame is the hover state.
	// Size comes from button_frame::rect_of (74x20 small, 176x24 wide).
	struct baked_button
	{
		const char* label = nullptr;   // nullptr = not a text button (cards, plates, boxes)
		bool hover = false;
	};

	constexpr int baked_frame_count = 78;

	constexpr std::array<baked_button, baked_frame_count> baked_buttons = []
	{
		struct entry
		{
			int frame;
			baked_button button;
		};
		constexpr entry list[] = {
			{0, {"Ok", false}}, {1, {"Ok", true}}, {2, {"No", false}}, {3, {"No", true}},
			{4, {"Quest", false}}, {5, {"Quest", true}}, {6, {"Continue", false}}, {7, {"Continue", true}},
			{8, {"Log Out", false}}, {9, {"Log Out", true}}, {10, {"Level Set.", false}}, {11, {"Level Set.", true}},
			{12, {"I Agree", false}}, {13, {"I Agree", true}}, {14, {"Disagree", false}}, {15, {"Disagree", true}},
			{16, {"Cancel", false}}, {17, {"Cancel", true}}, {18, {"Yes", false}}, {19, {"Yes", true}},
			{20, {"Change", false}}, {21, {"Change", true}}, {22, {"Connect", false}}, {23, {"Connect", true}},
			{24, {"Create", false}}, {25, {"Create", true}}, {26, {"Clear", false}}, {27, {"Clear", true}},
			{28, {"Reset", false}}, {29, {"Reset", true}}, {30, {"Purchase", false}}, {31, {"Purchase", true}},
			{32, {"Accept", false}}, {33, {"Accept", true}}, {34, {"Reject", false}}, {35, {"Reject", true}},
			{36, {"Restart", false}}, {37, {"Restart", true}}, {38, {"Sell", false}}, {39, {"Sell", true}},
			{40, {"Decline", false}}, {41, {"Decline", true}}, {42, {"Repair", false}}, {43, {"Repair", true}},
			{44, {"Party", false}}, {45, {"Party", true}}, {46, {"Upgrade", false}}, {47, {"Upgrade", true}},
			{48, {"Alchemy", false}}, {49, {"Alchemy", true}},
			{51, {"Start", false}}, {52, {"Create New Character", false}}, {53, {"Delete Character", false}},
			{54, {"Change Password", false}}, {55, {"Log Out", false}},
			{56, {"Start", true}}, {57, {"Create New Character", true}}, {58, {"Delete Character", true}},
			{59, {"Change Password", true}}, {60, {"Log Out", true}},
			{63, {"Master", false}}, {64, {"Master", true}}, {65, {"Magician", false}}, {66, {"Magician", true}},
			{67, {"Warrior", false}}, {68, {"Warrior", true}},
			{70, {"General", false}}, {71, {"General", true}}, {72, {"Graphics", false}}, {73, {"Graphics", true}},
			{74, {"Audio", false}}, {75, {"System", false}}, {76, {"Audio", true}}, {77, {"System", true}},
		};
		std::array<baked_button, baked_frame_count> table{};
		for (const entry& e : list)
			table[e.frame] = e.button;
		return table;
	}();

	const baked_button* baked_button_of(int frame)
	{
		if (frame < 0 || frame >= baked_frame_count || !baked_buttons[frame].label)
			return nullptr;
		return &baked_buttons[frame];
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

/// <summary>Draws a baked text button of the old Button sheet at (sX, sY) in the old frame's own place and size.</summary>
/// <tags>button, ui, kit, hit test</tags>
/// <remarks>The frame's offset positions the wide buttons, so the drawn button is exactly the area callers hit-test.</remarks>
void CGame::draw_text_button(int sX, int sY, int frame, bool is_trans)
{
	const hb::client::button_frame::rect r = hb::client::button_frame::rect_of(frame);
	draw_text_button_in(frame, {sX + r.pivotX, sY + r.pivotY, r.width, r.height}, is_trans);
}

void CGame::draw_text_button_in(int frame, const hb::client::kit_rect& r, bool is_trans)
{
	const baked_button* baked = baked_button_of(frame);
	if (!baked)
		return;
	const hb::client::panel_kit& kit = get_panel_kit();
	const auto layout = hb::client::button_frame::rect_of(frame).width >= 176 ? hb::client::button_layout::wide
		: hb::client::button_layout::small;
	// Dialog transparency draws each kit layer at 0.25, so overlaps compound (accepted, HH-0062 review)
	kit.button(kit.style_of(layout), baked->label, r, baked->hover, hb::client::dialog_alpha(is_trans));
}

void CGame::draw_new_dialog_box(char type, int sX, int sY, int frame, bool is_no_color_key, bool is_trans)
{
	if (m_sprite[type] == 0) return;
	if (is_no_color_key == false)
	{
		if (is_trans == true)
			m_sprite[type]->draw(sX, sY, frame, hb::shared::sprite::DrawParams::alpha_blend(0.25f));
		else m_sprite[type]->draw(sX, sY, frame);
	}
	else m_sprite[type]->draw(sX, sY, frame, hb::shared::sprite::DrawParams::no_color_key());
}

void CGame::meteor_strike_coming(int code)
{
	switch (code) {
	case 1: //
		set_top_msg(m_game_msg_list[0].c_str(), 5);
		break;
	case 2: //
		set_top_msg(m_game_msg_list[10].c_str(), 10);
		break;
	case 3: //
		set_top_msg(m_game_msg_list[91].c_str(), 5);
		break;
	case 4: //
		set_top_msg(m_game_msg_list[11].c_str(), 10);
		break;
	}
}

void CGame::set_top_msg(const char* string, unsigned char last_sec)
{
	on_game()->m_top_msg = string;

	on_game()->m_top_msg_last_sec = last_sec;
	on_game()->m_top_msg_time = GameClock::get_time_ms();
}

void CGame::cannot_construct(int code)
{
	std::string G_cTxt;
	switch (code) {
	case 1: //
		set_top_msg(m_game_msg_list[18].c_str(), 5);
		break;

	case 2: //
		G_cTxt = std::format("{} XY({}, {})", m_game_msg_list[19], m_player->m_construct_loc_x, m_player->m_construct_loc_y);
		set_top_msg(G_cTxt.c_str(), 5);
		break;

	case 3: //
		set_top_msg(m_game_msg_list[20].c_str(), 5);
		break;
	case 4: //
		set_top_msg(m_game_msg_list[20].c_str(), 5);
		break;

	}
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


void CGame::crusade_contribution_result(int war_contribution)
{
	get_dialog_box_manager().disable_dialog_box(DialogBoxId::Text);
	for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
	{
		on_game()->m_msg_text_list[i].clear();
	}
	if (war_contribution > 0)
	{
		audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
		audio_manager::get().play_game_sound(sound_type::character, 21, 0, 0);
		audio_manager::get().play_game_sound(sound_type::character, 22, 0, 0);
		on_game()->m_msg_text_list[0] = m_game_msg_list[22]; // Congratulations! Your nation
		on_game()->m_msg_text_list[1] = m_game_msg_list[23]; // was victory in the battle!
		on_game()->m_msg_text_list[2] = " ";
		on_game()->m_msg_text_list[3] = m_game_msg_list[24]; // As a victorious citizen
		on_game()->m_msg_text_list[4] = m_game_msg_list[25]; // You will receive
		on_game()->m_msg_text_list[5] = m_game_msg_list[26]; // a prize
		on_game()->m_msg_text_list[6] = " ";
		on_game()->m_msg_text_list[7] = m_game_msg_list[27]; // Experience point of the battle contribution:
		on_game()->m_msg_text_list[8] = std::format("+{} exp Points!", war_contribution);
		for (int i = 9; i < 18; i++)
			on_game()->m_msg_text_list[i] = " ";

	}
	else if (war_contribution < 0)
	{
		audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
		audio_manager::get().play_game_sound(sound_type::character, 12, 0, 0);
		audio_manager::get().play_game_sound(sound_type::character, 13, 0, 0);
		on_game()->m_msg_text_list[0] = m_game_msg_list[28]; // Unfortunately! Your country
		on_game()->m_msg_text_list[1] = m_game_msg_list[29]; // have lost the all out war.
		on_game()->m_msg_text_list[2] = " ";
		on_game()->m_msg_text_list[3] = m_game_msg_list[30]; // As a losser citizen;
		on_game()->m_msg_text_list[4] = m_game_msg_list[31]; // the prize that accomplishes
		on_game()->m_msg_text_list[5] = m_game_msg_list[32]; // will not be given.
		on_game()->m_msg_text_list[6] = " ";
		on_game()->m_msg_text_list[7] = m_game_msg_list[33]; // I hope you to win
		on_game()->m_msg_text_list[8] = m_game_msg_list[34]; // in the next battle
		for (int i = 9; i < 18; i++)
			on_game()->m_msg_text_list[i] = " ";
	}
	else if (war_contribution == 0)
	{
		audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
		on_game()->m_msg_text_list[0] = m_game_msg_list[50]; // The battle that you have participated
		on_game()->m_msg_text_list[1] = m_game_msg_list[51]; // is already finished;
		on_game()->m_msg_text_list[2] = m_game_msg_list[52]; //
		on_game()->m_msg_text_list[3] = " ";
		on_game()->m_msg_text_list[4] = m_game_msg_list[53]; // You must connect after finishing
		on_game()->m_msg_text_list[5] = m_game_msg_list[54]; // the previous and before starting
		on_game()->m_msg_text_list[6] = m_game_msg_list[55]; // the next battle so you can receive
		on_game()->m_msg_text_list[7] = m_game_msg_list[56]; // the prize
		for (int i = 8; i < 18; i++)
			on_game()->m_msg_text_list[i] = " ";
	}
	get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 0, 0, 0);
}

void CGame::crusade_war_result(int winner_side)
{
	int player_side = 0;
	get_dialog_box_manager().disable_dialog_box(DialogBoxId::Text);
	for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
	{
		on_game()->m_msg_text_list[i].clear();
	}
	if (m_player->m_citizen == false) player_side = 0;
	else if (m_player->m_aresden == true) player_side = 1;
	else if (m_player->m_aresden == false) player_side = 2;
	if (player_side == 0)
	{
		switch (winner_side) {
		case 0:
			audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			on_game()->m_msg_text_list[0] = m_game_msg_list[35]; // All out war finished!
			on_game()->m_msg_text_list[1] = m_game_msg_list[36]; // There was a draw in the
			on_game()->m_msg_text_list[2] = m_game_msg_list[37]; // battle
			on_game()->m_msg_text_list[3] = " ";
			break;
		case 1:
			audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			on_game()->m_msg_text_list[0] = m_game_msg_list[35]; // All out war finished!
			on_game()->m_msg_text_list[1] = m_game_msg_list[38]; // Aresden was victorious
			on_game()->m_msg_text_list[2] = m_game_msg_list[39]; // and put an end to the war
			on_game()->m_msg_text_list[3] = " ";
			break;
		case 2:
			audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			on_game()->m_msg_text_list[0] = m_game_msg_list[35]; // All out war finished!
			on_game()->m_msg_text_list[1] = m_game_msg_list[40]; // Elvine was victorious
			on_game()->m_msg_text_list[2] = m_game_msg_list[41]; // and put an end to the war
			on_game()->m_msg_text_list[3] = " ";
			break;
		}
		for (int i = 4; i < 18; i++)
			on_game()->m_msg_text_list[i] = " ";
	}
	else
	{
		if (winner_side == 0)
		{
			audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			on_game()->m_msg_text_list[0] = m_game_msg_list[35]; // All out war finished!
			on_game()->m_msg_text_list[1] = m_game_msg_list[36]; // There was a draw in the
			on_game()->m_msg_text_list[2] = m_game_msg_list[37]; // battle
			on_game()->m_msg_text_list[3] = " ";
			for (int i = 4; i < 18; i++)
				on_game()->m_msg_text_list[i] = " ";
		}
		else
		{
			if (winner_side == player_side)
			{
				audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
				audio_manager::get().play_game_sound(sound_type::character, 21, 0, 0);
				audio_manager::get().play_game_sound(sound_type::character, 22, 0, 0);
				switch (winner_side) {
				case 1:
					on_game()->m_msg_text_list[0] = m_game_msg_list[35]; // All out war finished!;
					on_game()->m_msg_text_list[1] = m_game_msg_list[38]; // Aresden was victorious;
					on_game()->m_msg_text_list[2] = m_game_msg_list[39]; // and put an end to the war
					on_game()->m_msg_text_list[3] = " ";
					on_game()->m_msg_text_list[4] = m_game_msg_list[42]; // Congratulations!
					on_game()->m_msg_text_list[5] = m_game_msg_list[43]; // As a victorious citizen
					on_game()->m_msg_text_list[6] = m_game_msg_list[44]; // You will receive
					on_game()->m_msg_text_list[7] = m_game_msg_list[45]; // a prize
					break;
				case 2:
					on_game()->m_msg_text_list[0] = m_game_msg_list[35]; // All out war finished!
					on_game()->m_msg_text_list[1] = m_game_msg_list[40]; // Elvine was victorious
					on_game()->m_msg_text_list[2] = m_game_msg_list[41]; // and put an end to the war
					on_game()->m_msg_text_list[3] = " ";
					on_game()->m_msg_text_list[4] = m_game_msg_list[42]; // Congratulations!
					on_game()->m_msg_text_list[5] = m_game_msg_list[43]; // As a victorious citizen
					on_game()->m_msg_text_list[6] = m_game_msg_list[44]; // You will receive
					on_game()->m_msg_text_list[7] = m_game_msg_list[45]; // a prize
					break;
				}
				for (int i = 8; i < 18; i++)
					on_game()->m_msg_text_list[i] = " ";
			}
			else if (winner_side != player_side)
			{
				audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
				audio_manager::get().play_game_sound(sound_type::character, 12, 0, 0);
				audio_manager::get().play_game_sound(sound_type::character, 13, 0, 0);
				switch (winner_side) {
				case 1:
					on_game()->m_msg_text_list[0] = m_game_msg_list[35]; // All out war finished!
					on_game()->m_msg_text_list[1] = m_game_msg_list[38]; // Aresden was victorious;
					on_game()->m_msg_text_list[2] = m_game_msg_list[39]; // and put an end to the war
					on_game()->m_msg_text_list[3] = " ";
					on_game()->m_msg_text_list[4] = m_game_msg_list[46]; // Unfortunately,
					on_game()->m_msg_text_list[5] = m_game_msg_list[47]; // As a losser citizen
					on_game()->m_msg_text_list[6] = m_game_msg_list[48]; // the prize that accomplishes
					on_game()->m_msg_text_list[7] = m_game_msg_list[49]; // will not be given.
					break;
				case 2:
					on_game()->m_msg_text_list[0] = m_game_msg_list[35]; // All out war finished!
					on_game()->m_msg_text_list[1] = m_game_msg_list[40]; // Elvine was victorious
					on_game()->m_msg_text_list[2] = m_game_msg_list[41]; // and put an end to the war
					on_game()->m_msg_text_list[3] = " ";
					on_game()->m_msg_text_list[4] = m_game_msg_list[46]; // Unfortunately,
					on_game()->m_msg_text_list[5] = m_game_msg_list[47]; // As a losser citizen
					on_game()->m_msg_text_list[6] = m_game_msg_list[48]; // the prize that accomplishes
					on_game()->m_msg_text_list[7] = m_game_msg_list[49]; // will not be given.
					break;
				}
				for (int i = 8; i < 18; i++)
					on_game()->m_msg_text_list[i] = " ";
			}
		}
	}
	get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 0, 0, 0);
	get_dialog_box_manager().disable_crusade_dialogs();
}



bool CGame::item_drop_history(short item_id)
{
	bool flag = false;
	if (m_item_drop_cnt == 0)
	{
		m_item_drop_id[m_item_drop_cnt] = item_id;
		m_item_drop_cnt++;
		return true;
	}
	if ((1 <= m_item_drop_cnt) && (20 >= m_item_drop_cnt))
	{
		for (int i = 0; i < m_item_drop_cnt; i++)
		{
			if (m_item_drop_id[i] == item_id)
			{
				flag = true;
				break;
			}
		}
		if (flag)
		{
			if (m_item_drop)
				return false;
			else
				return true;
		}

		if (20 < m_item_drop_cnt)
		{
			for (int i = 0; i < m_item_drop_cnt; i++)
				m_item_drop_id[i - 1] = item_id;
			m_item_drop_id[20] = item_id;
			m_item_drop_cnt = 21;
		}
		else
		{
			m_item_drop_id[m_item_drop_cnt] = item_id;
			m_item_drop_cnt++;
		}
	}
	return true;
}

CItem* CGame::get_item_config(int item_id) const
{
	if (item_id <= 0 || item_id >= 5000) return nullptr;
	return m_item_config_list[item_id].get();
}

/// <summary>Returns the atlas sprite and frame that draw an item's display id in the equip, ground or pack atlas; a null sprite when the id is unmapped.</summary>
/// <tags>item sprites, atlas, equipment, display id</tags>
item_draw_ref CGame::get_item_draw(int16_t display_id, int atlas_type, bool is_female)
{
	if (display_id >= 0)
	{
		const auto* entry = item_sprite_manager::get().find(display_id);
		if (entry != nullptr)
		{
			auto* atlas_spr = m_item_sprites.get(static_cast<size_t>(atlas_type));
			if (atlas_spr != nullptr)
			{
				int16_t frame = 0;
				if (entry->is_equippable)
				{
					const auto& gd = is_female ? entry->female : entry->male;
					switch (atlas_type)
					{
					case item_atlas::equip:  frame = gd.equip_frame;  break;
					case item_atlas::ground: frame = gd.ground_frame; break;
					case item_atlas::pack:   frame = gd.pack_frame;   break;
					}
				}
				else
				{
					// Non-equippable items (accessories, potions, etc.) have no equip
					// sprite — redirect equip requests to the pack atlas instead.
					if (atlas_type == item_atlas::equip)
						atlas_spr = m_item_sprites.get(static_cast<size_t>(item_atlas::pack));

					switch (atlas_type)
					{
					case item_atlas::ground: frame = entry->ground_frame;    break;
					default:                 frame = entry->inventory_frame; break;
					}
				}
				item_draw_ref ref;
				ref.sprite = atlas_spr;
				ref.frame = frame;
				return ref;
			}
		}
	}

	hb::logger::warn("get_item_draw: unmapped display_id={} atlas_type={}", display_id, atlas_type);
	item_draw_ref ref;
	ref.sprite = hb::shared::sprite::GetNullSprite();
	ref.frame = 0;
	return ref;
}

short CGame::find_item_id_by_name(const char* item_name)
{
	if (item_name == nullptr) return 0;
	for (int i = 1; i < 5000; i++) {
		if (m_item_config_list[i] != nullptr &&
			std::strncmp(m_item_config_list[i]->m_name, item_name, hb::shared::limits::ItemNameLen - 1) == 0) {
			return static_cast<short>(i);
		}
	}
	return 0; // Not found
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


/// <summary>Handles the bank retrieve reply: moves the taken item from the bank to the pack, tells the server its pack position, and compacts the bank list.</summary>
/// <tags>bank, retrieve item, inventory, stackable</tags>
/// <remarks>A stackable item whose pack slot is already occupied is only removed from the bank. The bank dialog returns to its list mode.</remarks>
void CGame::retrieve_item_handler(char* data, uint32_t msg_size)
{
	std::string txt;

	char bank_item_index, item_index;
	int j;
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, msg_size);
	if (!header) return;
	if (header->msg_type != MsgType::Reject)
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseRetrieveItem>(data, msg_size);
		if (!pkt) return;
		bank_item_index = static_cast<char>(pkt->bank_index);
		item_index = static_cast<char>(pkt->item_index);

		if (m_player->m_bank_list[bank_item_index] != 0) {
			auto itemInfo = item_name_formatter::get().format(m_player->m_bank_list[bank_item_index].get());

			txt = std::format(RETIEVE_ITEM_HANDLER4, itemInfo.name.c_str());//""You took out %s."
			add_event_list(txt.c_str(), 10);

			CItem* cfg_bank = get_item_config(m_player->m_bank_list[bank_item_index]->m_id_num);
			bool stackable = cfg_bank && (cfg_bank->is_stackable());

			if (stackable && m_player->m_item_list[item_index] != 0)
			{
				m_player->m_bank_list[bank_item_index].reset();
			}
			else
			{
				if (m_player->m_item_list[item_index] != 0) return;
				short nX = 40;
				short nY = 30;
				NetworkMessageHandlers::find_free_inventory_spot(this, m_player->m_bank_list[bank_item_index]->m_id_num, nX, nY);
				m_player->m_item_list[item_index] = std::move(m_player->m_bank_list[bank_item_index]);
				m_player->m_item_list[item_index]->m_x = nX;
				m_player->m_item_list[item_index]->m_y = nY;
				{
			hb::net::PacketRequestSetItemPos req{};
			req.header.msg_id = MsgId::RequestSetItemPos;
			req.header.msg_type = 0;
			req.dir = static_cast<uint8_t>(item_index);
			req.x = static_cast<int16_t>(nX);
			req.y = static_cast<int16_t>(nY);
			send_game_packet(req, false);
		}

				for (j = 0; j < hb::shared::limits::MaxItems; j++)
					if (m_item_order[j] == -1)
					{
						m_item_order[j] = item_index;
						break;
					}
				m_is_item_equipped[item_index] = false;
				inventory_manager::get().unlock_item(item_index);
			}
			for (j = 0; j <= hb::shared::limits::MaxBankItems - 2; j++)
			{
				if ((m_player->m_bank_list[j + 1] != 0) && (m_player->m_bank_list[j] == 0))
				{
					m_player->m_bank_list[j] = std::move(m_player->m_bank_list[j + 1]);
				}
			}
		}
	}
	get_dialog_box_manager().get_dialog_as<DialogBox_Bank>(DialogBoxId::Bank)->m_mode = DialogBox_Bank::mode::list;
}

/// <summary>Draws the client version text at the visible screen's bottom-left corner.</summary>
/// <tags>version, hud, screen extent</tags>
/// <remarks>Anchored to the visible screen, not the logical canvas, so it stays at the left edge whatever the window's resolution or aspect.</remarks>
void CGame::draw_version()
{
	const std::string text = std::format("client {}", hb::shared::version::version_string(hb::shared::version::component::client));
	const hb::shared::render::screen_extent extent = m_Renderer->get_screen_extent();
	const int x = static_cast<int>(extent.x) + 12;
	const int y = static_cast<int>(extent.y + extent.height) - 12 - 14;
	hb::shared::text::draw_text(GameFont::Default, x, y, text.c_str(), hb::shared::text::TextStyle::with_shadow(GameColors::UIDisabled).with_alpha(0.8f));
}


namespace
{

#ifdef DEF_CLAUDE_TESTING
	/// <summary>Returns the journal's name for a motion reply code.</summary>
	const char* motion_reply_kind(uint16_t response)
	{
		switch (response)
		{
		case Confirm::MotionConfirm: return "confirm";
		case Confirm::MotionReject: return "reject";
		case Confirm::MoveConfirm: return "move_confirm";
		default: return "other";
		}
	}

	/// <summary>Journals a reconcile: a matched reject put the local player from its predicted tile on the server's.</summary>
	/// <tags>journal, reconcile, reject, prediction</tags>
	/// <remarks>HH-0134. Records how the player was drawn there (mode; offset_x/y = the drawn position from the server tile's centre, in px; tiles = that distance) and what the walk does next (then; retries = re-path or wait follow-ups since the last confirm).</remarks>
	void journal_reconcile(short predicted_x, short predicted_y, short server_x, short server_y, uint8_t reason,
		hb::client::action::correction::type mode, float offset_x, float offset_y, hb::client::action::follow_up::type then,
		uint32_t wait_ms, uint8_t retries)
	{
		hb::client::journal_record(hb::client::journal_channel::state_player, "reconcile", [&](hb::client::journal_fields& fields)
		{
			fields.add("mode", hb::client::action::to_string(mode))
				.add("reason", hb::shared::action::to_string(static_cast<motion_reject::type>(reason)))
				.add("from_x", predicted_x).add("from_y", predicted_y).add("to_x", server_x).add("to_y", server_y)
				.add("offset_x", offset_x).add("offset_y", offset_y)
				.add("tiles", hb::client::action::correction_tiles(offset_x, offset_y))
				.add("then", hb::client::action::to_string(then)).add("wait_ms", wait_ms).add("retries", retries);
		});
	}
#endif

	/// <summary>Plays the 3.82 MoveReject sound of a refused step, one for male and one for female characters.</summary>
	void play_bump_sound(short player_type)
	{
		switch (player_type)
		{
		case 1:
		case 2:
		case 3:
			audio_manager::get().play_game_sound(sound_type::character, 12, 0);
			break;
		case 4:
		case 5:
		case 6:
			audio_manager::get().play_game_sound(sound_type::character, 13, 0);
			break;
		}
	}

}

/// <summary>Handles the server's reply to a motion request: a confirm retires it, a reject puts the player back on the server's tile, and a move confirm applies the new map-data window and the player's hp and stamina.</summary>
/// <tags>motion, reject, reconcile, move confirm, prediction, stale reply</tags>
/// <remarks>Every motion reply opens with its request's seq (PacketResponseMotionConfirm is that common prefix); a reply shorter than its struct is ignored. A stale reject is retired without moving the player (HH-0243).</remarks>
void CGame::motion_response_handler(char* packet_data, std::size_t msg_size)
{
	const auto* reply = hb::net::PacketCast<hb::net::PacketResponseMotionConfirm>(packet_data, msg_size);
	if (!reply) return;
	const uint16_t response = reply->header.msg_type;
	hb::client::action::action_controller& controller = m_player->m_Controller.action();
#ifdef DEF_CLAUDE_TESTING
	// Before the returns below, so a reply the client ignores is still on record (stale or ignored).
	hb::client::journal_record(hb::client::journal_channel::state_player, "motion_reply", [&](hb::client::journal_fields& fields)
	{
		const bool stale = !controller.is_in_flight(reply->seq);
		fields.add("kind", motion_reply_kind(response)).add("msg_type", response).add("seq", reply->seq)
			.add("in_flight_before", controller.in_flight()).add("stale", stale)
			.add("ignored", response == Confirm::MotionReject && (stale || m_player->m_hp <= 0));
		if (response == Confirm::MoveConfirm)
		{
			const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseMotionMoveConfirm>(packet_data, msg_size);
			if (pkt != nullptr)
			{
				fields.add("view_x", pkt->x).add("view_y", pkt->y).add("dir", pkt->dir);
			}
		}
		else if (response == Confirm::MotionReject)
		{
			const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseMotionReject>(packet_data, msg_size);
			if (pkt != nullptr)
			{
				fields.add("x", pkt->x).add("y", pkt->y).add("dir", pkt->dir)
					.add("reason", hb::shared::action::to_string(static_cast<motion_reject::type>(pkt->reason))).add("wait_ms", pkt->wait_ms);
			}
		}
	});
#endif

	switch (response) {
	case Confirm::MotionConfirm:
		controller.on_confirm(reply->seq);
		break;

	case Confirm::MotionReject:
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseMotionReject>(packet_data, msg_size);
		if (!pkt) return;
		// Stale: the answer to a request already given up (sent before an earlier reject or a teleport). The
		// earlier reject has placed the player; this one must not move it again. Retired before the HP check, so a
		// reject always drains its request (HH-0243).
		const std::optional<hb::client::action::in_flight_request> rejected = controller.retire(pkt->seq);
		if (!rejected) return;
		if (m_player->m_hp <= 0) return; // dead: the request is cleared, the player is not moved
		namespace action = hb::client::action;

		// The drawn position, from the server tile's centre: the predicted tile plus its slide at the map's frame time
		// (as set_owner carries a slide), read before set_owner moves the player and resets the vacated tile's slide.
		const uint32_t frame_time = m_map_data->m_frame_time;
		const short predicted_x = m_player->m_player_x;
		const short predicted_y = m_player->m_player_y;
		float offset_x = static_cast<float>((predicted_x - pkt->x) * 32);
		float offset_y = static_cast<float>((predicted_y - pkt->y) * 32);
		const int cell_x = predicted_x - m_map_data->m_pivot_x;
		const int cell_y = predicted_y - m_map_data->m_pivot_y;
		if (cell_x >= 0 && cell_x < MapDataSizeX && cell_y >= 0 && cell_y < MapDataSizeY)
		{
			EntityMotion slide = m_map_data->m_data[cell_x][cell_y].m_motion;
			slide.update(frame_time);
			offset_x += slide.m_current_offset_x;
			offset_y += slide.m_current_offset_y;
		}
		const action::correction::type mode = action::correction_for(predicted_x == pkt->x && predicted_y == pkt->y,
			offset_x, offset_y);
		action::reject_plan plan = action::plan_reject(pkt->reason, pkt->wait_ms);
		if (plan.then != action::follow_up::stop && !controller.use_retry())
		{
			plan.then = action::follow_up::stop;
		}
#ifdef DEF_CLAUDE_TESTING
		journal_reconcile(predicted_x, predicted_y, pkt->x, pkt->y, pkt->reason, mode, offset_x, offset_y, plan.then,
			plan.wait_ms, controller.retries());
#endif

		m_player->m_player_x = pkt->x;
		m_player->m_player_y = pkt->y;
		if (pkt->dir >= 1 && pkt->dir <= 8)
		{
			m_player->m_player_dir = static_cast<direction>(pkt->dir); // the server's facing
		}
		// Re-path and wait keep the command and destination: the walk goes on from the server tile once the lock ends.
		if (plan.then == action::follow_up::stop)
		{
			m_player->m_Controller.set_command(Type::stop);
			m_player->m_Controller.set_destination(m_player->m_player_x, m_player->m_player_y);
			controller.reset_retries();
		}
		// The server follows a blocked step with a NullAction broadcast carrying the player's appearance and status.
		const bool placed = m_map_data->set_owner(m_player->m_player_object_id, m_player->m_player_x, m_player->m_player_y, m_player->m_player_type, m_player->m_player_dir,
			m_player->m_playerAppearance,
			m_player->m_playerStatus, m_player->m_player_name,
			Type::stop, 0, 0, 0,
			0, plan.bump ? 7 : 0);
		// The camera follows the player's slide every frame (Screen_OnGame), so a glide moves it smoothly too. none: the
		// predicted tile is the server's and its own slide ends there.
		if (placed && mode != action::correction::none)
		{
			EntityMotion& motion = m_map_data->m_data[pkt->x - m_map_data->m_pivot_x][pkt->y - m_map_data->m_pivot_y].m_motion;
			if (mode == action::correction::glide)
			{
				motion.glide_from(offset_x, offset_y, frame_time, action::glide_ms);
			}
			else
			{
				motion.bump();
			}
		}
		controller.on_reject(GameClock::get_time_ms(), plan.wait_ms);
		on_game()->m_is_get_pointing_mode = false;
		if (plan.bump)
		{
			// The refused tile, which the path finder steers around on the next step.
			m_player->m_Controller.set_prev_move(rejected->to_x, rejected->to_y);
			m_player->m_Controller.set_prev_move_blocked(true);
			play_bump_sound(m_player->m_player_type);
		}
		break;
	}

	case Confirm::MoveConfirm:
	{
		const auto* pkt = hb::net::PacketCast<hb::net::PacketResponseMotionMoveConfirm>(packet_data, msg_size);
		if (!pkt) return;
		// The map data follows the struct: a reply whose block does not fit is ignored whole, before any of it applies.
		const char* map_data = packet_data + sizeof(hb::net::PacketResponseMotionMoveConfirm);
		if (!NetworkMessageHandlers::map_data_fits(map_data, msg_size - sizeof(hb::net::PacketResponseMotionMoveConfirm))) return;
		// Applied even when stale: the server did move the player and sent the view edge for that step, so the map
		// window must follow it. A MoveConfirm never moves the player's tile itself.
		const short map_x = pkt->x;
		const short map_y = pkt->y;
		const direction move_dir = static_cast<direction>(pkt->dir);
		m_player->m_sp = m_player->m_sp - pkt->stamina_cost;
		if (m_player->m_sp < 0) m_player->m_sp = 0;
		const int previous_hp = m_player->m_hp;
		m_player->m_hp = pkt->hp;

		if (m_player->m_hp != previous_hp)
		{
			std::string G_cTxt;
			if (m_player->m_hp < previous_hp)
			{
				G_cTxt = std::format(NOTIFYMSG_HP_DOWN, previous_hp - m_player->m_hp);
				add_event_list(G_cTxt.c_str(), 10);
				m_damaged_time = GameClock::get_time_ms();
				if ((on_game()->m_logout_count > 0) && (m_force_disconn == false))
				{
					on_game()->m_logout_count = -1;
					add_event_list(MOTION_RESPONSE_HANDLER2, 10);
				}
			}
			else
			{
				G_cTxt = std::format(NOTIFYMSG_HP_UP, m_player->m_hp - previous_hp);
				add_event_list(G_cTxt.c_str(), 10);
			}
		}
		m_map_data->shift_map_data(move_dir);
		NetworkMessageHandlers::read_map_data(this, map_x, map_y, map_data, msg_size - sizeof(hb::net::PacketResponseMotionMoveConfirm));
		controller.on_confirm(pkt->seq);
	}
	break;
	}
}

void CGame::send_motion(uint16_t action, direction dir, const motion_payload& payload)
{
	hb::client::action::in_flight_request request{};
	request.action = action;
	request.from_x = m_player->m_player_x;
	request.from_y = m_player->m_player_y;
	request.to_x = request.from_x;
	request.to_y = request.from_y;
	request.sent_at = GameClock::get_time_ms();
	const action_def* row = find_def(action);
	if (row != nullptr && row->moves)
	{
		ApplyOffset(dir, request.to_x, request.to_y);
	}

	const uint16_t seq = m_player->m_Controller.action().note_sent(request);
	switch (row != nullptr ? row->request_shape : request_shape_kind::plain)
	{
	case request_shape_kind::attack:
		send_game_packet(hb::net::make_motion_attack(action, seq, request.from_x, request.from_y, dir,
			payload.target_x, payload.target_y, payload.attack_type, payload.target_id));
		break;
	case request_shape_kind::magic:
		send_game_packet(hb::net::make_motion_magic(seq, request.from_x, request.from_y, dir, payload.magic_type));
		break;
	case request_shape_kind::plain:
		send_game_packet(hb::net::make_motion(action, seq, request.from_x, request.from_y, dir));
		break;
	}
#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_record(hb::client::journal_channel::state_player, "motion_sent", [&](hb::client::journal_fields& fields)
	{
		fields.add("seq", seq).add("action", static_cast<int>(action)).add("dir", static_cast<int>(dir))
			.add("from_x", request.from_x).add("from_y", request.from_y)
			.add("to_x", request.to_x).add("to_y", request.to_y)
			.add("in_flight", static_cast<int>(m_player->m_Controller.get_command_count()));
	});
#endif
}

void CGame::send_cast_magic(int16_t target_x, int16_t target_y, int16_t magic_type, uint16_t target_object_id)
{
	// sent unencrypted, as the release was before it had its own layout
	send_game_packet(hb::net::make_cast_magic(target_x, target_y, magic_type, target_object_id), false);
}

void CGame::send_step(uint16_t action, direction dir)
{
	m_player->m_player_dir = dir;
	send_motion(action, dir);
	ApplyOffset(dir, m_player->m_player_x, m_player->m_player_y);
	m_map_data->set_owner(m_player->m_player_object_id, m_player->m_player_x, m_player->m_player_y, m_player->m_player_type, m_player->m_player_dir,
		m_player->m_playerAppearance, // v1.4
		m_player->m_playerStatus, m_player->m_player_name,
		static_cast<short>(action), 0, 0, 0);
	m_player->m_Controller.action().begin(action, GameClock::get_time_ms(), hb::client::action::action_timing(*m_player));
	m_player->m_Controller.set_prev_move(m_player->m_player_x, m_player->m_player_y);
}

/// <summary>Runs the player's pending command: checks it may go (alive, no teleport, not too many in flight, polymorph allows it), applies a knockback, then calls the command's action handler.</summary>
/// <tags>motion, command, knockback, teleport, polymorph, action handler</tags>
/// <remarks>Nothing moves during an active teleport: the player could walk off the teleport tile or send stale movement to the server.</remarks>
void CGame::process_motion_commands(uint16_t action_type)
{
	if (teleport_manager::get().is_active()) return;

	if (m_player->m_Controller.get_command() != Type::stop)
	{
		if (m_player->m_hp <= 0) return;
		if (m_player->m_Controller.get_command_count() == 5) add_event_list(COMMAND_PROCESSOR2, 10, false);
		if (m_player->m_Controller.is_command_available() == false) return;
		if (m_player->m_Controller.get_command_count() >= hb::client::action::max_in_flight) return;

		if ((m_player->m_player_type >= 0) && (m_player->m_player_type > 6))
		{
			const hb::client::action::action_handler* handler =
				hb::client::action::find_handler(m_player->m_Controller.get_command());
			if (handler != nullptr && !handler->polymorph_ok)
			{
				m_player->m_Controller.set_command(Type::stop);
			}
		}

		hb::client::clear_skill_using_status(this);

		if ((m_player->m_damage_move != 0) || (m_player->m_damage_move_amount != 0))
		{
			if (m_player->m_damage_move != 0)
			{
				m_player->m_Controller.set_command(Type::DamageMove);
				m_player->m_Controller.set_destination(m_player->m_player_x, m_player->m_player_y);

				if (m_illusion_mvt == true) {
					switch (m_player->m_damage_move) {
					case 1: m_player->m_Controller.move_destination(0, 1); break;
					case 2: m_player->m_Controller.move_destination(-1, 1); break;
					case 3: m_player->m_Controller.move_destination(-1, 0); break;
					case 4: m_player->m_Controller.move_destination(-1, -1); break;
					case 5: m_player->m_Controller.move_destination(0, -1); break;
					case 6: m_player->m_Controller.move_destination(1, -1); break;
					case 7: m_player->m_Controller.move_destination(1, 0); break;
					case 8: m_player->m_Controller.move_destination(1, 1); break;
					}
				}
				else {
					switch (m_player->m_damage_move) {
					case 1: m_player->m_Controller.move_destination(0, -1); break;
					case 2: m_player->m_Controller.move_destination(1, -1); break;
					case 3: m_player->m_Controller.move_destination(1, 0); break;
					case 4: m_player->m_Controller.move_destination(1, 1); break;
					case 5: m_player->m_Controller.move_destination(0, 1); break;
					case 6: m_player->m_Controller.move_destination(-1, 1); break;
					case 7: m_player->m_Controller.move_destination(-1, 0); break;
					case 8: m_player->m_Controller.move_destination(-1, -1); break;
					}
				}
			}

			get_floating_text().add_damage_from_value(m_player->m_damage_move_amount, damage_flag::none, false, m_cur_time,
				m_player->m_player_object_id, m_map_data.get());
			m_player->m_damage_move = 0;
			m_player->m_damage_move_amount = 0;
		}

		// The command's execute (action/action_handlers.h); stop, the reactions and an id with no row do nothing
		if (const hb::client::action::action_handler* handler =
			hb::client::action::find_handler(m_player->m_Controller.get_command());
			handler != nullptr && handler->execute != nullptr)
		{
			(this->*handler->execute)(action_type);
		}
	}
}

/// <summary>Move, Run and a knockback (DamageMove): one step toward the destination, or stop there.</summary>
/// <tags>action, move, run, step, knockback</tags>
void CGame::execute_step(uint16_t /*action_type*/)
{
	direction move_dir = direction{};
	std::string dest_name;
	short dest_owner_type = 0;
	hb::shared::entity::PlayerStatus dest_owner_status;
	bool has_owner = false;

	if (m_player->m_paralyze) return;
	has_owner = m_map_data->get_owner(m_player->m_Controller.get_destination_x(), m_player->m_Controller.get_destination_y(), dest_name, &dest_owner_type, &dest_owner_status, &m_comm_object_id); // v1.4

	if ((m_player->m_player_x == m_player->m_Controller.get_destination_x()) && (m_player->m_player_y == m_player->m_Controller.get_destination_y()))
	{
		m_player->m_Controller.set_command(Type::stop);
		direction pending_dir = m_player->m_Controller.get_pending_stop_dir();
		if (pending_dir != 0)
		{
			m_player->m_player_dir = pending_dir;
			send_motion(Type::stop, pending_dir);
			m_map_data->set_owner(m_player->m_player_object_id, m_player->m_player_x, m_player->m_player_y,
				m_player->m_player_type, pending_dir, m_player->m_playerAppearance,
				m_player->m_playerStatus, m_player->m_player_name, Type::stop, 0, 0, 0, 0, 10);
			m_player->m_Controller.clear_pending_stop_dir();
		}
	}
	else if ((abs(m_player->m_player_x - m_player->m_Controller.get_destination_x()) <= 1) && (abs(m_player->m_player_y - m_player->m_Controller.get_destination_y()) <= 1) &&
		(has_owner == true) && (dest_owner_type != 0))
		m_player->m_Controller.set_command(Type::stop);
	else if ((abs(m_player->m_player_x - m_player->m_Controller.get_destination_x()) <= 2) && (abs(m_player->m_player_y - m_player->m_Controller.get_destination_y()) <= 2) &&
		(m_map_data->m_tile[m_player->m_Controller.get_destination_x()][m_player->m_Controller.get_destination_y()].m_bIsMoveAllowed == false))
		m_player->m_Controller.set_command(Type::stop);
	else
	{
		// After a swing or a cast, walking waits out the post-action hold (the command stays, so a held button
		// walks on once it ends). A knockback (DamageMove) never waits.
		if ((m_player->m_Controller.get_command() != Type::DamageMove)
			&& !m_player->m_Controller.action().can_move(GameClock::get_time_ms()))
			return;
		if (m_player->m_Controller.get_command() == Type::Move)
		{
			if (config_manager::get().is_running_mode_enabled() || hb::shared::input::is_shift_down()) m_player->m_Controller.set_command(Type::Run);
		}
		if (m_player->m_Controller.get_command() == Type::Run)
		{
			if ((config_manager::get().is_running_mode_enabled() == false) && (hb::shared::input::is_shift_down() == false)) m_player->m_Controller.set_command(Type::Move);
			if (m_player->m_sp < 1) m_player->m_Controller.set_command(Type::Move);
		}

		move_dir = m_player->m_Controller.get_next_move_dir(m_player->m_player_x, m_player->m_player_y, m_player->m_Controller.get_destination_x(), m_player->m_Controller.get_destination_y(), m_map_data.get(), true);
		// Illusion movement
		if ((m_illusion_mvt == true) && (m_player->m_Controller.get_command() != Type::DamageMove))
		{
			move_dir = m_player->m_Controller.get_next_move_dir(m_player->m_player_x, m_player->m_player_y, m_player->m_Controller.get_destination_x(), m_player->m_Controller.get_destination_y(), m_map_data.get(), true, true);
		}
		if (move_dir != 0)
		{
			if ((on_game()->m_logout_count > 0) && (m_force_disconn == false))
			{
				on_game()->m_logout_count = -1;
				add_event_list(DLGBOX_CLICK_SYSMENU2, 10);
			}

			send_step(m_player->m_Controller.get_command(), move_dir);
		}
	}

	if (m_player->m_Controller.get_command() == Type::DamageMove)
	{
		on_game()->m_is_get_pointing_mode = false;
		on_game()->m_point_command_type = -1;
		hb::client::clear_skill_using_status(this);
		m_player->m_Controller.set_command(Type::stop);
	}
}

/// <summary>Attack: one swing at the destination tile.</summary>
/// <tags>action, attack, combat, ammo, illusion</tags>
void CGame::execute_swing(uint16_t action_type)
{
	direction move_dir = direction{};

	move_dir = CMisc::get_next_move_dir(m_player->m_player_x, m_player->m_player_y, m_player->m_Controller.get_destination_x(), m_player->m_Controller.get_destination_y());
	// Illusion movement turns the swing the opposite way
	if (m_illusion_mvt == true)
	{
		move_dir = static_cast<direction>(move_dir + 4);
		if (move_dir > 8) move_dir = static_cast<direction>(move_dir - 8);
	}
	if (move_dir != 0)
	{
		if ((on_game()->m_logout_count > 0) && (m_force_disconn == false))
		{
			on_game()->m_logout_count = -1;
			add_event_list(DLGBOX_CLICK_SYSMENU2, 10);
		}

		if ((action_type == 2) || (action_type == 25))
		{
			if (inventory_manager::get().has_item_with_sub_type(hb::shared::item::item_sub_type::ammo) == false)
				action_type = 0;
		}
		m_player->m_player_dir = move_dir;
		m_last_attack_target_id = m_comm_object_id;
		send_motion(Type::Attack, move_dir, motion_payload{
			.target_x = static_cast<int16_t>(m_player->m_Controller.get_destination_x()),
			.target_y = static_cast<int16_t>(m_player->m_Controller.get_destination_y()),
			.attack_type = static_cast<int16_t>(action_type),
			.target_id = static_cast<uint16_t>(m_comm_object_id)});
		m_map_data->set_owner(m_player->m_player_object_id, m_player->m_player_x, m_player->m_player_y, m_player->m_player_type, m_player->m_player_dir,
			m_player->m_playerAppearance,
			m_player->m_playerStatus, m_player->m_player_name,
			Type::Attack,
			m_player->m_Controller.get_destination_x() - m_player->m_player_x, m_player->m_Controller.get_destination_y() - m_player->m_player_y, action_type);
		m_player->m_Controller.action().begin(Type::Attack, GameClock::get_time_ms(), hb::client::action::action_timing(*m_player));
	}
	m_player->m_Controller.set_command(Type::stop);
}

/// <summary>AttackMove: a dash one tile toward the destination with a swing.</summary>
/// <tags>action, dash, combat, illusion</tags>
void CGame::execute_dash(uint16_t action_type)
{
	direction move_dir = direction{};
	std::string dest_name;
	short dest_owner_type = 0;
	hb::shared::entity::PlayerStatus dest_owner_status;
	bool has_owner = false;

	if (m_player->m_paralyze) return;
	has_owner = m_map_data->get_owner(m_player->m_Controller.get_destination_x(), m_player->m_Controller.get_destination_y(), dest_name, &dest_owner_type, &dest_owner_status, &m_comm_object_id);
	if ((m_player->m_player_x == m_player->m_Controller.get_destination_x()) && (m_player->m_player_y == m_player->m_Controller.get_destination_y()))
		m_player->m_Controller.set_command(Type::stop);
	else if ((abs(m_player->m_player_x - m_player->m_Controller.get_destination_x()) <= 1) && (abs(m_player->m_player_y - m_player->m_Controller.get_destination_y()) <= 1) &&
		(has_owner == true) && (dest_owner_type != 0))
		m_player->m_Controller.set_command(Type::stop);
	else
	{
		move_dir = m_player->m_Controller.get_next_move_dir(m_player->m_player_x, m_player->m_player_y, m_player->m_Controller.get_destination_x(), m_player->m_Controller.get_destination_y(), m_map_data.get(), true);
		// Illusion movement
		if (m_illusion_mvt == true)
		{
			move_dir = m_player->m_Controller.get_next_move_dir(m_player->m_player_x, m_player->m_player_y, m_player->m_Controller.get_destination_x(), m_player->m_Controller.get_destination_y(), m_map_data.get(), true, true);
		}
		if (move_dir != 0)
		{
			if ((on_game()->m_logout_count > 0) && (m_force_disconn == false))
			{
				on_game()->m_logout_count = -1;
				add_event_list(DLGBOX_CLICK_SYSMENU2, 10);
			}

			m_player->m_player_dir = move_dir;
			m_last_attack_target_id = m_comm_object_id;
			send_motion(Type::AttackMove, move_dir, motion_payload{
				.target_x = static_cast<int16_t>(m_player->m_Controller.get_destination_x()),
				.target_y = static_cast<int16_t>(m_player->m_Controller.get_destination_y()),
				.attack_type = static_cast<int16_t>(action_type),
				.target_id = static_cast<uint16_t>(m_comm_object_id)});
			switch (move_dir) {
			case direction::north:	m_player->m_player_y--; break;
			case direction::northeast:	m_player->m_player_y--; m_player->m_player_x++;	break;
			case direction::east:	m_player->m_player_x++; break;
			case direction::southeast:	m_player->m_player_x++; m_player->m_player_y++;	break;
			case direction::south:	m_player->m_player_y++; break;
			case direction::southwest:	m_player->m_player_x--; m_player->m_player_y++;	break;
			case direction::west:	m_player->m_player_x--; break;
			case direction::northwest:	m_player->m_player_x--; m_player->m_player_y--;	break;
			default: break;
			}

			m_map_data->set_owner(m_player->m_player_object_id, m_player->m_player_x, m_player->m_player_y, m_player->m_player_type, m_player->m_player_dir,
				m_player->m_playerAppearance,
				m_player->m_playerStatus, m_player->m_player_name,
				m_player->m_Controller.get_command(), m_player->m_Controller.get_destination_x() - m_player->m_player_x, m_player->m_Controller.get_destination_y() - m_player->m_player_y, action_type);
			m_player->m_Controller.action().begin(Type::AttackMove, GameClock::get_time_ms(), hb::client::action::action_timing(*m_player));
			m_player->m_Controller.set_prev_move(m_player->m_player_x, m_player->m_player_y);
		}
	}
	m_player->m_Controller.set_command(Type::stop);
}

/// <summary>GetItem: picks up what lies under the player.</summary>
/// <tags>action, pickup, ground item</tags>
void CGame::execute_get_item(uint16_t /*action_type*/)
{
	if ((on_game()->m_logout_count > 0) && (m_force_disconn == false))
	{
		on_game()->m_logout_count = -1;
		add_event_list(DLGBOX_CLICK_SYSMENU2, 10);
	}

	send_motion(Type::GetItem, m_player->m_player_dir);
	m_map_data->set_owner(m_player->m_player_object_id, m_player->m_player_x, m_player->m_player_y, m_player->m_player_type, m_player->m_player_dir,
		m_player->m_playerAppearance,
		m_player->m_playerStatus, m_player->m_player_name,
		Type::GetItem, 0, 0, 0);
	m_player->m_Controller.action().begin(Type::GetItem, GameClock::get_time_ms(), hb::client::action::action_timing(*m_player));
	m_player->m_Controller.set_command(Type::stop);
}

/// <summary>Magic: plays the cast animation of the spell being cast.</summary>
/// <tags>action, magic, spell, targeting mode</tags>
void CGame::execute_cast(uint16_t /*action_type*/)
{
	std::string text;

	if ((on_game()->m_logout_count > 0) && (m_force_disconn == false))
	{
		on_game()->m_logout_count = -1;
		add_event_list(DLGBOX_CLICK_SYSMENU2, 10);
	}

	send_motion(Type::Magic, m_player->m_player_dir, motion_payload{.magic_type = static_cast<int16_t>(m_casting_magic_type)});
	m_map_data->set_owner(m_player->m_player_object_id, m_player->m_player_x, m_player->m_player_y, m_player->m_player_type, m_player->m_player_dir,
		m_player->m_playerAppearance,
		m_player->m_playerStatus, m_player->m_player_name,
		Type::Magic, m_casting_magic_type, 0, 0);
	m_player->m_Controller.action().begin(Type::Magic, GameClock::get_time_ms(), hb::client::action::action_timing(*m_player));
	// Targeting mode starts only when the cast was not interrupted by damage
	if (on_game()->m_point_command_type >= 100 && on_game()->m_point_command_type < 200)
		on_game()->m_is_get_pointing_mode = true;
	m_player->m_Controller.set_command(Type::stop);
	get_floating_text().remove_by_object_id(m_player->m_player_object_id);
	{
		text = std::format("{}!", m_magic_cfg_list[m_casting_magic_type]->m_name);
		get_floating_text().add_notify_text(notify_text_type::magic_cast_name, text, GameClock::get_time_ms(),
			m_player->m_player_object_id, m_map_data.get());
	}
}

/// <summary>Applies one entity event to the map: appear and leave place or remove the owner, a motion updates it, and the action's own reaction then runs.</summary>
/// <tags>entity, map owner, npc, motion, combat mode, halo</tags>
/// <remarks>The local player's own NullAction also refreshes its appearance and status and toggles combat mode, and does not touch the map while the player is stepping.</remarks>
void CGame::apply_entity_event(entity_event& ev)
{
	const auto object_id = ev.object_id;
	const auto event_type = ev.event_type;
	auto& name = ev.name;
	const auto& appearance = ev.appearance;
	const auto& status = ev.status;
	const auto owner_type = ev.owner_type;
	const auto move_dir = ev.dir;
	const auto npc_config_id = ev.npc_config_id;
	const auto value1 = ev.value1;
	const auto value2 = ev.value2;
	const auto value3 = ev.value3;

	switch (ev.what) {
	case entity_event::kind::appear:
		m_map_data->set_owner(object_id, ev.map_x, ev.map_y, owner_type, move_dir, appearance, status, name, Type::stop, 0, 0, 0, 0, 0, npc_config_id);
		switch (owner_type) {
		case hb::shared::owner::LightWarBeetle: // LWB
		case hb::shared::owner::GodsHandKnight: // GHK
		case hb::shared::owner::GodsHandKnightCK: // GHKABS
		case hb::shared::owner::TempleKnight: // TK
		case hb::shared::owner::BattleGolem: // BG
			m_effect_manager->add_effect(EffectType::WHITE_HALO, (ev.map_x) * 32, (ev.map_y) * 32, 0, 0, 0);
			break;
		}
		get_floating_text().remove_by_object_id(object_id);
		return;

	case entity_event::kind::leave:
		m_map_data->set_owner(object_id, -1, -1, owner_type, move_dir, appearance, status, name, Type::stop, 0, 0, 0, 0, 0, npc_config_id);
		get_floating_text().remove_by_object_id(object_id);
		return;

	case entity_event::kind::motion:
		break;
	}

	const auto map_x = ev.map_x;
	const auto map_y = ev.map_y;
	const auto location = ev.location;

	if (hb::shared::object_id::IsNpcID(object_id)) {
		m_last_npc_event_time = GameClock::get_time_ms();
	}

	if ((event_type == Type::NullAction) && (name == m_player->m_player_name))
	{
		m_player->m_player_type = owner_type;
		const bool prev_combat_mode = m_player->m_playerAppearance.is_walking;
		m_player->m_playerAppearance = appearance;
		m_player->m_playerStatus = status;
		m_player->m_is_gm_mode = m_player->m_playerStatus.gm_mode;
		if (!prev_combat_mode)
		{
			if (appearance.is_walking)
			{
				add_event_list(MOTION_EVENT_HANDLER1, 10);
				m_player->m_is_combat_mode = true;
			}
		}
		else
		{
			if (!appearance.is_walking)
			{
				add_event_list(MOTION_EVENT_HANDLER2, 10);
				m_player->m_is_combat_mode = false;
			}
		}
		if (!is_step(m_player->m_Controller.get_command())) { m_map_data->set_owner(object_id, map_x, map_y, owner_type, move_dir, appearance, status, name, (char)event_type, value1, value2, value3, location, 0, npc_config_id); }
#ifdef DEF_CLAUDE_TESTING
		else
		{
			hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_event_skipped", [&](hb::client::journal_fields& fields)
			{
				fields.add("object_id", object_id).add("reason", "local_player_moving");
			});
		}
#endif
	}
	else { m_map_data->set_owner(object_id, map_x, map_y, owner_type, move_dir, appearance, status, name, (char)event_type, value1, value2, value3, location, 0, npc_config_id); }

	if (const hb::client::action::action_handler* handler = hb::client::action::find_handler(event_type);
		handler != nullptr && handler->on_event != nullptr)
	{
		(this->*handler->on_event)(ev);
	}
}

void CGame::react_to_cast(const entity_event& ev)
{
	get_floating_text().remove_by_object_id(hb::shared::object_id::ToRealID(ev.object_id));
	if (const CMagic* magic = magic_config(ev.value1))
	{
		const std::string text = std::format("{}!", magic->m_name);
		get_floating_text().add_notify_text(notify_text_type::magic_cast_name, text, m_cur_time,
			hb::shared::object_id::ToRealID(ev.object_id), m_map_data.get());
	}
}

void CGame::react_to_dying(const entity_event& ev)
{
	get_floating_text().remove_by_object_id(hb::shared::object_id::ToRealID(ev.object_id));
	get_floating_text().add_damage_from_value(ev.value1, ev.damage_flags, true, m_cur_time,
		hb::shared::object_id::ToRealID(ev.object_id), m_map_data.get());
}

/// <summary>Reacts to a hit: for the local player, locks the controller for the hit reaction and cancels targeting; shows the damage number over the victim.</summary>
/// <tags>combat, hit, damage, floating text, action lock</tags>
void CGame::react_to_hit(const entity_event& ev)
{
	if (ev.name == m_player->m_player_name)
	{
		// Walking, set_owner did not start the hit reaction: the step plays on
		const bool while_walking = is_step(m_player->m_Controller.get_command());
		on_game()->m_is_get_pointing_mode = false;
		on_game()->m_point_command_type = -1;
		hb::client::clear_skill_using_status(this);
		// Lock the controller until the hit reaction has played (its duration in the shared table); this also
		// cancels a cast in its animation phase. Without it, quick actions allows immediate movement after being hit.
		m_player->m_Controller.set_command(Type::stop);
		m_player->m_Controller.action().on_damaged(ev.event_type, GameClock::get_time_ms(), hb::client::action::action_timing(*m_player),
			while_walking);
	}
	get_floating_text().remove_by_object_id(hb::shared::object_id::ToRealID(ev.object_id));
	get_floating_text().add_damage_from_value(ev.value1, ev.damage_flags, false, m_cur_time,
		hb::shared::object_id::ToRealID(ev.object_id), m_map_data.get());
}

void CGame::react_to_swing(const entity_event& ev)
{
	if (ev.object_id == m_player->m_player_object_id + hb::shared::object_id::NearbyOffset)
	{
		if (const CMagic* magic = magic_config(ev.value3))
		{
			add_event_list(magic->m_name.c_str(), 10);
		}
	}
}

const CMagic* CGame::magic_config(int index) const
{
	if ((index < 0) || (index >= static_cast<int>(m_magic_cfg_list.size()))) return nullptr;
	return m_magic_cfg_list[index].get();
}

namespace
{
	/// <summary>Returns the Type:: action an entry op stands for on the client (set_owner, the animation tables): the row whose wire_op it is.</summary>
	/// <remarks>appear, leave, count and any unknown op have no row and stand for stop.</remarks>
	short action_of(hb::net::entity_op::type op)
	{
		const hb::shared::action::action_def* row = hb::shared::action::find_def_by_wire_op(op);
		return row != nullptr ? static_cast<short>(row->id) : static_cast<short>(Type::stop);
	}

	/// <summary>Records a refused EntityUpdates frame: journaled every time (Debug), logged once per reason per process.</summary>
	void on_entity_updates_refused(hb::net::entity_updates_refusal why, uint32_t msg_size)
	{
#ifdef DEF_CLAUDE_TESTING
		hb::client::journal_record(hb::client::journal_channel::net_warnings, "entity_updates_refused", [&](hb::client::journal_fields& fields)
		{
			fields.add("reason", hb::net::entity_updates_refusal_name(why)).add("bytes", msg_size);
		});
#endif
		static std::array<bool, static_cast<std::size_t>(hb::net::entity_updates_refusal::count)> s_logged{};
		bool& logged = s_logged[static_cast<std::size_t>(why)];
		if (logged) return;
		logged = true;
		hb::logger::warn<hb::log_channel::network>("EntityUpdates frame refused ({}, {} bytes); further refusals for this reason are not logged",
			hb::net::entity_updates_refusal_name(why), msg_size);
	}
}

/// <summary>Decodes an EntityUpdates frame and applies each entry as an entity event: a body places or creates the whole entity, a bodiless entry updates one the client holds.</summary>
/// <tags>entity updates, protocol, decode, map owner, test hooks</tags>
/// <remarks>A refused frame is dropped whole. The test hooks (Debug) can hold a frame back or apply an entry as if its entity were unheld (HH-0247, HH-0248).</remarks>
void CGame::entity_updates_handler(const char* data, uint32_t msg_size)
{
	namespace entity_op = hb::net::entity_op;

	std::vector<hb::net::entity_entry> entries;
	const auto why = hb::net::decode_entity_updates(data, msg_size, entries);
	if (why != hb::net::entity_updates_refusal::none)
	{
		on_entity_updates_refused(why, msg_size);
		return;
	}

#ifdef DEF_CLAUDE_TESTING
	hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_updates", [&](hb::client::journal_fields& fields)
	{
		// Each entry as id:op:body (body 1 = it carries a whole entity), the first 32 of them (HH-0247)
		constexpr std::size_t max_listed = 32;
		std::string list;
		for (std::size_t i = 0; i < entries.size() && i < max_listed; i++)
		{
			if (i != 0) list += ',';
			list += std::format("{}:{}:{}", entries[i].object_id, static_cast<int>(entries[i].op), entries[i].has_body ? 1 : 0);
		}
		fields.add("entries", entries.size()).add("bytes", msg_size).add("replayed", m_entity_test.replaying)
			.add("list", list).add("list_truncated", entries.size() > max_listed);
	});
	if (m_entity_test.hold_armed && !m_entity_test.replaying)
	{
		const auto wanted = [&](const hb::net::entity_entry& e)
		{
			return e.has_body && (m_entity_test.hold_id == 0 || e.object_id == m_entity_test.hold_id);
		};
		const auto match = std::find_if(entries.begin(), entries.end(), wanted);
		if (match != entries.end())
		{
			// The whole frame waits (its other entries too), then is handled as if it had just arrived
			m_entity_test.hold_armed = false;
			const auto due = m_entity_test.hold_until_release ? std::chrono::steady_clock::time_point::max()
				: std::chrono::steady_clock::now() + std::chrono::milliseconds(m_entity_test.hold_ms);
			m_entity_test.held.push_back({ std::vector<char>(data, data + msg_size), due });
			hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_test_held", [&](hb::client::journal_fields& fields)
			{
				fields.add("object_id", match->object_id).add("entries", entries.size()).add("until_release", m_entity_test.hold_until_release)
					.add("ms", m_entity_test.hold_ms);
			});
			return;
		}
	}
#endif

	for (const auto& entry : entries)
	{
#ifdef DEF_CLAUDE_TESTING
		if (m_entity_test.forget_armed && entry.has_body && (entry.object_id == m_entity_test.forget_id))
		{
			// Applied as a body-less stop on the same tile: the client must drop it as unheld (entity_update_unheld) and
			// ask for nothing. With no request path, the id stays unheld until it leaves and enters again (HH-0248)
			m_entity_test.forget_armed = false;
			hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_test_forced_unknown", [&](hb::client::journal_fields& fields)
			{
				fields.add("object_id", entry.object_id).add("op", static_cast<int>(entry.op));
			});
			entity_event unknown;
			unknown.what = entity_event::kind::motion;
			unknown.event_type = static_cast<uint16_t>(action_of(entity_op::stop));
			unknown.dir = static_cast<direction>(entry.dir);
			unknown.map_x = entry.pos.x;
			unknown.map_y = entry.pos.y;
			unknown.object_id = static_cast<uint16_t>(entry.object_id + hb::shared::object_id::NearbyOffset);
			apply_entity_event(unknown);
			continue;
		}
#endif
		entity_event ev;
		ev.what = (entry.op == entity_op::appear) ? entity_event::kind::appear
			: (entry.op == entity_op::leave) ? entity_event::kind::leave : entity_event::kind::motion;
		ev.event_type = static_cast<uint16_t>(action_of(entry.op));
		ev.dir = static_cast<direction>(entry.dir);

		const uint8_t parts = hb::net::entity_parts_of(entry.op);
		if (parts & hb::net::entity_part::pos)
		{
			ev.map_x = entry.pos.x;
			ev.map_y = entry.pos.y;
		}
		if (parts & hb::net::entity_part::attack)
		{
			ev.value1 = entry.attack.target_dx;
			ev.value2 = entry.attack.target_dy;
			ev.value3 = entry.attack.attack_type;
		}
		if (parts & hb::net::entity_part::magic)
		{
			ev.value1 = entry.magic.magic_type;
		}
		if (parts & hb::net::entity_part::damage)
		{
			ev.value1 = entry.damage.damage;
			ev.value2 = entry.damage.attacker_weapon;
			ev.damage_flags = entry.damage.flags;
		}

		if (entry.has_body)
		{
			// The whole entity: the real id places (or creates) it on its tile
			ev.object_id = entry.object_id;
			if (entry.kind == hb::shared::entity_kind::player)
			{
				const auto& body = entry.player_body;
				ev.owner_type = body.type;
				ev.name.assign(body.name, strnlen(body.name, sizeof(body.name)));
				ev.appearance = body.appearance;
				ev.status = body.status;
				ev.location = body.dead;
			}
			else
			{
				const auto& body = entry.creature_body;
				ev.npc_config_id = body.config_id;
				ev.owner_type = resolve_npc_type(ev.npc_config_id);
				ev.name.assign(body.name, strnlen(body.name, sizeof(body.name)));
				ev.appearance.SetFromNpcAppearance(body.appearance);
				ev.status.SetFromEntityStatus(body.status);
				ev.location = body.dead;
			}
		}
		else if (entry.op == entity_op::leave)
		{
			ev.object_id = entry.object_id; // the removal path takes the real id
		}
		else
		{
			// An update for an entity the client holds: set_owner finds it by the offset id, and drops the update when
			// it cannot (entity_update_unheld, a broken invariant; HH-0248)
			ev.object_id = static_cast<uint16_t>(entry.object_id + hb::shared::object_id::NearbyOffset);
		}
#ifdef DEF_CLAUDE_TESTING
		// An entry with a body, or for an id the client does not hold: what the apply left (HH-0247)
		const bool held_before = m_map_data->holds_owner(static_cast<uint16_t>(entry.object_id));
		apply_entity_event(ev);
		if (entry.has_body || !held_before)
		{
			const bool held_after = m_map_data->holds_owner(static_cast<uint16_t>(entry.object_id));
			hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_entry_applied", [&](hb::client::journal_fields& fields)
			{
				fields.add("object_id", entry.object_id).add("op", static_cast<int>(entry.op)).add("has_body", entry.has_body)
					.add("x", ev.map_x).add("y", ev.map_y).add("held_before", held_before).add("held_after", held_after);
			});
		}
#else
		apply_entity_event(ev);
#endif
	}
}

#ifdef DEF_CLAUDE_TESTING
/// <summary>Releases the held EntityUpdates frames that are due, replaying each through the handler.</summary>
/// <tags>test hooks, entity updates, replay</tags>
void CGame::entity_test_pump()
{
	if (on_game() == nullptr)
	{
		// Logout, disconnect or a screen change: nothing held or armed outlives the world it was meant for
		m_entity_test = entity_test_hooks{};
		return;
	}
	if (m_entity_test.held.empty()) return;
	const auto now = std::chrono::steady_clock::now();
	for (std::size_t i = 0; i < m_entity_test.held.size();)
	{
		if (m_entity_test.held[i].due > now)
		{
			i++;
			continue;
		}
		const std::vector<char> bytes = std::move(m_entity_test.held[i].bytes);
		m_entity_test.held.erase(m_entity_test.held.begin() + static_cast<std::ptrdiff_t>(i));
		hb::client::journal_record(hb::client::journal_channel::net_packet, "entity_test_released", [&](hb::client::journal_fields& fields)
		{
			fields.add("bytes", bytes.size());
		});
		m_entity_test.replaying = true;
		entity_updates_handler(bytes.data(), static_cast<uint32_t>(bytes.size()));
		m_entity_test.replaying = false;
	}
}

void CGame::entity_test_release_all()
{
	for (auto& frame : m_entity_test.held)
	{
		frame.due = std::chrono::steady_clock::time_point::min();
	}
	entity_test_pump();
}
#endif

/// <summary>Builds the crusade result text for a map (aresden or elvine): each side's crusade and industry points and structure casualties, with a victory or defeat message and sound for citizens, then opens the text dialog.</summary>
/// <tags>crusade, grand magic, war result, aresden, elvine</tags>
void CGame::grand_magic_result(const char* map_name, int ares_crusade_points, int elv_crusade_points, int ares_industry_points, int elv_industry_points, int ares_crusade_casualties, int ares_industry_casualties, int elv_crusade_casualties, int elv_industry_casualties)
{
	int text_index = 0;

	for (int i = 0; i < game_limits::max_text_dlg_lines; i++)
	{
		on_game()->m_msg_text_list[i].clear();
	}

	for (int i = 0; i < 92; i++)
		if (m_game_msg_list[i].empty()) return;

	if (strcmp(map_name, "aresden") == 0)
	{
		on_game()->m_msg_text_list[text_index++] = m_game_msg_list[2];
		on_game()->m_msg_text_list[text_index++] = m_game_msg_list[3];
		on_game()->m_msg_text_list[text_index++] = " ";

		on_game()->m_msg_text_list[text_index++] = std::format("{} {}", m_game_msg_list[4], ares_crusade_points);

		on_game()->m_msg_text_list[text_index++] = std::format("{} {}", m_game_msg_list[5], elv_crusade_points);

		on_game()->m_msg_text_list[text_index++] = std::format("{} {}", m_game_msg_list[6], ares_industry_points);

		on_game()->m_msg_text_list[text_index++] = std::format("{} {}", m_game_msg_list[58], elv_industry_points);
		on_game()->m_msg_text_list[text_index++] = " ";

		on_game()->m_msg_text_list[text_index++] = std::format("{} {} {} {} {}", NOTIFY_MSG_STRUCTURE_HP, ares_crusade_casualties, ares_industry_casualties, elv_crusade_casualties, elv_industry_casualties);
		on_game()->m_msg_text_list[text_index++] = " ";

		if (elv_crusade_points == 0) {
			if ((m_player->m_citizen == true) && (m_player->m_aresden == false))
			{
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[59];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[60];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[61];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[62];
				for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
			}
			else if ((m_player->m_citizen == true) && (m_player->m_aresden == true))
			{
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[69];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[70];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[71];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[72];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[73];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[74];
				for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
			}
			else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
		}
		else
		{
			if (ares_crusade_points != 0)
			{
				if ((m_player->m_citizen == true) && (m_player->m_aresden == false))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 21, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 22, 0, 0);
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[63];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[64];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[65];
					for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
				}
				else if ((m_player->m_citizen == true) && (m_player->m_aresden == true))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 12, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 13, 0, 0);
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[75];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[76];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[77];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[78];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[79];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[80];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[81];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[82];
					for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
				}
				else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			}
			else
			{
				if ((m_player->m_citizen == true) && (m_player->m_aresden == false))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[66];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[67];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[68];
					for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
				}
				else if ((m_player->m_citizen == true) && (m_player->m_aresden == true))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[83];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[84];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[85];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[86];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[87];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[88];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[89];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[90];
					for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
				}
				else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			}
		}
	}
	else if (strcmp(map_name, "elvine") == 0)
	{
		on_game()->m_msg_text_list[text_index++] = m_game_msg_list[7];
		on_game()->m_msg_text_list[text_index++] = m_game_msg_list[8];
		on_game()->m_msg_text_list[text_index++] = " ";

		on_game()->m_msg_text_list[text_index++] = std::format("{} {}", m_game_msg_list[4], ares_crusade_points);

		on_game()->m_msg_text_list[text_index++] = std::format("{} {}", m_game_msg_list[5], elv_crusade_points);

		on_game()->m_msg_text_list[text_index++] = std::format("{} {}", m_game_msg_list[6], ares_industry_points);

		on_game()->m_msg_text_list[text_index++] = std::format("{} {}", m_game_msg_list[58], elv_industry_points);
		on_game()->m_msg_text_list[text_index++] = " ";

		on_game()->m_msg_text_list[text_index++] = std::format("{} {} {} {} {}", NOTIFY_MSG_STRUCTURE_HP, ares_crusade_casualties, ares_industry_casualties, elv_crusade_casualties, elv_industry_casualties);
		on_game()->m_msg_text_list[text_index++] = " ";

		if (elv_crusade_points == 0) {
			if ((m_player->m_citizen == true) && (m_player->m_aresden == true))
			{
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[59];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[60];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[61];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[62];
				for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
			}
			else if ((m_player->m_citizen == true) && (m_player->m_aresden == false))
			{
				audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[69];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[70];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[71];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[72];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[73];
				on_game()->m_msg_text_list[text_index++] = m_game_msg_list[74];
				for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
			}
			else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
		}
		else
		{
			if (ares_crusade_points != 0) {
				if ((m_player->m_citizen == true) && (m_player->m_aresden == true))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 21, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 22, 0, 0);
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[63];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[64];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[65];
					for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
				}
				else if ((m_player->m_citizen == true) && (m_player->m_aresden == false))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 12, 0, 0);
					audio_manager::get().play_game_sound(sound_type::character, 13, 0, 0);
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[75];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[76];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[77];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[78];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[79];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[80];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[81];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[82];
					for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
				}
				else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			}
			else
			{
				if ((m_player->m_citizen == true) && (m_player->m_aresden == true))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 23, 0, 0);
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[66];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[67];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[68];
					for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
				}
				else if ((m_player->m_citizen == true) && (m_player->m_aresden == false))
				{
					audio_manager::get().play_game_sound(sound_type::effect, 24, 0, 0);
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[83];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[84];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[85];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[86];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[87];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[88];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[89];
					on_game()->m_msg_text_list[text_index++] = m_game_msg_list[90];
					for (int i = text_index; i < 18; i++) on_game()->m_msg_text_list[i] = " ";
				}
				else audio_manager::get().play_game_sound(sound_type::effect, 25, 0, 0);
			}
		}
	}

	get_dialog_box_manager().enable_dialog_box(DialogBoxId::Text, 0, 0, 0);
}

/// <summary>Uses the item or spell on a function-key shortcut, or with Ctrl held assigns the most recently used one to it.</summary>
/// <tags>shortcut, function keys, hotkey, magic, inventory</tags>
/// <param name="num">Shortcut slot: 1 is F2, 2 is F3.</param>
void CGame::use_shortcut(int num)
{
	std::string G_cTxt;
	int index;
	if (num < 4) index = num;
	else index = num + 7;
	if (GameModeManager::get_mode() != GameMode::MainGame) return;
	if (hb::shared::input::is_ctrl_down() == true)
	{
		if (m_recent_short_cut == -1)
		{
			add_event_list(MSG_SHORTCUT1, 10);
			G_cTxt = std::format(MSG_SHORTCUT2, index);// [F%d]
			add_event_list(G_cTxt.c_str(), 10);
			G_cTxt = std::format(MSG_SHORTCUT3, index);// [Control]-[F%d]
			add_event_list(G_cTxt.c_str(), 10);
		}
		else
		{
			m_short_cut[num] = m_recent_short_cut;
			if (m_short_cut[num] < 100)
			{
				if (m_player->m_item_list[m_short_cut[num]] == 0)
				{
					m_short_cut[num] = -1;
					m_recent_short_cut = -1;
					return;
				}

				auto itemInfo2 = item_name_formatter::get().format(m_player->m_item_list[m_short_cut[num]].get());
				auto effect2 = itemInfo2.effect_text();
				auto extra2 = itemInfo2.extra_text();
				G_cTxt = std::format(MSG_SHORTCUT4, itemInfo2.name.c_str(), effect2.c_str(), extra2.c_str(), index);// (%s %s %s) [F%d]
				add_event_list(G_cTxt.c_str(), 10);
			}
			else if (m_short_cut[num] >= 100)
			{
				if (m_magic_cfg_list[m_short_cut[num] - 100] == 0)
				{
					m_short_cut[num] = -1;
					m_recent_short_cut = -1;
					return;
				}
				G_cTxt = std::format(MSG_SHORTCUT5, m_magic_cfg_list[m_short_cut[num] - 100]->m_name, index);// %s) [F%d])
				add_event_list(G_cTxt.c_str(), 10);
			}
		}
	}
	else
	{
		if (m_short_cut[num] == -1)
		{
			add_event_list(MSG_SHORTCUT1, 10);
			G_cTxt = std::format(MSG_SHORTCUT2, index);// [F%d]
			add_event_list(G_cTxt.c_str(), 10);
			G_cTxt = std::format(MSG_SHORTCUT3, index);// [Control]-[F%d]
			add_event_list(G_cTxt.c_str(), 10);
		}
		else if (m_short_cut[num] < 100)
		{
			inventory_manager::get().equip_item(static_cast<char>(m_short_cut[num]));
		}
		else if (m_short_cut[num] >= 100) magic_casting_system::get().begin_cast(m_short_cut[num] - 100);
	}
}
