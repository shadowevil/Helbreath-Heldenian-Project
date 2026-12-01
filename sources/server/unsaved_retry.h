#pragma once

#include <chrono>
#include <cstddef>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

namespace hb::server::unsaved
{
	/// <summary>Which parked session's save is tried next, and when (HH-0505).</summary>
	/// <tags>character save, failed save, retry</tags>
	/// <remarks>
	/// Two queues in rotation. Database failures: one session every 5 s, and after a success one every 50 ms until the first
	/// failure. Failures of a session's own data: one a minute, whenever no database retry is due at that moment.
	/// </remarks>
	class retry_queue
	{
	public:
		using time_point = std::chrono::steady_clock::time_point;

		static constexpr std::chrono::milliseconds database_interval{5000};
		static constexpr std::chrono::milliseconds drain_interval{50};
		static constexpr std::chrono::milliseconds own_data_interval{60000};

		enum class kind
		{
			database,
			own_data,
		};

		/// <summary>Adds the account, or moves it to the queue of this kind.</summary>
		void add(std::string_view account, kind queue, time_point now);
		void remove(std::string_view account);

		/// <summary>The account to try now; it goes to the back of its queue, so a failure needs no call of its own.</summary>
		[[nodiscard]] std::optional<std::string> next(time_point now);

		/// <summary>The retry of a database-kind session succeeded: the rest of that queue drains.</summary>
		void note_database_success(time_point now);
		/// <summary>The retry of a database-kind session failed: the queue is back at its slow pace.</summary>
		void note_database_failure(time_point now);

		[[nodiscard]] std::size_t size() const { return m_database.size() + m_own_data.size(); }
		[[nodiscard]] bool holds(std::string_view account, kind queue) const;

	private:
		std::deque<std::string> m_database;
		std::deque<std::string> m_own_data;
		time_point m_database_due{};
		time_point m_own_data_due{};
	};

} // namespace hb::server::unsaved
