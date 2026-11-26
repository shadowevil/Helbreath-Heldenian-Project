// action_state.h: one player's action timeline on the server clock (HH-0132, P1a of the action-system overhaul).
//
// The server holds what the player is doing and until when, in its own time, so a request that comes too soon
// can be refused on its own instead of trusting the client's time_ms.
//
// The budget is a virtual timeline (GCRA, a token bucket written as a deadline). Each accepted action starts at
// the later of "now" and the end of the previous one, and ends `cost` ms after that. A request is accepted while
// that end is at most burst_allowance_ms ahead of now. So:
//   - a client that waits out each action never builds debt (idle time is not banked beyond now);
//   - a clump of on-time requests that TCP delivered together after a stall fits in the allowance;
//   - the sustained rate can never beat the costs, however the requests are spaced.
// Only accepted actions are charged; a refused request adds nothing, so one refusal cannot cascade.
//
// Tuning values are derived from the client unlock paths and the 20 ms server tick, not measured in play.

#pragma once

#include <cstdint>
#include "../refusal_log.h"

namespace hb::server::action
{

// How far ahead of now the budget timeline may run before a request is refused. About two walk steps, four runs,
// or one magic cast: covers a ~1 s network stall delivering queued requests at once. A speed hack gains at most
// this much before it is throttled to the real rate.
constexpr uint32_t burst_allowance_ms = 1000;

// Each action is charged this share of the shortest time an honest client takes for it. An honest client is only
// ever later than the formulas (frame rounding, latency), so the slack only covers clock skew; idle time is never
// banked, so it does not add up into extra speed.
constexpr uint32_t cost_percent = 95;

// Cap on one action's charge (the longest real one, a frozen Magic cast, is under 2 s). It bounds an honest debt to
// burst_allowance_ms + max_action_cost_ms, so a larger debt can only be a clock reading from before a wrap of the
// 32-bit server clock (over 24.8 days idle), and the timeline is treated as idle.
constexpr uint32_t max_action_cost_ms = 5000;

// Debt an interruptible action may carry and still be refunded when the player is hit: covers jitter left over from
// the previous action, far below what a speed hack queues ahead.
constexpr uint32_t interrupt_debt_tolerance_ms = 50;

// Disconnect only on gross abuse: every timing refusal adds violation_weight_ms to a level that drains 1 ms per ms
// (one refusal per second is forgiven as fast as it comes). Above disconnect_level_ms (more than ten refusals in
// a clump, or a steady rate well above one per second) the client is disconnected. An honest client has at most
// six requests in flight, so one stall refuses at most six.
constexpr uint32_t violation_weight_ms = 1000;
constexpr uint32_t disconnect_level_ms = 10000;

class action_state
{
public:
	// True while the budget timeline is at most burst_allowance_ms ahead of now. Read only.
	[[nodiscard]] bool within_budget(uint32_t now) const;

	// How far the budget timeline runs ahead of now, 0 when it is behind.
	[[nodiscard]] uint32_t debt_ms(uint32_t now) const;

	// Records an accepted action and charges cost_ms (capped at max_action_cost_ms) to the budget.
	void begin(int action, uint32_t now, uint32_t cost_ms);

	// Damage at `at` cut the current action short on the client: forgive the part of its charge after `at`.
	// Only for an action the shared table marks interruptible (Magic) that started on real time with no carried
	// debt; a booking that starts in the future (a queued, too-early request) is never forgiven.
	void interrupt(uint32_t at);

	// Records one timing refusal. True when the refusals add up to gross abuse (disconnect).
	[[nodiscard]] bool record_violation(uint32_t now);

	// This player's cap on refusal log lines.
	hb::server::refusal_log_limiter& refusal_log() { return m_refusal_log; }

	int current_action() const { return m_current_action; }
	uint32_t started_at() const { return m_started_at; }
	uint32_t ends_at() const { return m_ends_at; }

private:
	int m_current_action = -1;    // hb::shared::action::Type of the last accepted action, -1 before the first
	bool m_interruptible = false; // the current action ends early on the client when the player takes damage
	uint32_t m_started_at = 0;    // server ms the current action's request was accepted
	uint32_t m_budget_start = 0;  // where the current action starts on the budget timeline (>= m_started_at)
	uint32_t m_ends_at = 0;       // where it ends on the budget timeline: the head of the budget
	uint32_t m_violation_level = 0;
	uint32_t m_violation_at = 0;  // server ms of the last timing refusal
	hb::server::refusal_log_limiter m_refusal_log;
};

} // namespace hb::server::action
