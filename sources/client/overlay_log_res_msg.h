// overlay_log_res_msg.h: Login/Account result message overlay
// Displays various login, account creation, and character operation results.
// Has an OK button that transitions based on context.

#pragma once

#include "game_screen.h"
#include "ccontrols.h"
#include "login_result.h"

class Overlay_LogResMsg : public IGameScreen
{
public:
    SCREEN_TYPE(Overlay_LogResMsg)

    // The request is read from CGame::m_login_result in on_initialize(): where to return when
    // dismissed, the message to show, and an optional login_fail_reason line (protocol 5).
    explicit Overlay_LogResMsg(CGame* game);
    ~Overlay_LogResMsg() override = default;

    void on_initialize() override;
    void on_update() override;
    void on_render() override;

#ifdef DEF_CLAUDE_TESTING
    cc::control_collection* agent_controls() override { return &m_controls; }
    std::span<const agent_control_name> agent_control_names() const override
    {
        static constexpr agent_control_name names[] = {
            {BTN_OK, "log_res_msg.ok"},
        };
        return names;
    }
#endif

private:
    void handle_dismiss();
    void render_message(int dlgX, int dlgY);

    static constexpr int BTN_OK = 1;

    cc::control_collection m_controls;

    hb::client::login_result m_result;
};

/// <summary>Shows the login-result overlay with no reason line.</summary>
/// <tags>login, overlay</tags>
/// <param name="return_to">Where to go on dismiss.</param>
/// <param name="message">The message to show.</param>
void show_log_result(CGame* game, hb::client::login_return::type return_to, hb::client::login_message::type message);

/// <summary>Shows the login-result overlay for a failed login-server reply, with the reason the server gave.</summary>
/// <tags>login, reason, overlay, protocol 5</tags>
/// <remarks>The reason is the PacketLogResult byte (login_fail_reason); a reply without it shows no reason line.</remarks>
void show_log_result(CGame* game, hb::client::login_return::type return_to, hb::client::login_message::type message, char* data, uint32_t msg_size);
