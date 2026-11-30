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

int  compose_init_map_data(CGame& game, short sX, short sY, int client_h, char * data);

int compose_move_map_data(CGame& game, short sX, short sY, int client_h, hb::shared::direction::direction dir, char * data);

/// <summary>Fills the move location tables compose_move_map_data reads; the CGame constructor calls it once.</summary>
void BuildMoveLocTables();

} // namespace hb::server::map_data_compose
