// action_state.h: one player's action timeline on the server clock (HH-0132, P1a of the action-system overhaul).
//
// The server holds what the player is doing and until when, in its own time, so a request that comes too soon
// can be refused on its own instead of trusting the client's time_ms.
//
// The budget is a virtual timeline (GCRA, a token bucket written as a deadline). Each accepted action starts at
// the later of "now" and the end of the previous one, and ends `cost` ms after that. A request is accepted while
// that end is at most burst_allowance_ms (attack_burst_allowance_ms for a swing) ahead of now. So:
//   - a client that waits out each action never builds debt (idle time is not banked beyond now);
//   - a clump of on-time requests that TCP delivered together after a stall fits in the allowance;
//   - the sustained rate can never beat the costs, however the requests are spaced.
// Only accepted actions and steps the server could not make are charged; a refused request adds nothing, so one
// refusal cannot cascade.
//
// Tuning values are derived from the client action controller and the 20 ms server tick, not measured in play.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include "direction_helpers.h"
#include "../refusal_log.h"

namespace hb::server::action
{

// How far ahead of now the budget timeline may run before a request is refused. About two walk steps, four runs,
// or one magic cast: covers a ~1 s network stall delivering queued requests at once. A speed hack gains at most
// this much before it is throttled to the real rate.
constexpr uint32_t burst_allowance_ms = 1000;

// The allowance for Attack and AttackMove (user, 2026-11-27: at most 2 swings at once from idle, walking unchanged).
// Under twice the cheapest swing charge (496 ms floor * cost_percent = 471 ms, twice 942), so a third clumped swing is
// always refused; a swing charged 900 ms or less still gets one clumped follow-up for a lag spike.
constexpr uint32_t attack_burst_allowance_ms = 900;
static_assert(attack_burst_allowance_ms <= burst_allowance_ms, "the attack allowance must not widen the budget bound");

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

// Charge for a move the server could not make (blocked tile, bad direction): each one costs a reject and a NullAction
// broadcast. It is the client's own retry floor (after a reject it unlocks again turn_floor_ms = 100 ms after the
// last send, client/action/action_controller.h), at the cost_percent share every action gets, so an honest client
// retrying into a wall never builds debt; a client bumping faster than that is held to about ten a second.
constexpr uint32_t failed_move_cost_ms = 100 * cost_percent / 100;

// A knockback the server sent (Notify::DamageMove) can be claimed by one DamageMove request for this long. The
// client sends it when its command queue frees up (up to six commands in flight, a frozen cast under 2 s) and a
// paralysed client never sends it, so an unclaimed one has to expire.
constexpr uint32_t knockback_window_ms = 5000;

// Knockbacks that may wait at once: a second hit can land while the first DamageMove is in flight. A further one
// replaces the oldest.
constexpr std::size_t max_pending_knockbacks = 3;

// How long a RequestTeleportAuth approval waits for its RequestTeleport. The honest client sends it 150 ms after the
// approval arrives (its fade-out, client/teleport_manager.h) and drops an approval that takes over 2 s from its own
// auth request; the rest is room for jitter (derived, not measured).
constexpr uint32_t teleport_approval_window_ms = 4000;

// m_magic_effect_status[Confuse] value of illusion movement: the client reverses the player's steps.
constexpr int illusion_movement = 4;

class action_state
{
public:
	/// <summary>True while the budget timeline is at most allowance_ms (burst_allowance_ms, attack_burst_allowance_ms for a swing, or the spell release's own) ahead of now.</summary>
	/// <tags>action budget, speed hack</tags>
	[[nodiscard]] bool within_budget(uint32_t now, uint32_t allowance_ms) const;

	/// <summary>How far the budget timeline runs ahead of now, 0 when it is behind.</summary>
	[[nodiscard]] uint32_t debt_ms(uint32_t now) const;

	/// <summary>Records an accepted action and charges cost_ms (capped at max_action_cost_ms) to the budget.</summary>
	/// <tags>action budget</tags>
	/// <remarks>Any other action but a turn or a pickup ends the targeting the precast opened. The honest client sends neither a step nor a swing in between, but a click on its own tile picks up before it leaves targeting mode (client/game.cpp process_left_click); the release's tile check still holds. Any motion but a turn also cancels a teleport approval: the honest client stays idle on the tile between RequestTeleportAuth and RequestTeleport, because its input is blocked while the teleport runs.</remarks>
	void begin(int action, uint32_t now, uint32_t cost_ms);

	/// <summary>Forgives the part of the current action's charge after time `at`, because damage cut the action short on the client.</summary>
	/// <tags>action budget, magic</tags>
	/// <remarks>Only for an action the shared table marks interruptible (Magic) that started on real time with no carried debt; a booking that starts in the future (a queued, too-early request) is never forgiven.</remarks>
	void interrupt(uint32_t at);

	/// <summary>Records one timing refusal.</summary>
	/// <tags>action budget, speed hack</tags>
	/// <returns>True when the refusals add up to gross abuse (disconnect).</returns>
	[[nodiscard]] bool record_violation(uint32_t now);

	/// <summary>Records a knockback the server sent toward dir, so one more DamageMove request may follow within knockback_window_ms.</summary>
	/// <tags>knockback, illusion</tags>
	/// <remarks>The client steps toward dir or up to two turns either side of it (its path search), or the opposite way when it is under illusion movement. The client decides the reversal when it plays the knockback, so when reversed both ways stay open, as the effect can end in between.</remarks>
	void expect_knockback(hb::shared::direction::direction dir, bool reversed, uint32_t now);

	enum class knockback_claim : uint8_t
	{
		taken,
		none_pending,  // no knockback pending, or all of them expired
		wrong_dir,     // pending, but dir is not a step the client could take for any of them
	};

	/// <summary>Uses up the oldest pending knockback a DamageMove request toward dir fits.</summary>
	/// <tags>knockback</tags>
	/// <remarks>Under illusion movement now (reversed) each knockback's steps also count the opposite way.</remarks>
	[[nodiscard]] knockback_claim take_knockback(hb::shared::direction::direction dir, bool reversed, uint32_t now);

	/// <summary>Records an accepted Magic motion (the precast) of spell magic_type on map_index at (x, y), so one spell release may follow it (HH-0270 H2).</summary>
	/// <tags>magic, precast</tags>
	/// <remarks>A later precast replaces it.</remarks>
	void note_precast(int magic_type, char map_index, short x, short y);

	enum class release_claim : uint8_t
	{
		taken,
		none_pending, // no precast, or a step, swing, release or later precast has used it up since
		wrong_spell,  // the release names another spell than the precast showed
		moved,        // the player is no longer on the precast's map and tile (a teleport)
		too_early,    // the shared action budget runs more than the release's allowance ahead of now
	};

	/// <summary>Uses up the pending precast for a release of magic_type made on map_index at (x, y).</summary>
	/// <tags>magic, precast, speed hack</tags>
	/// <remarks>The release is bounded by the shared action budget with its own, smaller allowance_ms (timing.spell_release_allowance_ms, HH-0469, d-100), not the motions' burst_allowance_ms: that one let a release come about 340 ms into a 1408 ms cast and shrank the window for damage to interrupt it by a second. The honest client sends the release only once its cast lock (the whole frame time, from the precast's send) has ended, so the gap the server sees is the frame time plus the difference of the two packets' delays; the charge is cost_percent of the frames, so the release passes with up to allowance_ms plus that 5% of jitter. A precast that carried debt (queued behind another action by a stall) carries it into the release's check too. The client's targeting mode has no time limit, so neither has the precast.</remarks>
	[[nodiscard]] release_claim take_precast(int magic_type, uint32_t now, char map_index, short x, short y,
		uint32_t allowance_ms);

	/// <summary>Records that RequestTeleportAuth approved a tile teleport for the player on map_index at (x, y) (HH-0274).</summary>
	/// <tags>teleport, approval</tags>
	/// <remarks>One RequestTeleport may use it within teleport_approval_window_ms; any accepted motion but a turn (begin) cancels it.</remarks>
	void note_teleport_approval(uint32_t now, char map_index, short x, short y);

	enum class teleport_claim : uint8_t
	{
		approved,
		stale, // an approval was waiting but ran out, or the player was moved elsewhere since: the client still waits for an answer
		none,  // no approval was waiting: not an honest client
	};

	/// <summary>Uses up the pending approval for a RequestTeleport made on map_index at (x, y).</summary>
	/// <tags>teleport, approval</tags>
	/// <returns>approved when it is valid; stale when one was waiting but late or the player is elsewhere; none when there was none.</returns>
	/// <remarks>The honest client sends RequestTeleport only after TeleportApproved, once its fade-out ends (client/teleport_manager.cpp), and cannot move while it waits. One approval owes one answer: it is cleared whichever way it is taken.</remarks>
	[[nodiscard]] teleport_claim take_teleport_approval(uint32_t now, char map_index, short x, short y);

	/// <summary>This player's cap on refusal log lines.</summary>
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
	struct pending_knockback
	{
		uint8_t dirs;   // bit d-1 set: a DamageMove toward direction d claims it
		uint32_t until; // server ms it expires
	};
	std::array<pending_knockback, max_pending_knockbacks> m_knockbacks{}; // oldest first
	std::size_t m_knockback_count = 0;
	struct pending_precast
	{
		int magic_type = -1; // -1: none pending
		char map_index = -1;
		short x = 0, y = 0;
	};
	pending_precast m_precast;
	struct pending_teleport
	{
		bool pending = false;
		uint32_t until = 0; // server ms it expires
		char map_index = -1;
		short x = 0, y = 0;
	};
	pending_teleport m_teleport;
	hb::server::refusal_log_limiter m_refusal_log;

	/// <summary>Drops the pending knockbacks whose window has passed.</summary>
	void expire_knockbacks(uint32_t now);
	/// <summary>Removes the pending knockback at index, keeping the rest oldest first.</summary>
	void remove_knockback(std::size_t index);
};

} // namespace hb::server::action
