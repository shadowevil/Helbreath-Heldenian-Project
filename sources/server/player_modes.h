#pragma once

class CGame;

namespace hb::server::player_modes
{

void toggle_combat_mode_handler(CGame& game, int client_h);

void toggle_safe_attack_mode_handler(CGame& game, int client_h);

void request_change_play_mode(CGame& game, int client_h);

void set_playing_status(CGame& game, int client_h);

void force_change_play_mode(CGame& game, int client_h, bool notify);

} // namespace hb::server::player_modes
