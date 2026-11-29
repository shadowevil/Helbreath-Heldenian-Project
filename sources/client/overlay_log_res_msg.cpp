// overlay_log_res_msg.cpp: Login/Account result message overlay

#include "overlay_log_res_msg.h"
#include "game.h"
#include "game_mode_manager.h"
#include "common_types.h"
#include "lan_eng.h"
#include "input.h"
#include "audio_manager.h"
#include "text_lib_ext.h"
#include "game_fonts.h"
#include "packet/shared_packets.h"
#include <cstdio>
#include <string>
#include <string_view>

using namespace hb::shared::net;

Overlay_LogResMsg::Overlay_LogResMsg(CGame* game)
    : IGameScreen(game)
    , m_cReturnDest('1')
    , m_cMsgCode('1')
    , m_reason(0)
{
}

void Overlay_LogResMsg::on_initialize()
{
    m_cReturnDest = m_game->m_msg[0];
    m_cMsgCode = m_game->m_msg[1];
    m_reason = (m_game->m_msg[2] >= '1' && m_game->m_msg[2] <= '7') ? static_cast<uint8_t>(m_game->m_msg[2] - '0') : 0;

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
        m_game->draw_text_button(sb.x, sb.y, frame);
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

    switch (m_cReturnDest)
    {
    case '0':
        m_game->change_game_mode(GameMode::CreateNewAccount);
        break;
    case '1':
        m_game->change_game_mode(GameMode::MainMenu);
        break;
    case '2':
        m_game->change_game_mode(GameMode::CreateNewCharacter);
        break;
    case '3':
    case '4':
        m_game->change_game_mode(GameMode::SelectCharacter);
        break;
    case '5':
        m_game->change_game_mode(GameMode::MainMenu);
        break;
    case '6':
        switch (m_cMsgCode)
        {
        case 'B':
            m_game->change_game_mode(GameMode::MainMenu);
            break;
        case 'C':
            m_game->change_game_mode(GameMode::ChangePassword);
            break;
        default:
            m_game->change_game_mode(GameMode::MainMenu);
            break;
        }
        break;
    default:
        m_game->change_game_mode(GameMode::MainMenu);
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
static std::string_view message_title(char code)
{
	switch (code)
	{
	case '1': return "Password is not correct!";
	case '2': return "Not existing account!";
	case '3': return "Can not connect to game server!";
	case '4': return "New account created.";
	case '5': return "Can not create new account!";
	case '7': return "New character created.";
	case '8': return "Can not create new character!";
	case 'A': return "Character deleted.";
	case 'B': return "Password changed.";
	case 'C': return "Can not change password!";
	case 'J': return "World Server Full";
	default: return {};
	}
}

/// <summary>The player-facing line for a login_fail_reason; null for none and for a value this client does not know.</summary>
/// <tags>login, reason, message, protocol 5</tags>
static const char* reason_text(uint8_t reason)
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
	default: return nullptr;
	}
}

void show_log_result(CGame* game, const char* dest_and_code, char* data, uint32_t msg_size)
{
    const auto* result = hb::net::PacketCast<hb::net::PacketLogResult>(data, msg_size);
    const uint8_t reason = result ? result->reason : static_cast<uint8_t>(login_fail_reason::none);
    std::snprintf(game->m_msg, sizeof(game->m_msg), "%.2s%c", dest_and_code,
        (reason >= login_fail_reason::name_taken && reason <= login_fail_reason::server_error) ? static_cast<char>('0' + reason) : '0');
    game->change_game_mode(GameMode::LogResMsg);
}

void Overlay_LogResMsg::render_message(int dlgX, int dlgY)
{
    switch (m_cMsgCode)
    {
    case '1':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG5);
        break;

    case '2':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG6);
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 90, UPDATE_SCREEN_ON_LOG_MSG7);
        break;

    case '3':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG8);
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 85, UPDATE_SCREEN_ON_LOG_MSG9);
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 100, UPDATE_SCREEN_ON_LOG_MSG10);
        break;

    case '4':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG11);
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 85, UPDATE_SCREEN_ON_LOG_MSG12);
        break;

    case '5':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG13);
        break;

    case '7':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG16);
        break;

    case '8':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG17);
        break;

    case 'A':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG20);
        break;

    case 'B':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG21);
        break;

    case 'C':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 70, UPDATE_SCREEN_ON_LOG_MSG22);
        break;

    case 'J':
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 85, "Please ! Try Other World Server");
        break;
    }

    if (const char* reason = reason_text(m_reason))
        put_aligned_string(dlgX + 36, dlgX + 291, dlgY + 92, reason);
}

void Overlay_LogResMsg::on_render()
{
    int dlgX, dlgY;
    draw_centered_notice_frame(dlgX, dlgY, message_title(m_cMsgCode), 46);

    render_message(dlgX, dlgY);

    m_controls.render();
}
