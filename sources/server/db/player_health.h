#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "player_database.h"

namespace hb::server::db
{
	/// <summary>What one probe of the player database came to.</summary>
	enum class probe_result
	{
		writable,
		failed,
	};

	/// <summary>Rewrites one row of accounts with its own value and reports whether that was committed (HH-0505).</summary>
	/// <tags>player db, probe</tags>
	/// <remarks>
	/// The row of `account`, and when that does not answer, the row of `other`, or the first of the table when `other` is empty. A lock is the same for every row: it fails at once.
	/// SQLite writes nothing for a row that does not change, so the value is changed and put back inside one transaction; the
	/// put-back is refused unless it restores exactly that text. An empty table counts as writable.
	/// </remarks>
	[[nodiscard]] probe_result probe_player_database(player_db& db, std::string_view account, std::string_view other);

	/// <summary>Whether the failure says the file or disk cannot be written: FULL, IOERR, READONLY, BUSY, LOCKED or CANTOPEN. CORRUPT is not one: it can be a single page.</summary>
	[[nodiscard]] bool is_storage_failure(const player_failure& failure);

	/// <summary>Whether the player database can be written: down after a failed write whose probe fails too, up again with any committed write or probe.</summary>
	/// <tags>player db, down, probe, failed save</tags>
	class player_health
	{
	public:
		using time_point = std::chrono::steady_clock::time_point;
		using probe_function = std::function<probe_result(std::string_view account)>;

		static constexpr std::chrono::milliseconds confirm_delay{1000};
		static constexpr std::chrono::milliseconds probe_interval{5000};

		explicit player_health(probe_function probe) : m_probe(std::move(probe)) {}

		/// <summary>A write of the database kind failed: probes, unless the database is down already.</summary>
		void note_failure(std::string_view account, std::string_view reason, int code, time_point now);
		/// <summary>A write was committed, so the database is not down.</summary>
		void note_commit(time_point now);
		/// <summary>While down: the second probe after 1 s, then one every 5 s.</summary>
		void tick(time_point now);
		/// <summary>A probe now, whatever is due; true when the database is not down after it.</summary>
		bool probe_now(time_point now);

		/// <summary>Saves are skipped and sessions parked from the first failed probe.</summary>
		[[nodiscard]] bool is_down() const { return m_down; }
		/// <summary>Entry is refused only from the second failed probe.</summary>
		[[nodiscard]] bool refuses_entry() const { return m_confirmed; }

	private:
		/// <summary>A probe that waits for a lock takes as long as the busy timeout, so the next one is due that much later.</summary>
		struct timed_probe
		{
			probe_result result;
			std::chrono::milliseconds took;
		};

		[[nodiscard]] timed_probe run_probe(std::string_view account);
		void recover(time_point now);

		probe_function m_probe;
		bool m_down = false;
		bool m_confirmed = false;
		time_point m_down_since{};
		time_point m_next_probe{};
	};

	/// <summary>Closes entry when storage failures of consecutive saves come from five different accounts, for a nearly full disk that lets the probe pass (HH-0505).</summary>
	/// <tags>failed save, entry, disk full</tags>
	/// <remarks>An account counts once until a save of it commits or its block is accepted. Any commit opens entry and zeroes the count; so do 60 s without a newly counted account. Neither forgets who was counted, so the same bad accounts cannot close it again.</remarks>
	class storage_failure_count
	{
	public:
		using time_point = std::chrono::steady_clock::time_point;

		static constexpr std::size_t closing_count = 5;
		static constexpr std::chrono::seconds reopen_delay{60};

		void note_failure(std::string_view account, time_point now);
		/// <summary>A save of this account was committed.</summary>
		void note_commit(std::string_view account);
		/// <summary>The account's block was accepted: it may be counted again.</summary>
		void forget(std::string_view account);
		void tick(time_point now);
		[[nodiscard]] bool is_closed() const { return m_count >= closing_count; }

	private:
		std::unordered_set<std::string> m_counted;
		std::size_t m_count = 0;
		time_point m_last_counted{};
	};

} // namespace hb::server::db
