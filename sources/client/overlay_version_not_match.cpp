// overlay_version_not_match.cpp: Version mismatch error overlay

#include "overlay_version_not_match.h"
#include "game.h"
#include "panel_kit.h"
#include "game_mode_manager.h"
#include "renderer_factory.h"
#include "lan_eng.h"
#include "input.h"
#include "audio_manager.h"
#include "version.h"
#include <format>
#include <string>

Overlay_VersionNotMatch::Overlay_VersionNotMatch(CGame* game)
    : IGameScreen(game)
{
}

void Overlay_VersionNotMatch::on_initialize()
{
    m_game->game_link().close();

	m_backdrop.load(m_game);

    int dlgX, dlgY;
    get_centered_notice_pos(dlgX, dlgY);

    m_controls.set_screen_size(LOGICAL_WIDTH(), LOGICAL_HEIGHT());
    m_controls.set_hover_focus(false);
    m_controls.set_default_button(BTN_OK);

    auto* btn_ok = m_controls.add<cc::button>(BTN_OK, cc::rect{dlgX + 208, dlgY + 119, ui_layout::btn_size_x, ui_layout::btn_size_y});
    btn_ok->set_click_sound([this] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
    btn_ok->set_on_click([this](int) {
        close_app();
    });
    btn_ok->set_render_handler([this](const cc::control& c) {
        auto sb = c.screen_bounds();
        int frame = c.is_highlighted() ? 1 : 0;
        hb::client::draw_text_button(m_game, sb.x, sb.y, frame);
    });

    m_controls.set_focus_order({BTN_OK});
    m_controls.set_focus(BTN_OK);

    discard_pending_controls_input(m_controls);
}
void Overlay_VersionNotMatch::on_uninitialize()
{
	m_backdrop.release();
}

void Overlay_VersionNotMatch::close_app()
{
    hb::client::change_game_mode(m_game, GameMode::Null);
    hb::shared::render::Window::close();
}

void Overlay_VersionNotMatch::on_update()
{
    update_controls(m_controls);

    if (m_controls.escape_pressed())
    {
        close_app();
        return;
    }
}

void Overlay_VersionNotMatch::on_render()
{
	m_backdrop.draw(m_game);

    int dlgX, dlgY;
    draw_centered_notice_frame(dlgX, dlgY);
    put_aligned_string(dlgX + 6, dlgX + 312, dlgY + 35, UPDATE_SCREEN_ON_VERSION_NO_MATCH1);
    put_aligned_string(dlgX + 6, dlgX + 312, dlgY + 55, UPDATE_SCREEN_ON_VERSION_NO_MATCH2);
    const std::string client_line = std::format("client {}", hb::shared::version::version_string(hb::shared::version::component::client));
    put_aligned_string(dlgX + 6, dlgX + 312, dlgY + 75, client_line.c_str());

    m_controls.render();

    draw_version();
}
