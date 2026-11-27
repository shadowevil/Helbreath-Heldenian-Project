// motion_reply.h: the server's replies to a player's motion request (HH-0134, P3 of the action-system overhaul).
//
// Every confirm but a step's MoveConfirm, and every refusal of a motion request, leaves the server through here; a
// refusal is named by its motion_reject reason. The wire still carries the 3.82 replies: the header-only confirms,
// MotionReject (the tile the server has) for every refusal but a blocked step, and MoveReject (the player's full
// appearance) plus a NullAction broadcast for a blocked step. The reason is logged only; a later cycle puts it on
// the wire.

#pragma once

#include "game/action/action_result.h"

class CGame;

namespace hb::server::action::motion_reply
{

// The confirm of an accepted stop, Attack, GetItem or Magic: MotionAttackConfirm for an Attack, MotionConfirm for
// the rest (header only, 3.82). A step's MoveConfirm carries map data and stays with the move handler. client_h must
// exist and be initialised. Returns false when the send failed and client_h was disconnected.
bool confirm(CGame& game, int client_h, int action);

// MotionReject: the client snaps back to the tile the server has. Marks the move blocked (the next 3.82
// client-clock move check is skipped). client_h must exist and be initialised. log: write the capped debug line
// with the reason; false when the caller logs the refusal itself (the pipeline's security line). Returns false when
// the send failed and client_h was disconnected.
bool reject(CGame& game, int client_h, hb::shared::action::motion_reject::type reason, bool log);

// A step the server could not make: MoveReject, then NullAction to the clients near the player (the owner
// included). Marks the move blocked and writes the capped debug line. client_h must exist and be initialised.
// Returns false when the send failed and client_h was disconnected; nothing is broadcast then.
bool move_reject(CGame& game, int client_h, hb::shared::action::motion_reject::type reason);

} // namespace hb::server::action::motion_reply
