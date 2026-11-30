#pragma once

#include "common_types.h"

class CGame;

class CClient;

namespace hb::server::client_common_handler
{

/// <summary>A spell release (CommonType::Magic) must follow its precast, an accepted Magic motion of the same spell on the same tile, and is bounded by the shared action budget, with the same burst allowance as the next motion (action_state::take_precast, HH-0270 H2). Without a precast a modified client casts with no warning to others and no window for damage to interrupt it. A refused release is dropped, as the cast gates drop theirs (no mana spent). The log is capped per player: a timing refusal, which jitter can cause, is a plain note; the others go to the security log.</summary>
/// <tags>packet, security, spell, precast</tags>
bool claim_spell_release(CClient* client, short magic_type);

/// <summary>Dispatches a CommandCommon request by its msg_type to the handler of that sub-type.</summary>
/// <tags>packet, command common</tags>
void dispatch(CGame& game, int client_h, char* data, std::size_t msg_size);

} // namespace hb::server::client_common_handler
