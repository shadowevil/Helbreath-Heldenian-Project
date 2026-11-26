// action_pipeline.h: the one path a player's motion request takes on the server (HH-0132, P1a of the
// action-system overhaul).
//
// validate -> resolve -> begin -> emit:
//   validate  whitelist the action, then the timing gates: the server-clock budget (action_state) and the 3.82
//             client-clock checks. A timing failure refuses that one request with MotionReject; only gross abuse
//             disconnects.
//   resolve   the existing per-action handlers, unchanged. Resolution is instant (3.82 feel).
//   begin     charge the accepted action to the budget. It comes after resolve because resolution is instant and
//             only an action the handler accepted is charged; a later phase with delayed resolution moves it.
//   emit      the reaction events (action_started, then moved when the tile changed; reactions.h), the one
//             motion broadcast (broadcast.h) with what ran around it in 3.82, then the post-steps (killed check,
//             clock records).
//
// Players only. The wire is unchanged: no new replies, the client sees the same 3.82 messages.

#pragma once

#include <cstdint>
#include "direction_helpers.h"

class CGame;

namespace hb::server::action
{

// A CommandMotion request as the client sent it.
struct motion_request
{
	int action;                              // hb::shared::action::Type
	short x, y;                              // where the client says the player stands
	hb::shared::direction::direction dir;
	short dx, dy;                            // target tile (attack, magic)
	short type;                              // attack type
	uint16_t target_id;                      // attack target object id
	uint32_t client_time;                    // the client's own clock, ms
};

// client_motion_move_handler's answer when the step was blocked and MoveReject already sent (besides 0 dropped,
// 1 accepted, 2 position desync).
constexpr int move_blocked = 3;

// Runs one request for client_h, which must exist, be initialised and be alive. client_h may be disconnected on
// return (socket error, gross abuse).
void handle_motion(CGame& game, int client_h, motion_request request);

} // namespace hb::server::action
