#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

class CGame;
class CClient;

namespace hb::server::packet_guard
{

/// <summary>True when (x, y) is within the player's view reach plus its buffer.</summary>
/// <tags>packet, security, range</tags>
bool within_view(const CClient& client, short x, short y);

/// <summary>Refuses a client message shorter than the struct its handler reads (HH-0209 to HH-0211): a rate-capped security line, and a violation on the player's counter, which disconnects at its threshold.</summary>
/// <tags>packet, security</tags>
/// <remarks>Only a forged client sends one. The client may be deleted here, so the caller returns at once without touching it.</remarks>
void refuse_short_packet(CGame& game, int client_h, const char* data, std::size_t msg_size, std::size_t expected);

/// <summary>Logs a refused request that names an object the server will not act on, capped per client by its refusal limiter.</summary>
/// <tags>packet, security, rate limit</tags>
void log_target_refusal(CGame& game, int client_h, std::string_view request, std::string_view reason, uint16_t object_id);

/// <summary>Logs a message id the server does not know, capped per client by its refusal limiter.</summary>
/// <tags>packet, security, rate limit</tags>
/// <remarks>The body is the client's raw bytes: never logged.</remarks>
void log_unknown_message(CGame& game, int client_h, std::uint32_t msg_id);

/// <summary>The NPC a request names by its object id (sell, repair, purchase, talk, give): alive and on the player's map, and with on_screen also within the player's view and its buffer. Otherwise a capped security line and -1.</summary>
/// <tags>npc, packet, security, range</tags>
/// <remarks>The shop, bank and repair dialogs stay open anywhere on the map (only a map change closes them, HH-0271), so those requests check the map, not a tile range.</remarks>
int find_request_npc(CGame& game, int client_h, uint16_t npc_object_id, bool on_screen, std::string_view request);

/// <summary>True when a live NPC of this type is on the player's map, for a request that names its NPC by name or not at all (the city hall teleport list and charged teleport). Otherwise a capped security line and false.</summary>
/// <tags>npc, packet, security</tags>
/// <remarks>The map, not a tile range, as find_request_npc without on_screen: the menu stays open anywhere on the map (HH-0271), so a range would refuse an honest player who walked to the door. Walks the active NPC list (CEntityManager::get_active_entity_list), not every slot.</remarks>
bool npc_type_on_map(CGame& game, int client_h, short npc_type, std::string_view request);

/// <summary>The player or NPC a give or trade names by its object id: another live player on the giver's map within view, or an NPC as find_request_npc finds it. Otherwise a capped security line and false.</summary>
/// <tags>give, exchange, packet, security, range</tags>
/// <remarks>The client gates a give at 4 tiles when it is clicked; the view range leaves the target room to move before the request arrives.</remarks>
bool find_give_target(CGame& game, int client_h, uint16_t object_id, std::string_view request, short& owner_h, char& owner_type);

} // namespace hb::server::packet_guard
