#pragma once

#include "appearance.h"
#include "direction_helpers.h"
#include "packet/packet_map.h"

class CGame;

namespace hb::server::map_data_compose
{

hb::shared::entity::PlayerAppearance build_broadcast_appearance(CGame& game, int client_h);

void fill_player_map_object(CGame& game, hb::net::PacketMapDataObjectPlayer& obj, short owner_h, int viewer_h);

void fill_npc_map_object(CGame& game, hb::net::PacketMapDataObjectNpc& obj, short owner_h, int viewer_h);

/// <summary>Writes the init map data of the window at sX, sY as the client sees it. records_known (the default) restarts
/// the client's known entity set from what this writes; false leaves it alone (a /spectate snapshot of another client).</summary>
int  compose_init_map_data(CGame& game, short sX, short sY, int client_h, char * data, bool records_known = true);

int compose_move_map_data(CGame& game, short sX, short sY, int client_h, hb::shared::direction::direction dir, char * data);

} // namespace hb::server::map_data_compose
