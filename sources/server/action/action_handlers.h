// action_handlers.h: the server's row per player action (HH-0265 C3, the action-handler registry).
//
// The shared row (game/action/action_def.h) holds what both sides agree on; this row holds what only the server does
// with a request: the gate before the budget, the existing handler that resolves it, the side effects around its one
// broadcast, the broadcast's values and the pipeline's bookkeeping. handle_motion (action_pipeline.cpp) runs them in
// 3.82's order. Every field is a plain function pointer or value; nullptr means the step does nothing for that action.

#pragma once

#include <cstdint>
#include <string_view>
#include "action_pipeline.h"
#include "broadcast.h"
#include "game/action/action_result.h"

class CGame;
class CClient;

namespace hb::server::action
{

// A request the gate refused: the MotionReject reason, and the detail the security log names it by.
struct gate_refusal
{
	hb::shared::action::motion_reject::type reason;
	std::string_view detail;
};

struct action_handler
{
	int id; // hb::shared::action::Type value

	// Before the budget: refuses a request the action does not allow now (sets refusal, returns false). The refusal is
	// not a timing one. nullptr = every request passes.
	bool (*gate)(CClient& client, const motion_request& request, uint32_t now, gate_refusal& refusal);

	// The existing handler. Returns 0 (could not run), 1 (accepted), 2 (rejected: position desync) or move_blocked
	// with blocked_reason set. It may rewrite the request (the attack type) for the steps after it.
	int (*resolve)(CGame& game, int client_h, motion_request& request,
		hb::shared::action::motion_reject::type& blocked_reason);

	// Just before the accepted action's broadcast, on the live client. nullptr = nothing.
	void (*before)(CGame& game, int client_h, CClient& client, const motion_request& request);

	// Just after the broadcast (before it when swing_first applies); the slot may have emptied, so it re-reads it.
	// nullptr = nothing.
	void (*after)(CGame& game, int client_h, const motion_request& request);

	// The broadcast's three values. nullptr = zeros.
	motion_payload (*payload)(const CClient& client, const motion_request& request);

	bool kill_check;    // a move can leave hp at 0 (spike tiles): run the killed handler after it
	bool charge_failed; // a step the server could not make is charged failed_move_cost_ms
	bool confirm;       // the pipeline sends the confirm; a step's MoveConfirm comes from the move handler
	bool swing_first = false; // an invisible player's `after` is a swing that can reveal him: it runs before the broadcast
};

/// <summary>Returns the row for an action a client may request, or nullptr; anything else (Damage, Dying, NullAction, unknown ids) is refused as invalid.</summary>
/// <tags>motion, action registry</tags>
[[nodiscard]] const action_handler* find_handler(int action);

} // namespace hb::server::action

namespace hb::server::action
{

int  client_motion_attack_handler(CGame& game, int client_h, short sX, short sY, short dX, short dY, short type, hb::shared::direction::direction dir, uint16_t target_object_id, bool is_dash = false);

} // namespace hb::server::action
