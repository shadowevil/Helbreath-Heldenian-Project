#include "window_state.h"
#include "config_manager.h"
#include "dialog_box_sys_menu.h"
#include "display_settings.h"
#include "game.h"
#include "game_mode_manager.h"
#include "input.h"
#include "screen_on_game.h"
#include "window.h"

namespace hb::client
{
	void update_alt_enter(CGame* game)
	{
		namespace render = hb::shared::render;
		auto* input = hb::shared::input::get();
		auto* window = render::Window::get();
		if (!input || !window)
			return;

		if (game->m_alt_enter_latched)
		{
			if (!input->is_key_down(KeyCode::Enter))
			{
				game->m_alt_enter_latched = false;
				GameModeManager::set_input_swallowed(false);
			}
			return;
		}
		if (!input->is_key_pressed(KeyCode::Enter) || !input->is_alt_down())
			return;

		game->m_alt_enter_latched = true;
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
}
