// overlay_log_res_msg.cpp: Login/Account result message overlay

#include "overlay_log_res_msg.h"
#include "game.h"
#include "panel_kit.h"
#include "game_mode_manager.h"
#include "common_types.h"
#include "lan_eng.h"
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

/// <summary>The kit title of a message code; empty for the codes that show only body lines.</summary>
/// <tags>login result, message, title</tags>
static std::string_view message_title(hb::client::login_message::type message)
{
	switch (message)
	{
	case hb::client::login_message::wrong_password: return "Password is not correct!";
	case hb::client::login_message::no_such_account: return "Not existing account!";
	case hb::client::login_message::game_server_unreachable: return "Can not connect to game server!";
	case hb::client::login_message::account_created: return "New account created.";
	case hb::client::login_message::account_failed: return "Can not create new account!";
	case hb::client::login_message::character_created: return "New character created.";
	case hb::client::login_message::character_failed: return "Can not create new character!";
	case hb::client::login_message::character_deleted: return "Character deleted.";
	case hb::client::login_message::password_changed: return "Password changed.";
	case hb::client::login_message::password_change_failed: return "Can not change password!";
	case hb::client::login_message::world_server_full: return "World Server Full";
	case hb::client::login_message::request_refused: return "Request refused!";
	default: return {};
	}
}

/// <summary>The player-facing line for a login_fail_reason; empty for none and for a value this client does not know.</summary>
/// <tags>login, reason, message, protocol 5</tags>
static std::string_view reason_text(uint8_t reason)
{
	switch (reason)
	{
	case login_fail_reason::name_taken: return UPDATE_SCREEN_ON_LOG_REASON_NAME_TAKEN;
	case login_fail_reason::invalid_name: return UPDATE_SCREEN_ON_LOG_REASON_INVALID_NAME;
	case login_fail_reason::invalid_stats: return UPDATE_SCREEN_ON_LOG_REASON_INVALID_STATS;
	case login_fail_reason::invalid_class: return UPDATE_SCREEN_ON_LOG_REASON_INVALID_CLASS;
	case login_fail_reason::wrong_password: return UPDATE_SCREEN_ON_LOG_REASON_WRONG_PASSWORD;
	case login_fail_reason::passwords_differ: return UPDATE_SCREEN_ON_LOG_REASON_PASSWORDS_DIFFER;
	case login_fail_reason::server_error: return UPDATE_SCREEN_ON_LOG_REASON_SERVER_ERROR;
	case login_fail_reason::invalid_password: return new_password_rule_text;
	case login_fail_reason::too_many_attempts: return log_reason_too_many_attempts;
	case login_fail_reason::no_such_character: return log_reason_no_such_character;
	case login_fail_reason::wrong_world: return log_reason_wrong_world;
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
        !reason_text(reason).empty() ? reason : static_cast<uint8_t>(login_fail_reason::none)};
    hb::client::change_game_mode(game, GameMode::LogResMsg);
}

void Overlay_LogResMsg::render_message(int dlgX, int dlgY)
{
    switch (m_result.message)
    {
    case hb::client::login_message::wrong_password:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG5);
        break;

    case hb::client::login_message::no_such_account:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG6);
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 90, UPDATE_SCREEN_ON_LOG_MSG7);
        break;

    case hb::client::login_message::game_server_unreachable:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG8);
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 85, UPDATE_SCREEN_ON_LOG_MSG9);
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 100, UPDATE_SCREEN_ON_LOG_MSG10);
        break;

    case hb::client::login_message::account_created:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG11);
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 85, UPDATE_SCREEN_ON_LOG_MSG12);
        break;

    case hb::client::login_message::account_failed:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG13);
        break;

    case hb::client::login_message::character_created:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG16);
        break;

    case hb::client::login_message::character_failed:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG17);
        break;

    case hb::client::login_message::character_deleted:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG20);
        break;

    case hb::client::login_message::password_changed:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG21);
        break;

    case hb::client::login_message::password_change_failed:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG22);
        break;

    case hb::client::login_message::world_server_full:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 85, "Please ! Try Other World Server");
        break;

    case hb::client::login_message::request_refused:
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, request_refused_text);
        if (reason_text(m_result.reason).empty())
            put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 92, request_refused_password_text);
        break;
    }

    if (const std::string reason(reason_text(m_result.reason)); !reason.empty())
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 92, reason.c_str());
}

void Overlay_LogResMsg::on_render()
{
    int dlgX, dlgY;
    draw_centered_notice_frame(dlgX, dlgY, message_title(m_result.message), 46);

    render_message(dlgX, dlgY);

    m_controls.render();
}
