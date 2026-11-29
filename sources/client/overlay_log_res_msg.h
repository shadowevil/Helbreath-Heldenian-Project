// overlay_log_res_msg.h: Login/Account result message overlay
// Displays various login, account creation, and character operation results.
// Has an OK button that transitions based on context.

#pragma once

#include "game_screen.h"
#include "ccontrols.h"

class Overlay_LogResMsg : public IGameScreen
{
public:
    SCREEN_TYPE(Overlay_LogResMsg)

    // Parameters are read from CGame in on_initialize():
    //   m_game->m_msg[0]: Where to go when dismissed
    //     '0' = CreateNewAccount, '1' = MainMenu, '2' = CreateNewCharacter
    //     '3'/'4' = SelectCharacter, '5' = MainMenu, '6' = context-dependent
    //   m_game->m_msg[1]: Message type to display ('1'-'5', '7', '8', 'A'-'C', 'J')
    //   m_game->m_msg[2]: optional login_fail_reason digit ('1'-'7'), shown as one more line (protocol 5)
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

    char m_cReturnDest;
    char m_cMsgCode;
    uint8_t m_reason;
};

/// <summary>Shows the login-result overlay for a failed login-server reply, with the reason the server gave.</summary>
/// <tags>login, reason, overlay, protocol 5</tags>
/// <param name="dest_and_code">The two characters of m_msg: where to go on dismiss, then the message code.</param>
/// <remarks>The reason is the PacketLogResult byte (login_fail_reason); a reply without it shows no reason line.</remarks>
void show_log_result(CGame* game, const char* dest_and_code, char* data, uint32_t msg_size);
