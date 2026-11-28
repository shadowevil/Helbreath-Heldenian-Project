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

	// A direction mask (bit d-1 = direction d) plus every direction turned half way round.
	constexpr uint8_t with_reverse(uint8_t dirs)
	{
		return static_cast<uint8_t>(dirs | (dirs << 4) | (dirs >> 4));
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

bool action_state::within_budget(uint32_t now, uint32_t allowance_ms) const
{
	return debt_ms(now) <= allowance_ms;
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
	// Any other action but a turn or a pickup ends the targeting the precast opened. The honest client sends neither
	// a step nor a swing in between, but a click on its own tile picks up before it leaves targeting mode
	// (client/game.cpp process_left_click); the release's tile check still holds.
	namespace Type = hb::shared::action::Type;
	if (action != Type::Magic && action != Type::stop && action != Type::GetItem)
	{
		m_precast = {};
	}
	// Any motion but a turn cancels a teleport approval: the honest client stays idle on the tile between
	// RequestTeleportAuth and RequestTeleport (its input is blocked while the teleport runs).
	if (action != Type::stop)
	{
		m_teleport = {};
	}
}

void action_state::note_precast(int magic_type, char map_index, short x, short y)
{
	m_precast = {magic_type, map_index, x, y};
}

action_state::release_claim action_state::take_precast(int magic_type, uint32_t now, char map_index, short x, short y)
{
	const pending_precast precast = m_precast;
	m_precast = {}; // one release per precast, whatever the verdict
	if (precast.magic_type < 0)
	{
		return release_claim::none_pending;
	}
	if (precast.magic_type != magic_type)
	{
		return release_claim::wrong_spell;
	}
	if (precast.map_index != map_index || precast.x != x || precast.y != y)
	{
		return release_claim::moved;
	}
	if (!within_budget(now, burst_allowance_ms))
	{
		return release_claim::too_early;
	}
	return release_claim::taken;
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

void action_state::note_teleport_approval(uint32_t now, char map_index, short x, short y)
{
	m_teleport = {true, now + teleport_approval_window_ms, map_index, x, y};
}

bool action_state::take_teleport_approval(uint32_t now, char map_index, short x, short y)
{
	const pending_teleport approval = m_teleport;
	m_teleport = {}; // one teleport per approval
	return approval.pending && clock_ahead(approval.until, now) >= 0 && approval.map_index == map_index
		&& approval.x == x && approval.y == y;
}

bool action_state::record_violation(uint32_t now)
{
	const uint32_t drained = now - m_violation_at; // unsigned: elapsed time across a clock wrap
	m_violation_level = (m_violation_level > drained) ? m_violation_level - drained : 0;
	m_violation_level = std::min(m_violation_level + violation_weight_ms, disconnect_level_ms + violation_weight_ms);
	m_violation_at = now;
	return m_violation_level > disconnect_level_ms;
}

void action_state::expect_knockback(hb::shared::direction::direction dir, bool reversed, uint32_t now)
{
	if (dir < 1 || dir > 8)
	{
		return;
	}
	expire_knockbacks(now);
	if (m_knockback_count == max_pending_knockbacks)
	{
		remove_knockback(0);
	}

	const int base = dir - 1; // 0-based
	uint8_t dirs = 0;
	for (int turn = -2; turn <= 2; turn++)
	{
		dirs |= static_cast<uint8_t>(1u << ((base + turn + 8) % 8));
	}
	// The client decides the reversal when it plays the knockback, so under illusion movement both ways stay open
	// (the effect can end in between).
	m_knockbacks[m_knockback_count++] = { reversed ? with_reverse(dirs) : dirs, now + knockback_window_ms };
}

action_state::knockback_claim action_state::take_knockback(hb::shared::direction::direction dir, bool reversed,
	uint32_t now)
{
	expire_knockbacks(now);
	if (m_knockback_count == 0)
	{
		return knockback_claim::none_pending;
	}
	if (dir < 1 || dir > 8)
	{
		return knockback_claim::wrong_dir;
	}
	const uint8_t bit = static_cast<uint8_t>(1u << (dir - 1));
	for (std::size_t i = 0; i < m_knockback_count; i++)
	{
		const uint8_t dirs = reversed ? with_reverse(m_knockbacks[i].dirs) : m_knockbacks[i].dirs;
		if ((dirs & bit) != 0)
		{
			remove_knockback(i);
			return knockback_claim::taken;
		}
	}
	return knockback_claim::wrong_dir;
}

void action_state::expire_knockbacks(uint32_t now)
{
	// Each window is as long, so the oldest expires first.
	while (m_knockback_count > 0 && clock_ahead(m_knockbacks[0].until, now) < 0)
	{
		remove_knockback(0);
	}
}

void action_state::remove_knockback(std::size_t index)
{
	for (std::size_t i = index + 1; i < m_knockback_count; i++)
	{
		m_knockbacks[i - 1] = m_knockbacks[i];
	}
	m_knockback_count--;
}

} // namespace hb::server::action
