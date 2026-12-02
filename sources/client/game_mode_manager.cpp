// game.h must come first to ensure winsock2 is loaded before winsock
#include "game.h"         // For CGame, m_Renderer, LOGICAL_MAX_X()/Y
#include "game_mode_manager.h"
#include "game_screen.h"
#include "screen_main_menu.h"
#include "screen_login.h"
#include "screen_select_character.h"
#include "screen_create_new_character.h"
#include "screen_create_account.h"
#include "screen_quit.h"
#include "screen_loading.h"
#include "screen_on_game.h"
#include "overlay_connecting.h"
#include "overlay_waiting_response.h"
#include "overlay_query_delete_character.h"
#include "overlay_log_res_msg.h"
#include "overlay_change_password.h"
#include "overlay_version_not_match.h"
#include "overlay_connection_lost.h"
#include "overlay_wait_init_data.h"
#include "common_types.h"  // For GameClock
#include "performance_monitor.h"  // For FrameTiming::GetDeltaTime()
#include "input.h"       // For hb::shared::input::SetSuppressed
#include "renderer_factory.h"
#include "log.h"
#include "agent_journal.h"

GameModeManager& GameModeManager::get()
{
    static GameModeManager instance;
    return instance;
}

GameModeManager::GameModeManager()
{
}

GameModeManager::~GameModeManager()
{
    shutdown_impl();
}

void GameModeManager::initialize_impl(CGame* game)
{
    m_game = game;
    m_modeStartTime = GameClock::get_time_ms();
}

void GameModeManager::shutdown_impl()
{
    clear_overlay_impl();
    m_dying_overlay.reset();

    if (m_pCurrentScreen)
    {
        m_pCurrentScreen->on_uninitialize();
        m_pCurrentScreen.reset();
    }
    m_pendingScreenFactory = nullptr;
    m_game = nullptr;
}

void GameModeManager::clear_overlay_impl()
{
    if (m_pActiveOverlay)
    {
#ifdef DEF_CLAUDE_TESTING
        agent_note_overlay(false);
#endif
        m_pActiveOverlay->on_uninitialize();
        // Defer destruction — the overlay may still be on the call stack
        // (e.g., clear_overlay() called from a button handler inside m_controls.update()).
        // Moving to m_dying_overlay keeps it alive until update_screens_impl() finishes.
        m_dying_overlay = std::move(m_pActiveOverlay);
    }
}

#ifdef DEF_CLAUDE_TESTING
void GameModeManager::agent_note_overlay(bool opened)
{
    hb::client::journal_record(hb::client::journal_channel::ui_window, opened ? "overlay_opened" : "overlay_closed",
        [&](hb::client::journal_fields& fields)
        {
            fields.add("name", m_pActiveOverlay ? m_pActiveOverlay->get_type_id() : "");
        });
}
#endif

void GameModeManager::update_impl()
{
    if (m_transitionState == TransitionState::None)
        return;

    float dt = static_cast<float>(FrameTiming::get_delta_time());

    switch (m_transitionState)
    {
    case TransitionState::FadeOut:
        m_transitionTime += dt;
        if (m_transitionTime >= m_config.fade_out_duration)
        {
            m_transitionState = TransitionState::Switching;
            m_transitionTime = 0.0f;
        }
        break;

    case TransitionState::Switching:
        apply_screen_change();

        m_transitionState = TransitionState::FadeIn;
        m_transitionTime = 0.0f;
        break;

    case TransitionState::FadeIn:
        m_transitionTime += dt;
        if (m_transitionTime >= m_config.fade_in_duration)
        {
            m_transitionState = TransitionState::None;
            m_transitionTime = 0.0f;
#ifdef DEF_CLAUDE_TESTING
            // A fade-in run again (restart_fade_in) is still the same screen
            if (!m_screen_active_noted)
            {
                m_screen_active_noted = true;
                hb::client::journal_record(hb::client::journal_channel::ui_screen, "screen_active", [&](hb::client::journal_fields& fields)
                {
                    fields.add("screen", m_pCurrentScreen ? m_pCurrentScreen->get_type_id() : "");
                });
            }
#endif
        }
        break;

    case TransitionState::None:
        break;
    }
}

void GameModeManager::update_screens_impl()
{
    if (m_transitionState == TransitionState::Switching)
        return;

    bool transitioning = (m_transitionState != TransitionState::None);

    if (transitioning || m_pActiveOverlay || m_input_swallowed)
    {
        hb::shared::input::set_suppressed(true);
    }

    if (m_pCurrentScreen)
    {
        m_pCurrentScreen->on_update();
    }

    hb::shared::input::set_suppressed(false);

    if (m_pActiveOverlay && !transitioning)
    {
        hb::shared::input::set_suppressed(m_input_swallowed);
        m_pActiveOverlay->on_update();
        hb::shared::input::set_suppressed(false);
    }

    // Safe now: we are no longer inside the overlay's call stack.
    m_dying_overlay.reset();
}

void GameModeManager::render_impl()
{
    if (m_pCurrentScreen)
    {
        m_pCurrentScreen->on_render();
    }

    if (m_pActiveOverlay)
    {
        if (m_pActiveOverlay->wants_background_dim())
            m_game->m_Renderer->fill_output(hb::shared::render::Color::Black(128));
        m_pActiveOverlay->on_render();
    }
}

void GameModeManager::restart_fade_in_impl()
{
    if (m_transitionState == TransitionState::FadeOut || m_transitionState == TransitionState::Switching)
        return;

    m_transitionState = TransitionState::FadeIn;
    m_transitionTime = 0.0f;
}

float GameModeManager::get_fade_alpha_impl() const
{
    switch (m_transitionState)
    {
    case TransitionState::FadeOut:
    {
        if (m_config.fade_out_duration <= 0.0f) return 1.0f;
        float progress = m_transitionTime / m_config.fade_out_duration;
        return progress > 1.0f ? 1.0f : progress;
    }

    case TransitionState::Switching:
        return 1.0f;

    case TransitionState::FadeIn:
    {
        if (m_config.fade_in_duration <= 0.0f) return 0.0f;
        float alpha = 1.0f - (m_transitionTime / m_config.fade_in_duration);
        return alpha < 0.0f ? 0.0f : alpha;
    }

    case TransitionState::None:
    default:
        return 0.0f;
    }
}

GameModeManager::ScreenTypeId GameModeManager::get_current_screen_type_impl() const
{
    if (!m_pCurrentScreen) return nullptr;
    return m_pCurrentScreen->get_type_id();
}

void GameModeManager::apply_screen_change()
{
    if (m_pCurrentScreen)
    {
        m_previousScreenType = m_pCurrentScreen->get_type_id();
        m_pCurrentScreen->on_uninitialize();
        m_pCurrentScreen.reset();
        m_game->m_active_screen = nullptr;
    }

    if (m_pendingScreenFactory)
    {
        m_pCurrentScreen = m_pendingScreenFactory();
        m_pendingScreenFactory = nullptr;

        if (m_pCurrentScreen)
        {
            m_game->m_active_screen = m_pCurrentScreen.get();
            m_pCurrentScreen->on_initialize();

            GameMode screen_mode = m_pCurrentScreen->get_game_mode();
            if (screen_mode != GameMode::Null)
                m_currentMode = screen_mode;

#ifdef DEF_CLAUDE_TESTING
            hb::client::journal_record(hb::client::journal_channel::ui_screen, "screen_changed", [&](hb::client::journal_fields& fields)
            {
                fields.add("screen", m_pCurrentScreen->get_type_id()).add("from", m_previousScreenType ? m_previousScreenType : "");
            });
#endif

            m_config.fade_in_duration = m_pCurrentScreen->get_fade_in_duration();

            // Re-push the display state in effect (vsync, frame cap) on every screen transition; nothing
            // differs, so the window is not rebuilt
            hb::shared::render::IWindow* window = hb::shared::render::Window::get();
            if (window)
            {
                // Every screen but the world is a front-end screen, capped at 60 fps whatever the Refresh Rate
                // setting (HH-0619); the world keeps the user's setting
                constexpr int front_end_fps_ceiling = 60;
                window->set_fps_ceiling(m_currentMode == GameMode::MainGame ? 0 : front_end_fps_ceiling);
                window->apply_display_settings(window->get_display_settings());
            }
        }
    }

    m_pendingScreenType = nullptr;
    m_screen_active_noted = false;

    m_modeStartTime = GameClock::get_time_ms();
}

namespace hb::client
{
	void change_game_mode(CGame* game, GameMode mode)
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
			game->m_map_tile_sprite_pins.clear();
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
			game->request_quit();
			break;

		default:
			// Introduction, Agreement and InputKeyCode are unused
			break;
		}
	}
}
