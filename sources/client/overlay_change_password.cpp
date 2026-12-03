// overlay_change_password.cpp: Password change overlay

#include "overlay_change_password.h"
#include "fixed_text.h"
#include "game.h"
#include "panel_kit.h"
#include "game_mode_manager.h"
#include "common_types.h"
#include "localization.h"
#include "input.h"
#include "asio_socket.h"
#include "credential_rules.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "text_field_renderer.h"
#include "packet/shared_packets.h"
#include "audio_manager.h"
#include "dialog_box.h"   // kit_layout
#include <string>

using namespace hb::shared::net;

Overlay_ChangePassword::Overlay_ChangePassword(CGame* game)
    : IGameScreen(game)
{
}

void Overlay_ChangePassword::on_initialize()
{
    m_error_msg.clear();
    m_game->m_arrow_pressed = 0;

    int dlgX, dlgY;
    get_centered_pos(kit_layout::change_password_size.x, kit_layout::change_password_size.y, dlgX, dlgY);

    m_controls.set_screen_size(LOGICAL_WIDTH(), LOGICAL_HEIGHT());
    m_controls.set_hover_focus(false);
    m_controls.set_enter_advances_focus(true);
    m_controls.set_default_button(BTN_OK);

    m_controls.set_clipboard_provider(
        [] { return hb::shared::input::get_clipboard_text(); },
        [](const std::string& s) { hb::shared::input::set_clipboard_text(s); }
    );

    auto textbox_renderer = [](const cc::control& c) {
        auto& field = static_cast<const cc::text_input&>(c);
        hb::client::draw_text_field(field, GameClock::get_time_ms(),
            hb::shared::text::TextStyle::with_shadow(GameColors::InputValid),
            hb::shared::text::TextStyle::with_shadow(GameColors::InputInvalid));
    };

    // Account name is displayed as static text in on_render() — not editable.
    // handle_submit() reads directly from m_game->m_account_name.

    auto* tb_old_pw = m_controls.add<cc::textbox>(TXT_OLD_PW, cc::rect{dlgX + 161, dlgY + 67, 125, 17}, 11);
    tb_old_pw->set_hidden(true);
    tb_old_pw->set_validator([](const std::string& s) {
        return !s.empty();
    });
    tb_old_pw->set_render_handler(textbox_renderer);

    auto* tb_new_pw = m_controls.add<cc::textbox>(TXT_NEW_PW, cc::rect{dlgX + 161, dlgY + 91, 125, 17}, 11);
    tb_new_pw->set_hidden(true);
    tb_new_pw->set_validator([](const std::string& s) {
        return hb::shared::credentials::is_valid_new_password(s);
    });
    tb_new_pw->set_render_handler(textbox_renderer);

    auto* tb_confirm = m_controls.add<cc::textbox>(TXT_CONFIRM_PW, cc::rect{dlgX + 161, dlgY + 115, 125, 17}, 11);
    tb_confirm->set_hidden(true);
    tb_confirm->set_validator([this](const std::string& s) {
        auto* pw = m_controls.find_as<cc::textbox>(TXT_NEW_PW);
        return !s.empty() && pw && s == pw->text();
    });
    tb_confirm->set_render_handler(textbox_renderer);

    auto* btn_ok = m_controls.add<cc::button>(BTN_OK, cc::rect{dlgX + 44, dlgY + 208, ui_layout::btn_size_x, ui_layout::btn_size_y});
    btn_ok->set_click_sound([this] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
    btn_ok->set_on_click([this](int) {
        handle_submit();
    });
    btn_ok->set_render_handler([this](const cc::control& c) {
        auto sb = c.screen_bounds();
        auto* tb_old = m_controls.find_as<cc::textbox>(TXT_OLD_PW);
        auto* tb_new = m_controls.find_as<cc::textbox>(TXT_NEW_PW);
        auto* tb_conf = m_controls.find_as<cc::textbox>(TXT_CONFIRM_PW);
        bool all_valid = tb_old && tb_old->is_valid()
                      && tb_new && tb_new->is_valid()
                      && tb_conf && tb_conf->is_valid()
                      && tb_old->text() != tb_new->text();
        int frame = (all_valid && c.is_highlighted()) ? 21 : 20;
        hb::client::draw_text_button(m_game, sb.x, sb.y, frame);
    });

    auto* btn_cancel = m_controls.add<cc::button>(BTN_CANCEL, cc::rect{dlgX + 217, dlgY + 208, ui_layout::btn_size_x, ui_layout::btn_size_y});
    btn_cancel->set_click_sound([this] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
    btn_cancel->set_on_click([this](int) {
        clear_overlay();
    });
    btn_cancel->set_render_handler([this](const cc::control& c) {
        auto sb = c.screen_bounds();
        int frame = c.is_highlighted() ? 17 : 16;
        hb::client::draw_text_button(m_game, sb.x, sb.y, frame);
    });

    m_controls.set_focus_order({TXT_OLD_PW, TXT_NEW_PW, TXT_CONFIRM_PW, BTN_OK, BTN_CANCEL});
    m_controls.set_focus(TXT_OLD_PW);

    discard_pending_controls_input(m_controls);
}
void Overlay_ChangePassword::handle_submit()
{
    auto* tb_old = m_controls.find_as<cc::textbox>(TXT_OLD_PW);
    auto* tb_new = m_controls.find_as<cc::textbox>(TXT_NEW_PW);
    auto* tb_conf = m_controls.find_as<cc::textbox>(TXT_CONFIRM_PW);

    const auto& account_name = m_game->m_account_name;
    if (account_name.empty())
    {
        m_error_msg = hb::client::tr("ui.change_password.error.no_account");
        return;
    }
    if (tb_old->text().empty())
    {
        m_error_msg = hb::client::tr("ui.change_password.error.current_password_required");
        return;
    }
    if (!hb::shared::credentials::is_valid_new_password(tb_new->text()))
    {
        m_error_msg = hb::client::tr("ui.account.password_rule");
        return;
    }
    if (tb_new->text() != tb_conf->text())
    {
        m_error_msg = hb::client::tr("ui.change_password.error.confirmation_mismatch");
        return;
    }
    if (tb_old->text() == tb_new->text())
    {
        m_error_msg = hb::client::tr("ui.change_password.error.password_unchanged");
        return;
    }
    m_error_msg.clear();

    m_game->m_account_password = tb_old->text();

    hb::net::ChangePasswordRequest req{};
    req.header.msg_id = MsgId::RequestChangePassword;
    req.header.msg_type = 0;
    hb::client::write_fixed_text(req.account_name, account_name);
    hb::client::write_fixed_text(req.password, tb_old->text());
    hb::client::write_fixed_text(req.new_password, tb_new->text());
    hb::client::write_fixed_text(req.new_password_confirm, tb_conf->text());

    auto* p = reinterpret_cast<char*>(&req);
    m_game->m_pending_login_packet.assign(p, p + sizeof(req));

    m_game->login_link().open(m_game->m_log_server_addr, m_game->m_log_server_port);

    hb::client::change_game_mode(m_game, GameMode::Connecting);
}

void Overlay_ChangePassword::on_update()
{
    update_controls(m_controls);

    // Clear error when focus changes to a text field
    int focused = m_controls.focused_id();
    if (focused != m_prev_focused)
    {
        if (focused >= TXT_OLD_PW && focused <= TXT_CONFIRM_PW)
            m_error_msg.clear();
        m_prev_focused = focused;
    }

    if (m_controls.escape_pressed())
    {
        hb::client::change_game_mode(m_game, GameMode::MainMenu);
        return;
    }
}

void Overlay_ChangePassword::on_render()
{
    int dlgX, dlgY;
    {
        // A plain kit frame at the original's place and size (its axe picture is dropped, user ruling; HH-0066),
        // with the title, the sunken panel and the four field boxes the sprite carried (the fourth was frame 7)
        get_centered_pos(kit_layout::change_password_size.x, kit_layout::change_password_size.y, dlgX, dlgY);
        constexpr hb::client::kit_rect content_panel{16, 31, 302, 207};
        const hb::client::kit_dialog kit(m_game->get_panel_kit(), kit_layout::change_password_size, hb::client::kit_point{dlgX, dlgY},
            1.0f, kit_frame_style(kit_frame::rivet_box));
        kit.title(hb::client::tr("ui.button.change_password"), 21, kit_layout::title_fill, "divider_wave", 14);
        kit.inset(content_panel);
        for (int i = 0; i < 4; i++)
            kit.inset(hb::client::kit_rect{157, 37 + 24 * i, 107, 20});
    }

    put_string(dlgX + 53, dlgY + 43, hb::client::tr("ui.change_password.account"), GameColors::UILabel);
    put_string(dlgX + 161, dlgY + 43, m_game->m_account_name.c_str(), GameColors::InputValid);
    put_string(dlgX + 53, dlgY + 67, hb::client::tr("ui.change_password.current_password"), GameColors::UILabel);
    put_string(dlgX + 53, dlgY + 91, hb::client::tr("ui.change_password.new_password"), GameColors::UILabel);
    put_string(dlgX + 53, dlgY + 115, hb::client::tr("ui.change_password.confirm_password"), GameColors::UILabel);

    m_controls.render();

    if (!m_error_msg.empty())
    {
        hb::shared::text::draw_text_aligned(GameFont::Default, dlgX, dlgY + 146, 334, 15, m_error_msg.c_str(),
            hb::shared::text::TextStyle::from_color({195, 25, 25}), hb::shared::text::Align::TopCenter);
    }
    else
    {
        put_aligned_string(dlgX, dlgX + 334, dlgY + 146, hb::client::tr("ui.change_password.requirements.line_1"));
        put_aligned_string(dlgX, dlgX + 334, dlgY + 161, hb::client::tr("ui.change_password.requirements.line_2"));
        put_aligned_string(dlgX, dlgX + 334, dlgY + 176, hb::client::tr("ui.change_password.requirements.line_3"));
    }

    draw_version();
}
