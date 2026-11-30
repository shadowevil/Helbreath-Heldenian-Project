#pragma once

#include <cstddef>

class CGame;
class CClient;

namespace hb::server::teleport_handler
{

bool claim_teleport_approval(CClient* client);

void request_teleport_handler(CGame& game, int client_h, const char * data, const char * map_name = 0, int dX = -1, int dY = -1);

/// <summary>A recall the server decides on its own tick: a map that is not loaded is logged, the player is not told.</summary>
/// <tags>teleport, force recall</tags>
/// <remarks>Most callers repeat it until it works and send ToBeRecalled first. TeleportRejected would cancel a teleport auth the client waits for.</remarks>
void force_recall_teleport(CGame& game, int client_h, const char* data, const char* map_name = nullptr, int dX = -1, int dY = -1);

/// <summary>Places a player who was just revived (restart or resurrection) on the named map.</summary>
/// <tags>teleport, revival</tags>
/// <remarks>When that is refused, the player is placed on the map they are on: the client shows them dead until then, and they hold no tile.</remarks>
void revival_teleport(CGame& game, int client_h, const char* map_name, int dX, int dY);

void request_teleport_auth_handler(CGame& game, int client_h, const char * data);

} // namespace hb::server::teleport_handler
