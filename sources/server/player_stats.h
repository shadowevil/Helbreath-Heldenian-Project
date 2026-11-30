#pragma once

class CGame;

namespace hb::server::player_stats
{

int calc_max_load(CGame& game, int client_h);

int calc_total_weight(CGame& game, int client_h);

void restore_player_characteristics(CGame& game, int client_h);

int  get_max_hp(CGame& game, int client_h);

int  get_max_mp(CGame& game, int client_h);

int  get_max_sp(CGame& game, int client_h);

bool add_client_short_cut(CGame& game, int client_h);

void remove_client_short_cut(CGame& game, int client_h);

} // namespace hb::server::player_stats
