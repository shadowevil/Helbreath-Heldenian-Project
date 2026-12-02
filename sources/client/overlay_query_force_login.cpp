// overlay_query_force_login.cpp: "Character in Use" confirmation overlay

#include "overlay_query_force_login.h"
#include "game.h"
#include "panel_kit.h"
#include "game_mode_manager.h"
#include "network_message_manager.h"
#include "common_types.h"
#include "lan_eng.h"
#include "localization.h"
#include "input.h"
#include "asio_socket.h"
#include "text_lib_ext.h"
#include "game_fonts.h"
#include "packet/shared_packets.h"
#include "audio_manager.h"

using namespace hb::shared::net;

Overlay_QueryForceLogin::Overlay_QueryForceLogin(CGame* game)
    : IGameScreen(game)
{
}

/// <summary>Builds the Yes and No buttons; Yes queues the enter-game request again with force_login set and reconnects, No leaves the character select screen as it was.</summary>
/// <tags>login, force login, overlay, protocol 5</tags>
/// <remarks>The login server closed its socket after answering AccountInUse, so Yes opens the link again, the way the character select screen does (d-079).</remarks>
void Overlay_QueryForceLogin::on_initialize()
{
    m_dwStartTime = GameClock::get_time_ms();

    audio_manager::get().play_game_sound(sound_type::effect, 25, 0);

    int dlgX, dlgY;
    get_centered_notice_pos(dlgX, dlgY);

    m_controls.set_screen_size(LOGICAL_WIDTH(), LOGICAL_HEIGHT());
    m_controls.set_hover_focus(false);

    auto* btn_yes = m_controls.add<cc::button>(BTN_YES, cc::rect{dlgX + 38, dlgY + 114, ui_layout::btn_size_x, ui_layout::btn_size_y});
    btn_yes->set_click_sound([this] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
    btn_yes->set_on_click([this](int) {
        NetworkMessageHandlers::queue_enter_game_request(m_game, true);
        m_game->login_link().open(m_game->m_log_server_addr, m_game->m_log_server_port);

        hb::client::change_game_mode(m_game, GameMode::Connecting);
    });
    btn_yes->set_render_handler([this](const cc::control& c) {
        auto sb = c.screen_bounds();
        int frame = c.is_highlighted() ? 19 : 18;
        hb::client::draw_text_button(m_game, sb.x, sb.y, frame);
    });

    auto* btn_no = m_controls.add<cc::button>(BTN_NO, cc::rect{dlgX + 208, dlgY + 114, ui_layout::btn_size_x, ui_layout::btn_size_y});
    btn_no->set_click_sound([this] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
    btn_no->set_on_click([this](int) {
        clear_overlay();
    });
    btn_no->set_render_handler([this](const cc::control& c) {
        auto sb = c.screen_bounds();
        int frame = c.is_highlighted() ? 3 : 2;
        hb::client::draw_text_button(m_game, sb.x, sb.y, frame);
    });

    m_controls.set_focus_order({BTN_YES, BTN_NO});
    m_controls.set_focus(BTN_NO);  // Safe default
}

void Overlay_QueryForceLogin::on_update()
{
    update_controls(m_controls);

    if (m_controls.escape_pressed())
    {
        clear_overlay();
        return;
    }
}

void Overlay_QueryForceLogin::on_render()
{
    uint32_t elapsed = GameClock::get_time_ms() - m_dwStartTime;

    // Double shadow effect after initial animation period (600ms)
    if (elapsed >= 600)
    {
        m_game->m_Renderer->draw_rect_filled_to_edges(0, 0, LOGICAL_MAX_X(), LOGICAL_MAX_Y(), hb::shared::render::Color::Black(128));
    }

    int dlgX, dlgY;
    draw_centered_notice_frame(dlgX, dlgY, hb::client::tr("ui.force_login.title"), 38);

    put_aligned_string(dlgX + 16, dlgX + 291, dlgY + 65, hb::client::tr("ui.force_login.confirm.line_1"));
    put_aligned_string(dlgX + 16, dlgX + 291, dlgY + 85, hb::client::tr("ui.force_login.confirm.line_2"));

    m_controls.render();

    draw_version();
}
