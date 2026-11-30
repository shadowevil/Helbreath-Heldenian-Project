#pragma once

#include <cstdint>

class CGame;

namespace hb::server::player_persistence
{

bool load_player_data_from_db(CGame& game, int client_h);

void init_player_data(CGame& game, int client_h, char * data, uint32_t size);

int save_all_players(CGame& game);

bool check_character_data(CGame& game, int client_h);

} // namespace hb::server::player_persistence
