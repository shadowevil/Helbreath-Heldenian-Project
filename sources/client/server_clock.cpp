#include "server_clock.h"
#include "common_types.h"

#include <algorithm>

namespace hb::client
{

namespace
{
	using steady = std::chrono::steady_clock;
	using ms = std::chrono::milliseconds;
}

int64_t server_clock::estimate_at(steady::time_point when) const
{
	return m_base_server_ms + std::chrono::duration_cast<ms>(when - m_base_steady).count();
}

void server_clock::on_sample(uint64_t server_unix_ms, uint32_t sent_ms, uint32_t recv_ms)
{
	const uint32_t rtt = recv_ms - sent_ms;   // unsigned, so a wrap of the 32-bit GameClock still gives the gap

	// A slow round trip says little about where inside it the server stamped the time: drop it
	uint32_t limit = max_rtt_floor_ms;
	if (m_history_count > 0)
	{
		uint32_t best_rtt = m_history[0].rtt_ms;
		for (size_t i = 1; i < m_history_count; ++i)
		{
			best_rtt = std::min(best_rtt, m_history[i].rtt_ms);
		}
		limit = std::max(best_rtt * 2, max_rtt_floor_ms);
	}
	if (rtt > limit) return;
	++m_replies;   // only accepted samples count toward the fast cadence

	// The receive stamp is a GameClock value taken a moment ago; place it on the steady clock
	const auto now = steady::now();
	const uint32_t age_ms = GameClock::get_time_ms() - recv_ms;

	sample s;
	s.server_ms = static_cast<int64_t>(server_unix_ms) + rtt / 2;
	s.recv_steady = now - ms(age_ms);
	s.rtt_ms = rtt;
	m_history[m_history_next] = s;
	m_history_next = (m_history_next + 1) % history_size;
	m_history_count = std::min(m_history_count + 1, history_size);

	// The best of the recent samples is the one with the shortest round trip (the newest among equals)
	const sample* best = &m_history[0];
	for (size_t i = 1; i < m_history_count; ++i)
	{
		const sample& candidate = m_history[i];
		if (candidate.rtt_ms < best->rtt_ms
			|| (candidate.rtt_ms == best->rtt_ms && candidate.recv_steady > best->recv_steady)) best = &candidate;
	}
	const int64_t target = best->server_ms + std::chrono::duration_cast<ms>(now - best->recv_steady).count();

	if (!m_synced)
	{
		m_synced = true;
		m_base_server_ms = target;
		m_base_steady = now;
		return;
	}

	const int64_t current = estimate_at(now);
	const int64_t correction = target - current;
	if (correction > jump_threshold_ms || correction < -jump_threshold_ms)
	{
		m_base_server_ms = target;
	}
	else
	{
		// 10% of the way, but at least 1 ms, so a small correction is never truncated away
		int64_t step = correction * blend_percent / 100;
		if (step == 0 && correction != 0) step = correction > 0 ? 1 : -1;
		m_base_server_ms = current + step;
	}
	m_base_steady = now;
}

bool server_clock::has_sync() const
{
	return m_synced;
}

uint64_t server_clock::now_server_unix_ms() const
{
	if (!m_synced) return 0;
	return static_cast<uint64_t>(std::max<int64_t>(0, estimate_at(steady::now())));
}

bool server_clock::request_due(uint32_t now_ms) const
{
	if (!m_requested_once) return true;
	// Stay at the fast cadence until synced, and for the first few accepted samples after that
	const uint32_t interval = (!m_synced || m_replies < fast_replies) ? fast_interval_ms : slow_interval_ms;
	return now_ms - m_last_request_ms >= interval;
}

void server_clock::note_request(uint32_t now_ms)
{
	m_requested_once = true;
	m_last_request_ms = now_ms;
}

void server_clock::reset()
{
	*this = server_clock{};
}

}
