#include "action_state.h"

#include <algorithm>
#include "game/action/action_def.h"

namespace hb::server::action
{

namespace
{
	// Signed distance from `from` to `to` on the wrapping 32-bit server clock: positive when `to` is later.
	constexpr int32_t clock_ahead(uint32_t to, uint32_t from)
	{
		return static_cast<int32_t>(to - from);
	}
}

uint32_t action_state::debt_ms(uint32_t now) const
{
	if (m_current_action < 0)
	{
		return 0;
	}
	const int32_t ahead = clock_ahead(m_ends_at, now);
	// Past the honest bound only a stale reading from before a clock wrap can be: treat the timeline as idle.
	if (ahead <= 0 || static_cast<uint32_t>(ahead) > burst_allowance_ms + max_action_cost_ms)
	{
		return 0;
	}
	return static_cast<uint32_t>(ahead);
}

bool action_state::within_budget(uint32_t now) const
{
	return debt_ms(now) <= burst_allowance_ms;
}

void action_state::begin(int action, uint32_t now, uint32_t cost_ms)
{
	// Idle time is not banked: an action never starts on the budget timeline before it was requested.
	const uint32_t budget_start = now + debt_ms(now);
	const hb::shared::action::action_def* row = hb::shared::action::find_def(action);
	m_current_action = action;
	m_interruptible = row != nullptr && row->interruptible;
	m_started_at = now;
	m_budget_start = budget_start;
	m_ends_at = budget_start + std::min(cost_ms, max_action_cost_ms);
}

void action_state::interrupt(uint32_t at)
{
	if (!m_interruptible || m_current_action < 0)
	{
		return;
	}
	// Only an action booked on real time: one that carried debt was requested early, and forgiving it would hand a
	// speed hack its queued action for free.
	if (clock_ahead(m_budget_start, m_started_at) > static_cast<int32_t>(interrupt_debt_tolerance_ms))
	{
		return;
	}
	if (clock_ahead(at, m_started_at) < 0 || clock_ahead(m_ends_at, at) <= 0)
	{
		return;
	}
	m_ends_at = at;
}

bool action_state::record_violation(uint32_t now)
{
	const uint32_t drained = now - m_violation_at; // unsigned: elapsed time across a clock wrap
	m_violation_level = (m_violation_level > drained) ? m_violation_level - drained : 0;
	m_violation_level = std::min(m_violation_level + violation_weight_ms, disconnect_level_ms + violation_weight_ms);
	m_violation_at = now;
	return m_violation_level > disconnect_level_ms;
}

} // namespace hb::server::action
