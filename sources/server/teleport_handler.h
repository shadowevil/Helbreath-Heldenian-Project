#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "action/action_state.h"

class CGame;
class CClient;

namespace hb::server::teleport_handler
{

/// <summary>How long after taking damage (CClient::m_last_damage_taken_time) a player may not leave by recall scroll (HH-0275) or charged teleport (HH-0472), in GameClock ms: the client's scroll rule.</summary>
constexpr std::uint32_t damage_lock_ms = 10000;

/// <summary>What a RequestTeleport finds waiting for it (see action_state::take_teleport_approval).</summary>
using teleport_claim = hb::server::action::action_state::teleport_claim;

/// <summary>RequestTeleport from a client: uses up the approval from RequestTeleportAuth that waits for it.</summary>
/// <tags>teleport, approval</tags>
/// <remarks>A request with no approval behind it is dropped and logged to the security log, capped per player; the honest client never sends one. A stale approval is not logged, it is answered by decline_teleport_request.</remarks>
teleport_claim claim_teleport_approval(CClient* client);

/// <summary>Answers a RequestTeleport whose approval ran late or whose player was moved since, with the map the player stands on.</summary>
/// <tags>teleport, approval, refusal</tags>
/// <remarks>The client waits on a black screen until init data comes, so one approval always owes one answer (HH-0506). The player does not move, keeps targets and summons, and a trade ends because the client closes its trade window on every init data.</remarks>
void decline_teleport_request(CGame& game, int client_h);

/// <summary>True when the server holds a map with exactly this name.</summary>
/// <tags>teleport, map</tags>
/// <remarks>A caller that charges for a teleport (a ticket, a quest, a jail lock) asks first, so a refusal costs nothing (HH-0506).</remarks>
bool is_map_loaded(const CGame& game, std::string_view name);

/// <summary>True when a teleport of this player to the named map would not be refused for the player's state or the map.</summary>
/// <tags>teleport, refusal</tags>
/// <remarks>The tests are a death, a waiting process (a logout), the apocalypse recall ban of the map they are on, and a destination that is not loaded (the map a lock sends the player to, when they are locked). A caller that charges for a teleport (a ticket, a quest) asks first (HH-0506).</remarks>
bool can_teleport_to(const CGame& game, int client_h, std::string_view map_name);

/// <summary>True when the player's recall would not be refused; a recall scroll asks first, so a refusal keeps it (d-131).</summary>
/// <tags>teleport, recall, refusal</tags>
bool can_recall(const CGame& game, int client_h);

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
