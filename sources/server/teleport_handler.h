#pragma once

#include <cstddef>

class CGame;
class CClient;

namespace hb::server::teleport_handler
{

bool claim_teleport_approval(CClient* client);

void request_teleport_handler(CGame& game, int client_h, const char * data, const char * map_name = 0, int dX = -1, int dY = -1);

void request_teleport_auth_handler(CGame& game, int client_h, const char * data);

} // namespace hb::server::teleport_handler
