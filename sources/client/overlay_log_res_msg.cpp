// overlay_log_res_msg.cpp: Login/Account result message overlay

#include "overlay_log_res_msg.h"
#include "game.h"
#include "panel_kit.h"
#include "game_mode_manager.h"
#include "common_types.h"
#include "localization.h"
#include "input.h"
#include "audio_manager.h"
#include "text_lib_ext.h"
#include "game_fonts.h"
#include "packet/shared_packets.h"
#include <string>
#include <string_view>

using namespace hb::shared::net;

Overlay_LogResMsg::Overlay_LogResMsg(CGame* game)
    : IGameScreen(game)
{
}

void Overlay_LogResMsg::on_initialize()
{
    m_result = m_game->m_login_result;

    audio_manager::get().stop_sound(sound_type::effect, 38);

    int dlgX, dlgY;
    get_centered_notice_pos(dlgX, dlgY);

    m_controls.set_screen_size(LOGICAL_WIDTH(), LOGICAL_HEIGHT());
    m_controls.set_hover_focus(false);
    m_controls.set_default_button(BTN_OK);

    auto* btn_ok = m_controls.add<cc::button>(BTN_OK, cc::rect{dlgX + 208, dlgY + 119, ui_layout::btn_size_x, ui_layout::btn_size_y});
    btn_ok->set_click_sound([this] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
    btn_ok->set_on_click([this](int) {
        handle_dismiss();
    });
    btn_ok->set_render_handler([this](const cc::control& c) {
        auto sb = c.screen_bounds();
        int frame = c.is_highlighted() ? 1 : 0;
        hb::client::draw_text_button(m_game, sb.x, sb.y, frame);
    });

    m_controls.set_focus_order({BTN_OK});
    m_controls.set_focus(BTN_OK);

    // Discard stale key state so Enter held from the previous screen
    // doesn't immediately fire the OK button on the first frame.
    discard_pending_controls_input(m_controls);
}
void Overlay_LogResMsg::handle_dismiss()
{
    // Note: clear_overlay() is not needed here as change_game_mode will either:
    // - Call set_screen<T>() which clears overlays automatically
    // - Call set_overlay<T>() which clears existing overlays automatically

    switch (m_result.return_to)
    {
    case hb::client::login_return::create_account:
        hb::client::change_game_mode(m_game, GameMode::CreateNewAccount);
        break;
    case hb::client::login_return::create_character:
        hb::client::change_game_mode(m_game, GameMode::CreateNewCharacter);
        break;
    case hb::client::login_return::select_character:
        hb::client::change_game_mode(m_game, GameMode::SelectCharacter);
        break;
    case hb::client::login_return::change_password:
        hb::client::change_game_mode(m_game, GameMode::ChangePassword);
        break;
    case hb::client::login_return::main_menu:
    default:
        hb::client::change_game_mode(m_game, GameMode::MainMenu);
        break;
    }
}

void Overlay_LogResMsg::on_update()
{
    update_controls(m_controls);

    // ESC also dismisses
    if (m_controls.escape_pressed())
    {
        handle_dismiss();
        return;
    }
}

/// <summary>The localization key prefix of a message code (its .title and .body entries); empty for a code this client does not know.</summary>
/// <tags>login result, message, title</tags>
static std::string_view message_key(hb::client::login_message::type message)
{
	switch (message)
	{
	case hb::client::login_message::wrong_password: return "overlay.log_res.wrong_password";
	case hb::client::login_message::no_such_account: return "overlay.log_res.no_such_account";
	case hb::client::login_message::game_server_unreachable: return "overlay.log_res.game_server_unreachable";
	case hb::client::login_message::account_created: return "overlay.log_res.account_created";
	case hb::client::login_message::account_failed: return "overlay.log_res.account_failed";
	case hb::client::login_message::character_created: return "overlay.log_res.character_created";
	case hb::client::login_message::character_failed: return "overlay.log_res.character_failed";
	case hb::client::login_message::character_deleted: return "overlay.log_res.character_deleted";
	case hb::client::login_message::password_changed: return "overlay.log_res.password_changed";
	case hb::client::login_message::password_change_failed: return "overlay.log_res.password_change_failed";
	case hb::client::login_message::world_server_full: return "overlay.log_res.world_server_full";
	case hb::client::login_message::request_refused: return "overlay.log_res.request_refused";
	default: return {};
	}
}

/// <summary>The localization key of a login_fail_reason's line; empty for none and for a value this client does not know.</summary>
/// <tags>login, reason, message, protocol 5</tags>
static std::string_view reason_key(uint8_t reason)
{
	switch (reason)
	{
	case login_fail_reason::name_taken: return "login.refused.name_taken";
	case login_fail_reason::invalid_name: return "login.refused.invalid_name";
	case login_fail_reason::invalid_stats: return "login.refused.invalid_stats";
	case login_fail_reason::invalid_class: return "login.refused.invalid_class";
	case login_fail_reason::wrong_password: return "login.refused.wrong_password";
	case login_fail_reason::passwords_differ: return "login.refused.passwords_differ";
	case login_fail_reason::server_error: return "login.refused.server_error";
	case login_fail_reason::invalid_password: return "login.refused.invalid_password";
	case login_fail_reason::too_many_attempts: return "login.refused.too_many_attempts";
	case login_fail_reason::no_such_character: return "login.refused.no_such_character";
	case login_fail_reason::wrong_world: return "login.refused.wrong_world";
	default: return {};
	}
}

void show_log_result(CGame* game, hb::client::login_return::type return_to, hb::client::login_message::type message)
{
    game->m_login_result = {return_to, message, static_cast<uint8_t>(login_fail_reason::none)};
    hb::client::change_game_mode(game, GameMode::LogResMsg);
}

void show_log_result(CGame* game, hb::client::login_return::type return_to, hb::client::login_message::type message, char* data, uint32_t msg_size)
{
    const auto* result = hb::net::PacketCast<hb::net::PacketLogResult>(data, msg_size);
    const uint8_t reason = result ? result->reason : static_cast<uint8_t>(login_fail_reason::none);
    game->m_login_result = {return_to, message,
        !reason_key(reason).empty() ? reason : static_cast<uint8_t>(login_fail_reason::none)};
    hb::client::change_game_mode(game, GameMode::LogResMsg);
}

void Overlay_LogResMsg::render_message(int dlgX, int dlgY)
{
    constexpr int body_y = 70;
    constexpr int reason_y = 92;
    const std::string_view prefix = message_key(m_result.message);
    const std::string_view reason = reason_key(m_result.reason);
    if (!prefix.empty())
    {
        const int y = m_result.message == hb::client::login_message::world_server_full ? 85 : body_y;
        const int step = m_result.message == hb::client::login_message::no_such_account ? 20 : 15;   // as the original spaced it
        put_aligned_lines(dlgX + 36, dlgX + 291, dlgY + y, hb::client::tr(std::string(prefix) + ".body"), step);
    }
    if (m_result.message == hb::client::login_message::request_refused && reason.empty())
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + reason_y, hb::client::tr("overlay.log_res.request_refused.password_hint"));
    if (!reason.empty())
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + reason_y, hb::client::tr(reason));
}

void Overlay_LogResMsg::on_render()
{
    int dlgX, dlgY;
    const std::string_view prefix = message_key(m_result.message);
    draw_centered_notice_frame(dlgX, dlgY, prefix.empty() ? std::string_view{} : std::string_view(hb::client::tr(std::string(prefix) + ".title")), 46);

    render_message(dlgX, dlgY);

    m_controls.render();
}
