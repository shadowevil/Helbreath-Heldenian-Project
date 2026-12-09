#pragma once

#include <cstddef>
#include <cstdint>
#include "common_types.h"

class CGame;

class CClient;

namespace hb::server::client_common_handler
{

/// <summary>A spell release (CommonType::Magic) must follow its precast, an accepted Magic motion of the same spell on the same tile, and is bounded by the shared action budget with its own allowance_ms, smaller than the motions' (timing.spell_release_allowance_ms; action_state::take_precast, HH-0270 H2, HH-0469). Without a precast a modified client casts with no warning to others and no window for damage to interrupt it. A refused release is dropped, as the cast gates drop theirs (no mana spent). The log is capped per player: a timing refusal, which jitter can cause, is a plain note; the others go to the security log.</summary>
/// <tags>packet, security, spell, precast</tags>
bool claim_spell_release(CClient* client, short magic_type, uint32_t allowance_ms);

/// <summary>Dispatches a CommandCommon request by its msg_type: each sub-type that carries data is read whole as its own protocol 5 struct.</summary>
/// <tags>packet, command common, protocol</tags>
/// <remarks>The envelope is the bare PacketHeader, so the player's tile and direction are the server's own. A struct shorter than its sub-type's is refused (refuse_short_packet, which may delete the client). The case returns at once on a refusal.</remarks>
void dispatch(CGame& game, int client_h, char* data, std::size_t msg_size);

} // namespace hb::server::client_common_handler
