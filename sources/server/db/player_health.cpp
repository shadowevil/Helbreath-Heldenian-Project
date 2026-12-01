#include "player_health.h"

#include "log.h"

#include <optional>

namespace hb::server::db
{
	namespace player_health_detail
	{
		/// <summary>The primary codes of sqlite3.h that say the file or the disk cannot be written.</summary>
		enum storage_code : int
		{
			busy = 5,
			locked = 6,
			readonly = 8,
			ioerr = 10,
			full = 13,
			cantopen = 14,
		};

		/// <summary>One text of the first row; nullopt when there is no row, or (with ok false) when the query failed.</summary>
		static std::optional<std::string> first_text(player_db& db, std::string_view sql, std::string_view value, bool& ok)
		{
			auto statement = db.prepare(sql);
			const int step = (statement && statement->bind_text(1, value) == player_ok) ? statement->step() : player_error;
			ok = step == player_row || step == player_done;
			if (step != player_row)
			{
				return std::nullopt;
			}
			return std::string(statement->column_string(0));
		}

		/// <summary>An update with two text parameters that must change exactly one row.</summary>
		static bool update_one(player_db& db, std::string_view sql, std::string_view first, std::string_view second)
		{
			auto statement = db.prepare(sql);
			return statement && statement->bind_text(1, first) == player_ok && statement->bind_text(2, second) == player_ok
				&& statement->step() == player_done && db.changes() == 1;
		}

		/// <summary>What became of one row of the probe.</summary>
		enum class row_result
		{
			written,
			refused, // this row did not answer, another may
			not_begun, // no transaction begins: no row can answer
		};

		/// <summary>Changes the account's created_at and puts it back, in one transaction.</summary>
		static row_result rewrite_row(player_db& db, std::string_view account)
		{
			bool ok = false;
			const std::optional<std::string> value =
				first_text(db, "SELECT created_at FROM accounts WHERE account_name = ?", account, ok);
			if (!value)
			{
				return row_result::refused;
			}
			if (!db.begin())
			{
				return row_result::not_begun;
			}
			const bool rewritten = update_one(db,
					"UPDATE accounts SET created_at = ?1 || ' ' WHERE account_name = ?2 AND created_at = ?1", *value, account)
				&& update_one(db,
					"UPDATE accounts SET created_at = ?1 WHERE account_name = ?2 AND created_at = ?1 || ' '", *value, account);
			if (!rewritten || !db.commit())
			{
				db.rollback();
				return row_result::refused;
			}
			return row_result::written;
		}
	} // namespace player_health_detail

	using namespace player_health_detail;

	probe_result probe_player_database(player_db& db, std::string_view account, std::string_view other)
	{
		const row_result first = account.empty() ? row_result::refused : rewrite_row(db, account);
		if (first != row_result::refused)
		{
			return first == row_result::written ? probe_result::writable : probe_result::failed;
		}
		std::string second(other);
		if (second.empty())
		{
			bool ok = false;
			const std::optional<std::string> first_key =
				first_text(db, "SELECT account_name FROM accounts WHERE account_name <> ? ORDER BY account_name LIMIT 1", account, ok);
			if (!ok)
			{
				return probe_result::failed;
			}
			if (!first_key)
			{
				const std::optional<std::string> any =
					first_text(db, "SELECT account_name FROM accounts WHERE account_name = ?", account, ok);
				return ok && !any ? probe_result::writable : probe_result::failed;
			}
			second = *first_key;
		}
		return rewrite_row(db, second) == row_result::written ? probe_result::writable : probe_result::failed;
	}

	bool is_storage_failure(const player_failure& failure)
	{
		if (failure.kind != failure_kind::database)
		{
			return false;
		}
		switch (failure.code)
		{
		case storage_code::busy:
		case storage_code::locked:
		case storage_code::readonly:
		case storage_code::ioerr:
		case storage_code::full:
		case storage_code::cantopen:
			return true;
		default:
			return false;
		}
	}

	player_health::timed_probe player_health::run_probe(std::string_view account)
	{
		const auto begun = std::chrono::steady_clock::now();
		const probe_result result = m_probe(account);
		return {result, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begun)};
	}

	void player_health::note_failure(std::string_view account, std::string_view reason, int code, time_point now)
	{
		if (m_down)
		{
			return;
		}
		const timed_probe probe = run_probe(account);
		if (probe.result == probe_result::writable)
		{
			return;
		}
		m_down = true;
		m_confirmed = false;
		m_down_since = now;
		m_next_probe = now + probe.took + confirm_delay;
		hb::logger::error("player db: down, a write and the probe failed: {} (SQLite code {}); no data is saved until it answers", reason, code);
	}

	void player_health::note_commit(time_point now)
	{
		if (m_down)
		{
			recover(now);
		}
	}

	void player_health::tick(time_point now)
	{
		if (m_down && now >= m_next_probe)
		{
			probe_now(now);
		}
	}

	bool player_health::probe_now(time_point now)
	{
		if (!m_down)
		{
			return true;
		}
		const timed_probe probe = run_probe({});
		if (probe.result == probe_result::writable)
		{
			recover(now);
			return true;
		}
		if (!m_confirmed)
		{
			m_confirmed = true;
			hb::logger::error("player db: still down, entry is refused");
		}
		m_next_probe = now + probe.took + probe_interval;
		return false;
	}

	void player_health::recover(time_point now)
	{
		m_down = false;
		m_confirmed = false;
		hb::logger::log("player db: up again after {} s", std::chrono::duration_cast<std::chrono::seconds>(now - m_down_since).count());
	}

	void storage_failure_count::note_failure(std::string_view account, time_point now)
	{
		if (!m_counted.emplace(account).second)
		{
			return;
		}
		++m_count;
		m_last_counted = now;
		if (m_count == closing_count)
		{
			hb::logger::error("player db: saves of {} accounts in a row failed on storage, entry is closed until a save commits", m_count);
		}
	}

	void storage_failure_count::note_commit(std::string_view account)
	{
		m_count = 0;
		m_counted.erase(std::string(account));
	}

	void storage_failure_count::forget(std::string_view account)
	{
		m_counted.erase(std::string(account));
	}

	void storage_failure_count::tick(time_point now)
	{
		if (is_closed() && now - m_last_counted >= reopen_delay)
		{
			m_count = 0;
			hb::logger::log("player db: entry is open again, no further account failed for {} s", reopen_delay.count());
		}
	}

} // namespace hb::server::db
