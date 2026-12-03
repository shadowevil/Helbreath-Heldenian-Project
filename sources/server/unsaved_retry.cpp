#include "unsaved_retry.h"

#include <algorithm>
#include <utility>

namespace hb::server::unsaved
{
	void retry_queue::add(std::string_view account, kind queue, time_point now)
	{
		if (holds(account, queue))
		{
			return;
		}
		remove(account);
		std::deque<std::string>& target = queue == kind::database ? m_database : m_own_data;
		time_point& due = queue == kind::database ? m_database_due : m_own_data_due;
		if (target.empty())
		{
			due = now + (queue == kind::database ? database_interval : own_data_interval);
		}
		target.emplace_back(account);
	}

	void retry_queue::remove(std::string_view account)
	{
		std::erase(m_database, account);
		std::erase(m_own_data, account);
	}

	std::optional<std::string> retry_queue::next(time_point now)
	{
		const bool database_due = !m_database.empty() && now >= m_database_due;
		if (!database_due && (m_own_data.empty() || now < m_own_data_due))
		{
			return std::nullopt;
		}
		std::deque<std::string>& queue = database_due ? m_database : m_own_data;
		std::string account = std::move(queue.front());
		queue.pop_front();
		queue.push_back(account);
		if (database_due)
		{
			m_database_due = now + database_interval;
		}
		else
		{
			m_own_data_due = now + own_data_interval;
		}
		return account;
	}

	void retry_queue::note_database_success(time_point now)
	{
		m_database_due = now + drain_interval;
	}

	void retry_queue::note_database_failure(time_point now)
	{
		m_database_due = now + database_interval;
	}

	bool retry_queue::holds(std::string_view account, kind queue) const
	{
		const std::deque<std::string>& held = queue == kind::database ? m_database : m_own_data;
		return std::find(held.begin(), held.end(), account) != held.end();
	}

} // namespace hb::server::unsaved
