// overlay_connection_lost.cpp: Connection lost notification overlay

#include "overlay_connection_lost.h"
#include "game.h"
#include "game_mode_manager.h"
#include "common_types.h"
#include "localization.h"
#include "audio_manager.h"
#include "text_lib_ext.h"
#include "game_fonts.h"
using namespace hb::client::sprite_id;

Overlay_ConnectionLost::Overlay_ConnectionLost(CGame* game)
    : IGameScreen(game)
{
}

void Overlay_ConnectionLost::on_initialize()
{
    m_dwStartTime = GameClock::get_time_ms();
    m_iFrameCount = 0;

    audio_manager::get().stop_sound(sound_type::effect, 38);
    audio_manager::get().stop_music();
}
void Overlay_ConnectionLost::on_update()
{
    m_iFrameCount++;
    if (m_iFrameCount > 100) m_iFrameCount = 100;

    // Auto-transition to MainMenu after 5 seconds
    uint32_t elapsed = GameClock::get_time_ms() - m_dwStartTime;
    if (elapsed > 5000)
    {
        hb::client::change_game_mode(m_game, GameMode::MainMenu);
    }
}

void Overlay_ConnectionLost::on_render()
{
    int dlgX, dlgY;
    draw_centered_notice_frame(dlgX, dlgY, hb::client::tr("overlay.connection_lost.title"), 62);
    put_aligned_string(dlgX + 6, dlgX + 312, dlgY + 85, hb::client::tr("overlay.connection_lost.body"));
    draw_version();
}
