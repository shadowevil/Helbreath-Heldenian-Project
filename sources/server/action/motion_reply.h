// motion_reply.h: the server's replies to a player's motion request (HH-0134, P3 of the action-system overhaul).
//
// Every confirm but a step's MoveConfirm (it carries map data and stays with the move handler), and every refusal
// of a motion request, leaves the server through here. Each reply echoes the request's seq (packet_motion.h):
// MotionConfirm for an accepted stop, Attack, GetItem or Magic, and MotionReject, with its motion_reject reason,
// for every refusal. A blocked step's reject is followed by a NullAction broadcast.

#pragma once

#include <cstdint>
#include "game/action/action_result.h"

class CGame;

namespace hb::server::action::motion_reply
{

/// <summary>Sends MotionConfirm; client_h must exist and be initialised. Returns false when the send failed and client_h was disconnected.</summary>
/// <tags>confirm</tags>
bool confirm(CGame& game, int client_h, std::uint16_t seq);

/// <summary>Sends MotionReject with where the server has the player, the reason and, for too_fast, how long until the server admits a request again (wait_ms, else 0).</summary>
/// <tags>reject</tags>
/// <remarks>client_h must exist and be initialised. log writes the capped debug line with the reason; pass false when the caller logs the refusal itself (the pipeline's security line). Returns false when the send failed and client_h was disconnected.</remarks>
bool reject(CGame& game, int client_h, std::uint16_t seq, hb::shared::action::motion_reject::type reason,
	std::uint16_t wait_ms, bool log);

/// <summary>Answers a step the server could not make: reject (logged, wait_ms 0), then NullAction to the clients near the player, the owner included.</summary>
/// <tags>reject, step</tags>
/// <remarks>client_h must exist and be initialised. Returns false when the send failed and client_h was disconnected; nothing is broadcast then.</remarks>
bool reject_step(CGame& game, int client_h, std::uint16_t seq, hb::shared::action::motion_reject::type reason);

} // namespace hb::server::action::motion_reply
