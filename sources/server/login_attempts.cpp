#include "login_attempts.h"
#include "log.h"
#include "server_log_channels.h"

#include <algorithm>

namespace hb::server::login_attempts
{

address_allowance::address_allowance(std::string_view name, limit values, std::size_t capacity)
	: m_name(name), m_limit(values), m_capacity(std::max<std::size_t>(capacity, 1))
{
	m_limit.burst = std::max(m_limit.burst, 1);
}

bool address_allowance::permits(std::string_view address, time_point now) const
{
	if (address.empty()) return false;

	const auto entry = m_full_at.find(std::string(address));
	if (entry == m_full_at.end()) return true;

	return entry->second <= now + (m_limit.burst - 1) * m_limit.refill;
}

void address_allowance::spend(std::string_view address, time_point now)
{
	if (address.empty()) return;

	const std::string key(address);
	const time_point latest = now + m_limit.burst * m_limit.refill;
	const auto entry = m_full_at.find(key);
	if (entry != m_full_at.end())
	{
		entry->second = std::min(std::max(entry->second, now) + m_limit.refill, latest);
		return;
	}

	if (m_full_at.size() >= m_capacity) make_room(now);
	m_full_at.emplace(key, std::min(now + m_limit.refill, latest));
}

void address_allowance::make_room(time_point now)
{
	std::erase_if(m_full_at, [now](const auto& entry) { return entry.second <= now; });
	if (m_full_at.size() < m_capacity) return;

	const hb::server::refusal_log_limiter::verdict logged = m_full_log.note(now);
	if (logged.suppressed > 0)
	{
		hb::logger::warn<hb::log_channel::security>("Login limiter full ({}): {} further address(es) forgotten, not logged", m_name, logged.suppressed);
	}
	if (logged.log)
	{
		hb::logger::warn<hb::log_channel::security>("Login limiter full ({}, {} addresses): the one nearest to its full allowance is forgotten", m_name, m_capacity);
	}

	m_full_at.erase(std::min_element(m_full_at.begin(), m_full_at.end(),
		[](const auto& left, const auto& right) { return left.second < right.second; }));
}

} // namespace hb::server::login_attempts
