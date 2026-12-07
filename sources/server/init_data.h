#pragma once

#include <cstddef>

class CGame;

namespace hb::server::init_data
{

void request_init_data_handler(CGame& game, int client_h, char * data, char key, size_t msg_size = 0);

/// <summary>Sends the player's snapshot to its own socket: stats, items, bank and mastery, item positions, the init data
/// of where it stands (no move, no map change) and the HUD notifies. Nothing about the player changes. records_known
/// false leaves its known entity set alone (a snapshot diverted to a spectating GM, HH-0679); true rebuilds it from the
/// map data, as init data does. The bag keeps its empty slots, so each item keeps its index. False when a send
/// failed.</summary>
/// <tags>init data, snapshot, spectate</tags>
bool send_snapshot(CGame& game, int client_h, bool records_known);

} // namespace hb::server::init_data
