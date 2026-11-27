// action_result.h: why an action request was accepted or refused (HH-0132, P1a of the action-system overhaul),
// and the reasons the wire will carry (HH-0134, P3).
//
// action_result is the server-side refusal detail: it names a timing refusal in logs. motion_reject is the coarser
// vocabulary both sides share, one reason per refused motion request, from which the client picks its reaction
// (glide, wait, re-path). damage_flag marks a damage event that carries no damage number.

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

// Why the server refused a motion request. Every action_result refusal is too_fast; the log keeps the detail.
namespace motion_reject
{
	enum type : uint8_t
	{
		unspecified = 0,
		blocked_entity = 1,    // a player or NPC stands on the target tile
		blocked_terrain = 2,   // the target tile cannot be entered (terrain, map edge)
		bad_origin = 3,        // the request's tile is not where the server has the player
		too_fast = 4,          // a timing gate: the server budget or the 3.82 client-clock checks
		held = 5,              // Hold Object keeps the player in place
		knockback_invalid = 6, // a DamageMove with no knockback pending, or in another direction
		invalid = 7,           // the server could not run the request (unknown action, bad direction)
	};
}

constexpr std::string_view to_string(motion_reject::type reason)
{
	switch (reason)
	{
	case motion_reject::unspecified:       return "unspecified";
	case motion_reject::blocked_entity:    return "blocked_entity";
	case motion_reject::blocked_terrain:   return "blocked_terrain";
	case motion_reject::bad_origin:        return "bad_origin";
	case motion_reject::too_fast:          return "too_fast";
	case motion_reject::held:              return "held";
	case motion_reject::knockback_invalid: return "knockback_invalid";
	case motion_reject::invalid:           return "invalid";
	}
	return "unknown";
}

// What a damage event's number means when it is not a hit's damage.
namespace damage_flag
{
	enum type : uint8_t
	{
		none = 0,         // the damage number is the damage dealt
		immune = 1,       // the target is immune: no number shown
		magic_failed = 2, // the cast failed on the target
	};
}

} // namespace hb::shared::action
