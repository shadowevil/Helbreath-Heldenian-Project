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

// MotionConfirm. client_h must exist and be initialised. Returns false when the send failed and client_h was
// disconnected.
bool confirm(CGame& game, int client_h, std::uint16_t seq);

// MotionReject: where the server has the player, the reason and, for too_fast, how long until the server admits a
// request again (wait_ms, else 0). Marks the move blocked (the next 3.82 client-clock move check is skipped).
// client_h must exist and be initialised. log: write the capped debug line with the reason; false when the caller
// logs the refusal itself (the pipeline's security line). Returns false when the send failed and client_h was
// disconnected.
bool reject(CGame& game, int client_h, std::uint16_t seq, hb::shared::action::motion_reject::type reason,
	std::uint16_t wait_ms, bool log);

// A step the server could not make: reject (logged, wait_ms 0), then NullAction to the clients near the player
// (the owner included). client_h must exist and be initialised. Returns false when the send failed and client_h was
// disconnected; nothing is broadcast then.
bool reject_step(CGame& game, int client_h, std::uint16_t seq, hb::shared::action::motion_reject::type reason);

} // namespace hb::server::action::motion_reply
