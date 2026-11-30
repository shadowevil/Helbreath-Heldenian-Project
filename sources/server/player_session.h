#pragma once

#include <cstdint>

class CGame;

namespace hb::server::player_session
{

int force_player_disconnect(CGame& game, int num);

void force_disconnect_account(CGame& game, char * account_name, uint16_t count);

void request_restart_handler(CGame& game, int client_h);

void request_resurrect_player(CGame& game, int client_h, bool resurrect);

} // namespace hb::server::player_session
