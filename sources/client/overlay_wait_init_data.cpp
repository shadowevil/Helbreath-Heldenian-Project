// overlay_wait_init_data.cpp: Waiting for server init data overlay

#include "overlay_wait_init_data.h"
#include "game.h"
#include "game_mode_manager.h"
#include "common_types.h"
#include "lan_eng.h"
#include "localization.h"
#include "input.h"
#include "text_lib_ext.h"
#include "game_fonts.h"
#include <format>
using namespace hb::client::sprite_id;

Overlay_WaitInitData::Overlay_WaitInitData(CGame* game)
    : IGameScreen(game)
{
}

void Overlay_WaitInitData::on_initialize()
{
    m_dwStartTime = GameClock::get_time_ms();
    m_iFrameCount = 0;
}
void Overlay_WaitInitData::on_update()
{
    uint32_t time = GameClock::get_time_ms();
    uint32_t elapsed = time - m_dwStartTime;

    m_iFrameCount++;
    if (m_iFrameCount > 100) m_iFrameCount = 100;

    // ESC key returns to MainMenu (only after 7 seconds)
    if (hb::shared::input::is_key_pressed(KeyCode::Escape))
    {
        if (elapsed > 7000)
        {
            m_game->login_link().close();
            m_game->game_link().close();

            hb::client::change_game_mode(m_game, GameMode::MainMenu);
            return;
        }
    }
}

void Overlay_WaitInitData::on_render()
{
    std::string G_cTxt;
    uint32_t time = GameClock::get_time_ms();
    uint32_t elapsed = time - m_dwStartTime;

    if (elapsed >= 3000)
    {
        int dlgX, dlgY;
        G_cTxt = std::format("Waiting for response... {}sec", elapsed / 1000);
        draw_centered_notice_frame(dlgX, dlgY, G_cTxt, 72);

        if (elapsed > 7000)
        {
            put_aligned_string(dlgX + 12, dlgX + 305, dlgY + 95, hb::client::tr("ui.connect.wait_init.escape_instructions.line_1"));
            put_aligned_string(dlgX + 12, dlgX + 305, dlgY + 110, hb::client::tr("ui.connect.wait_init.escape_instructions.line_2"));
        }
        else
        {
            put_aligned_string(dlgX + 12, dlgX + 305, dlgY + 100, hb::client::tr("ui.connect.wait_init.connection_pending"));
        }

        draw_version();
    }
}
