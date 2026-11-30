// reconcile.h: what the client does when the server refuses one of the local player's motion requests (HH-0134, P3
// of the action-system overhaul; plan .claude/design/plans/hh-0134-protocol.md section 6).
//
// Two decisions, both pure (motion_response_handler, declared last, applies them):
//   position  - how the drawn player gets from where it is drawn to the server's tile: no change, a glide or a snap,
//               from the distance between the two.
//   follow-up - what the walk does next, from the reject reason: stop, re-path from the server tile, or wait the
//               server's wait_ms and resume. Re-path and wait keep the command and destination; a run of them is capped
//               (action_controller::use_retry).
// A stale reject (its seq no longer in flight) never gets here. action_timing, which reads the player and the settings,
// gives the action controller its timing status.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

class CGame;
class CPlayer;

namespace hb::client::action
{

struct timing_status;

// A correction up to this many tiles (Chebyshev, from the drawn position to the server tile) glides; a longer one
// snaps. 1.5 covers a drawn position partway into a second predicted step.
constexpr float glide_max_tiles = 1.5f;

// How long a glide takes (SDL's move_correction_glide_seconds, 0.2).
constexpr uint32_t glide_ms = 200;

// Consecutive re-path or wait follow-ups before the walk stops; a confirm, a stop or a new move or attack command
// starts the count again.
constexpr uint8_t max_reject_retries = 3;

// The longest wait a too_fast reject locks the player for, whatever wait_ms the server sends (the server caps its own
// at max_action_cost_ms); the shortest is turn_floor_ms.
constexpr uint32_t max_wait_ms = 2000;

namespace correction
{
	enum type : uint8_t
	{
		none,  // the predicted tile equals the server tile: the running slide already ends there
		glide, // the drawn offset slides to the server tile over glide_ms
		snap,  // too far to glide: drawn on the server tile at once
	};
}

namespace follow_up
{
	enum type : uint8_t
	{
		stop,   // the walk ends on the server tile
		repath, // keep the destination; the next step is planned from the server tile
		wait,   // keep the destination; walk on once the server's wait is over
	};
}

struct reject_plan
{
	follow_up::type then = follow_up::stop;
	bool bump = false;    // 3.82's MoveReject: the bump frame and sound, and the blocked-move memory the path finder steers by
	uint32_t wait_ms = 0; // the lock from now before the next command, turn_floor_ms..max_wait_ms; 0 = the controller's own floor
};

/// <summary>The correction for a drawn position offset_x, offset_y pixels from the server tile's centre,
/// the predicted tile being on_server_tile or not.</summary>
/// <tags>reject, position correction, glide, snap</tags>
[[nodiscard]] correction::type correction_for(bool on_server_tile, float offset_x, float offset_y);

/// <summary>The same distance in tiles (Chebyshev), for the journal.</summary>
[[nodiscard]] float correction_tiles(float offset_x, float offset_y);

/// <summary>The follow-up for a reject reason (hb::shared::action::motion_reject) and the server's
/// wait_ms, before the retry cap: the caller turns a re-path or wait into a stop once the retries
/// are spent.</summary>
/// <tags>reject, re-path, retry, too fast</tags>
[[nodiscard]] reject_plan plan_reject(uint8_t reason, uint16_t wait_ms);

[[nodiscard]] std::string_view to_string(correction::type mode);
[[nodiscard]] std::string_view to_string(follow_up::type then);

/// <summary>Returns the local player's status as the action controller times it: attack delay, frozen, magic mastered and quick actions.</summary>
/// <tags>timing, attack delay, frozen, quick actions</tags>
[[nodiscard]] timing_status action_timing(const CPlayer& player);

/// <summary>Handles the server's reply to a motion request: a confirm retires it, a reject puts the player back on the server's tile, and a move confirm applies the new map-data window and the player's hp and stamina.</summary>
/// <tags>motion, reject, reconcile, move confirm, prediction, stale reply</tags>
/// <remarks>Every motion reply opens with its request's seq (PacketResponseMotionConfirm is that common prefix); a reply shorter than its struct is ignored. A stale reject is retired without moving the player (HH-0243).</remarks>
void motion_response_handler(CGame* game, char* packet_data, std::size_t msg_size);

} // namespace hb::client::action
