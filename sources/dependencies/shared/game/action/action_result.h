// action_result.h: why an action request was accepted or refused (HH-0132, P1a of the action-system overhaul).
//
// Server-side vocabulary only in P1a: the wire still carries the 3.82 replies (MotionReject, MoveReject,
// confirms), so a reason never reaches the client. It names the refusal in logs and lets later phases map each
// reason to a client reaction (snap, wait, re-path) once the protocol carries it.

#pragma once

#include <cstdint>
#include <string_view>

namespace hb::shared::action
{

namespace action_result
{
	enum type : uint8_t
	{
		accepted = 0,
		too_early,          // server clock: the action budget is spent (rolling budget past its allowance)
		client_clock_fast,  // client clock: time_ms gap below the action's floor (3.82 frequency checks)
		batch_too_fast,     // client clock: 7 swings faster than 7 swing times (3.82 batch check)
	};
}

constexpr std::string_view to_string(action_result::type result)
{
	switch (result)
	{
	case action_result::accepted:          return "accepted";
	case action_result::too_early:         return "too_early";
	case action_result::client_clock_fast: return "client_clock_fast";
	case action_result::batch_too_fast:    return "batch_too_fast";
	}
	return "unknown";
}

} // namespace hb::shared::action
