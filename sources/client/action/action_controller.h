// action_controller.h: when the local player may act again (HH-0133, P2 of the action-system overhaul).
//
// The controller owns the lock. It unlocks from its own record of what was sent and the action's duration in the
// shared table (game/action/action_timing.h), not from the render animation, so the client can never run faster than
// the timing the server budgets (the shared honest_minimum_ms in game/action/action_timing.h).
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

#include <array>
#include <cstdint>
#include <optional>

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
	bool magic_mastered = false; // magic skill mastery is 100
	bool quick_actions = false;  // the Quick Actions setting: chained steps unlock before the slide ends
};

// Requests without a confirm the client lets pile up (3.82).
constexpr uint8_t max_in_flight = 6;

// Ring slots: a quick turn is not held back at max_in_flight, so the ring keeps room past it. The gates stay on
// max_in_flight; only a send past the capacity evicts.
constexpr uint8_t in_flight_capacity = max_in_flight + 2;

// A motion request sent and not yet answered (HH-0134): what it asked for, the tile it left and the tile it predicts
// (the same tile for an action that does not step).
struct in_flight_request
{
	uint16_t seq = 0; // the request's number on the wire; every reply echoes it
	int action = -1;  // hb::shared::action::Type
	int16_t from_x = 0;
	int16_t from_y = 0;
	int16_t to_x = 0;
	int16_t to_y = 0;
	uint32_t sent_at = 0; // client ms
};

// A request unanswered this long is forgotten (HH-0243), so the count drains when a reply never comes. Well inside the
// lag watchdog's window (7 checks 2 s apart), past any reply a slow server still sends; a reply that arrives later is
// stale and moves nothing.
constexpr uint32_t in_flight_max_age_ms = 3000;

// A turn in place, a refused request or a spell target click: the next command waits this long after the last send.
// The server's failed_move_cost_ms is 95% of it.
constexpr uint32_t turn_floor_ms = 100;

class action_controller
{
public:
	// Idle, nothing in flight: a new map, a restart. The seq counter carries on, so a late reply to a request sent
	// before the reset never matches a new one.
	void reset();

	// A request was sent (Move, Run, Attack, AttackMove, DamageMove, GetItem, Magic, or stop for a turn): locks until
	// the action ends. The request itself is recorded by note_sent.
	void begin(int action, uint32_t now, const timing_status& status);

	// Every motion request, from CGame::send_motion only, before it is sent: gives it the next seq (wrapping freely)
	// and joins the in-flight ring as its newest entry. Returns the seq. A send with in_flight_capacity unanswered
	// evicts the oldest, whose reply is then stale.
	uint16_t note_sent(in_flight_request request);

	// True while a quick turn may be sent although the player is locked: the lock is for a turn or a step.
	[[nodiscard]] bool can_turn_while_locked() const;

	// A quick turn sent while locked: keeps the lock at least turn_floor_ms from now.
	void begin_turn_while_locked(uint32_t now);

	// The spell target click (no motion request): locks at least turn_floor_ms from now, keeping a longer lock.
	void begin_point_command(uint32_t now);

	// Is a request with this seq in flight? A reply whose seq is not is stale: it never moves the player.
	[[nodiscard]] bool is_in_flight(uint16_t seq) const;

	// A reply (confirm or reject) to the request with this seq: retires that entry and every older one (replies come
	// in send order on one stream, so an older unanswered request was dropped) and returns the request. Empty,
	// retiring nothing, when the seq is not in flight (stale).
	std::optional<in_flight_request> retire(uint16_t seq);

	// A confirm: retire(seq), and a matched one starts the reject retry count again. False when stale.
	bool on_confirm(uint16_t seq);

	// The server refused a request (already retired) and the player was put on its tile: the ring is cleared, the
	// slide is gone, and a running lock ends turn_floor_ms after the last send (the swing floor still holds). wait_ms
	// > 0 (the server's wait, too_fast) also locks until at least now + wait_ms, from any state but dead.
	void on_reject(uint32_t now, uint32_t wait_ms);

	// A reject wants to re-path or wait: true, counting it, while fewer than max_reject_retries (reconcile.h) ran in a
	// row since the last confirm, stop or new command; false once they are spent (the walk stops).
	bool use_retry();

	// Start the retry count again: a reject ended the walk, or the user gave a new move or attack command.
	void reset_retries() { m_retries = 0; }

	// The local player was hit (Damage or DamageMove): locked until that reaction has played. An interruptible action
	// (Magic) is cut short; any other keeps its own end if that is later. A swing's or cast's move hold still follows the
	// reaction. while_walking: the command was Move or Run,
	// so the client draws no reaction and the step plays on; the lock ends with the step instead.
	void on_damaged(int reaction, uint32_t now, const timing_status& status, bool while_walking);

	// The local player died: locked until reset().
	void on_killed();

	// Forget the requests in flight: clears the ring (a teleport is requested).
	void clear_in_flight();

	// Per frame: forgets requests older than in_flight_max_age_ms, ends a finished action and starts its hold.
	void update(uint32_t now);

	// Age in ms of the oldest request in flight, 0 when none.
	[[nodiscard]] uint32_t oldest_age_ms(uint32_t now) const;

	// The lock is the death lock (on_killed).
	[[nodiscard]] bool is_dead() const { return m_state == controller_state::locked; }

	[[nodiscard]] controller_state::type state() const { return m_state; }

	// Not acting and not dead. Walking may still wait for the hold (can_move).
	[[nodiscard]] bool is_command_available() const;

	// The post-action hold is over.
	[[nodiscard]] bool can_move(uint32_t now) const;

	[[nodiscard]] uint8_t in_flight() const { return m_in_flight; }

	[[nodiscard]] uint8_t retries() const { return m_retries; }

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
	std::array<in_flight_request, in_flight_capacity> m_ring{}; // requests in flight, oldest at m_ring_head
	uint8_t m_ring_head = 0;
	uint8_t m_in_flight = 0;   // entries in m_ring
	uint16_t m_next_seq = 0;   // the seq the next request gets
	uint8_t m_retries = 0;     // re-path or wait follow-ups since the last confirm

	// The ring position (0 = oldest) of the request with this seq, or -1.
	[[nodiscard]] int find(uint16_t seq) const;
	// Retires the oldest entry.
	void pop_oldest();
	// When the current lock ends: its own end, never before the swing floor.
	[[nodiscard]] uint32_t unlock_at() const;
	// idle, awaiting or hold, from the window and the hold.
	void settle(uint32_t now);
};

} // namespace hb::client::action
