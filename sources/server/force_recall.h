#pragma once

class CGame;

namespace hb::server::force_recall
{

void set_force_recall_time(CGame& game, int client_h);

void check_force_recall_time(CGame& game, int client_h);

void force_recall_process(CGame& game);

} // namespace hb::server::force_recall
