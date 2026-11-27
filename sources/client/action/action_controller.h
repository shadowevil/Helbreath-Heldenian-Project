// action_controller.h: when the local player may act again (HH-0133, P2 of the action-system overhaul).
//
// The controller owns the lock. It unlocks from its own record of what was sent and the action's duration in the
// shared table (game/action/action_timing.h), not from the render animation, so the client can never run faster than
// the timing the server budgets (server/action/action_pipeline.cpp, honest_minimum_ms).
//
// States:
//   idle     - free to act.
//   acting   - a sent action, a turn, a spell target or a hit is playing out; no new command until it ends.
//   awaiting - free by time, but max_in_flight requests are unconfirmed: commands wait for a confirm.
//   hold     - free, except that walking waits post_action_move_hold_ms after a swing or a cast.
//   locked   - dead; only reset() frees it.
//
// The file is not called player_controller.cpp: MSVC writes every object to one folder ($(IntDir)), and the root
// player_controller.cpp (CPlayerController: destination and path finding) would collide with it.

#pragma once

#include <cstdint>

namespace hb::client::action
{

namespace controller_state
{
	enum type : uint8_t
	{
		idle,
		acting,
		awaiting,
		hold,
		locked,
	};
}

// The local player's status, which scales action durations.
struct timing_status
{
	int attack_delay = 0;
	bool frozen = false;
	bool haste = false;
	bool magic_mastered = false; // magic skill mastery is 100
	bool quick_actions = false;  // the Quick Actions setting: chained steps unlock before the slide ends
};

// Requests without a confirm the client lets pile up (3.82).
constexpr uint8_t max_in_flight = 6;

// A turn in place, a refused request or a spell target click: the next command waits this long after the last send.
// The server's failed_move_cost_ms is 95% of it.
constexpr uint32_t turn_floor_ms = 100;

class action_controller
{
public:
	// Idle, nothing in flight: a new map, a restart.
	void reset();

	// A request was sent (Move, Run, Attack, AttackMove, DamageMove, GetItem, Magic, or stop for a turn): counts it and
	// locks until the action ends.
	void begin(int action, uint32_t now, const timing_status& status);

	// A request was sent that does not lock: the turn toward a pending direction at the end of a walk.
	void note_sent();

	// True while a quick turn may be sent although the player is locked: the lock is for a turn or a step.
	[[nodiscard]] bool can_turn_while_locked() const;

	// A quick turn sent while locked: counts it and keeps the lock at least turn_floor_ms from now.
	void begin_turn_while_locked(uint32_t now);

	// The spell target click (no motion request): locks at least turn_floor_ms from now, keeping a longer lock.
	void begin_point_command(uint32_t now);

	// A confirm frees one in-flight slot.
	void on_confirm();

	// The server refused a request and snapped the player back: nothing is in flight any more, the slide is gone, and
	// a running lock ends turn_floor_ms after the last send (the swing floor still holds).
	void on_reject();

	// The local player was hit (Damage or DamageMove): locked until that reaction has played. An interruptible action
	// (Magic) is cut short; any other keeps its own end if that is later. A swing's or cast's move hold still follows the
	// reaction. while_walking: the command was Move or Run,
	// so the client draws no reaction and the step plays on; the lock ends with the step instead.
	void on_damaged(int reaction, uint32_t now, const timing_status& status, bool while_walking);

	// The local player died: locked until reset().
	void on_killed();

	// Forget the requests in flight (a teleport is requested).
	void clear_in_flight();

	// Per frame: ends a finished action and starts its hold.
	void update(uint32_t now);

	[[nodiscard]] controller_state::type state() const { return m_state; }

	// Not acting and not dead. Walking may still wait for the hold (can_move).
	[[nodiscard]] bool is_command_available() const;

	// The post-action hold is over.
	[[nodiscard]] bool can_move(uint32_t now) const;

	[[nodiscard]] uint8_t in_flight() const { return m_in_flight; }

	// Client ms the last step's slide ends (0 = none): the drawn slide of the next step chains from it (HH-0141).
	[[nodiscard]] uint32_t motion_end() const { return m_motion_end; }

private:
	controller_state::type m_state = controller_state::idle;
	int m_action = -1;         // hb::shared::action::Type of the current or last lock
	uint32_t m_sent_at = 0;    // client ms of the last send (or hit) that set the lock
	uint32_t m_ends_at = 0;    // client ms the lock ends
	uint32_t m_swing_floor = 0; // client ms before which no lock ends: the last swing's time; 0 = none
	uint32_t m_motion_end = 0; // client ms the slide of the last step ends, where a chained step's slide starts
	uint32_t m_hold_until = 0; // client ms walking may start again; 0 = no hold
	uint16_t m_hold_ms = 0;    // the hold the current lock starts when it ends (its action's post_action_hold_ms)
	uint8_t m_in_flight = 0;

	// When the current lock ends: its own end, never before the swing floor.
	[[nodiscard]] uint32_t unlock_at() const;
	// idle, awaiting or hold, from the window and the hold.
	void settle(uint32_t now);
};

} // namespace hb::client::action
