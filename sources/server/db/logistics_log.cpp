#include "logistics_log.h"

#include "log.h"

#include <schemata/driver/driver.h>

#include <chrono>
#include <cstdint>
#include <ctime>
#include <exception>
#include <format>
#include <mutex>
#include <utility>
#include <vector>

namespace hb::server::db
{
	namespace logistics_log
	{
		using steady = std::chrono::steady_clock;

		// the queue stops taking rows past this; the overflow is counted and reported at the next write
		constexpr std::size_t max_queued_rows = 100000;
		constexpr auto write_interval = std::chrono::seconds(1);
		constexpr auto purge_interval = std::chrono::hours(1);
		// while a purge batch came back full, the next one runs this soon
		constexpr auto purge_backlog_interval = std::chrono::seconds(5);
		constexpr int purge_batch_rows = 5000;
		constexpr std::int64_t seconds_per_day = 86400;

		struct chat_row
		{
			std::int64_t sent_at = 0;
			chat_kind kind = chat_kind::local;
			std::string from;
			std::string to;
			std::string map;
			std::string message;
		};

		struct audit_row
		{
			std::int64_t logged_at = 0;
			audit_channel channel = audit_channel::security;
			int level = 0;
			std::string message;
		};

		/// <summary>The rows waiting to be written: filled from any thread under the mutex, swapped out by the main thread.</summary>
		struct row_queue
		{
			std::mutex mutex;
			std::vector<chat_row> chat;
			std::vector<audit_row> audit;
			std::size_t dropped_chat = 0;
			// on from set_logistics_connection() to close_logistics(); off, nothing is queued
			bool accepting = false;
		};

		row_queue& queue()
		{
			static row_queue state;
			return state;
		}

		/// <summary>The connection, file and write and purge schedule; main thread only.</summary>
		struct writer_state
		{
			schemata::driver::Connection* connection = nullptr;
			std::string file;
			int retention_days = 7;
			steady::time_point next_write{};
			steady::time_point next_purge{};
		};

		writer_state& writer()
		{
			static writer_state state;
			return state;
		}

		std::int64_t unix_now()
		{
			return std::chrono::duration_cast<std::chrono::seconds>(
				std::chrono::system_clock::now().time_since_epoch()).count();
		}

		/// <summary>Returns true when the queue has reached its cap; call it under the queue's mutex.</summary>
		bool is_full(const row_queue& q)
		{
			return q.chat.size() + q.audit.size() >= max_queued_rows;
		}

		/// <summary>Makes stored text safe for the console: control bytes (below 0x20 and 0x7F) become '?'.</summary>
		std::string printable(std::string text)
		{
			for (char& c : text)
			{
				const auto byte = static_cast<unsigned char>(c);
				if (byte < 0x20 || byte == 0x7F)
				{
					c = '?';
				}
			}
			return text;
		}

		void bind_text_or_null(schemata::driver::Statement& statement, int index, const std::string& value)
		{
			if (value.empty())
			{
				statement.bind_null(index);
			}
			else
			{
				statement.bind(index, std::string_view(value));
			}
		}

		/// <summary>Swaps the queued rows out and writes them in one transaction; on a failed write the audit lines go to server.log and the chat lines are lost.</summary>
		void write_queue()
		{
			std::vector<chat_row> chat;
			std::vector<audit_row> audit;
			std::size_t dropped = 0;
			{
				row_queue& q = queue();
				std::lock_guard lock(q.mutex);
				chat.swap(q.chat);
				audit.swap(q.audit);
				dropped = std::exchange(q.dropped_chat, 0);
			}
			// logged after the lock is released: this line goes through the logger
			if (dropped != 0)
			{
				hb::logger::warn("logistics: {} chat line(s) dropped, the write queue was full", dropped);
			}
			if (chat.empty() && audit.empty())
			{
				return;
			}

			schemata::driver::Connection& connection = *writer().connection;
			try
			{
				connection.begin();
				if (!chat.empty())
				{
					const auto statement = connection.prepare(std::format(
						"INSERT INTO {} (sent_at, channel, from_character, to_character, map, message) VALUES (?, ?, ?, ?, ?, ?)",
						chat_messages_table));
					for (const chat_row& row : chat)
					{
						statement->reset();
						statement->bind(0, row.sent_at);
						statement->bind(1, chat_key(row.kind));
						statement->bind(2, std::string_view(row.from));
						bind_text_or_null(*statement, 3, row.to);
						bind_text_or_null(*statement, 4, row.map);
						statement->bind(5, std::string_view(row.message));
						static_cast<void>(statement->step());
					}
				}
				if (!audit.empty())
				{
					const auto statement = connection.prepare(std::format(
						"INSERT INTO {} (logged_at, channel, level, message) VALUES (?, ?, ?, ?)", audit_events_table));
					for (const audit_row& row : audit)
					{
						statement->reset();
						statement->bind(0, row.logged_at);
						statement->bind(1, audit_key(row.channel));
						statement->bind(2, std::string_view(hb::logger::level_name(row.level)));
						statement->bind(3, std::string_view(row.message));
						static_cast<void>(statement->step());
					}
				}
				connection.commit();
			}
			catch (const std::exception& failure)
			{
				try
				{
					if (connection.in_transaction())
					{
						connection.rollback();
					}
				}
				catch (const std::exception&)
				{
				}
				hb::logger::error("logistics: {} chat and {} audit row(s) not written to {}: {}; the chat lines are lost, the "
					"audit lines follow in server.log", chat.size(), audit.size(), writer().file, failure.what());
				// the main channel is not an audit channel, so these lines cannot come back to this queue
				for (const audit_row& row : audit)
				{
					hb::logger::warn("[audit:{}] [{}] (logged at unix {}) {}", audit_key(row.channel),
						hb::logger::level_name(row.level), row.logged_at, row.message);
				}
			}
		}

		/// <summary>Deletes one bounded batch of old rows and returns how many it deleted.</summary>
		/// <tags>retention, history, batch</tags>
		std::int64_t purge_batch(std::string_view table, std::string_view time_column, std::int64_t cutoff)
		{
			schemata::driver::Connection& connection = *writer().connection;
			const auto statement = connection.prepare(std::format(
				"DELETE FROM {0} WHERE id IN (SELECT id FROM {0} WHERE {1} < ? LIMIT {2})",
				table, time_column, purge_batch_rows));
			statement->bind(0, cutoff);
			static_cast<void>(statement->step());
			return connection.affected_rows();
		}

		void purge(steady::time_point now)
		{
			const std::int64_t cutoff = unix_now() - writer().retention_days * seconds_per_day;
			try
			{
				const std::int64_t chat = purge_batch(chat_messages_table, "sent_at", cutoff);
				const std::int64_t audit = purge_batch(audit_events_table, "logged_at", cutoff);
				const bool backlog = chat == purge_batch_rows || audit == purge_batch_rows;
				const std::chrono::seconds wait = backlog ? purge_backlog_interval : purge_interval;
				writer().next_purge = now + wait;
				if (chat != 0 || audit != 0)
				{
					hb::logger::log("logistics: purged {} chat and {} audit row(s) older than {} day(s) from {}{}", chat, audit,
						writer().retention_days, writer().file, backlog ? "; more to purge" : "");
				}
			}
			catch (const std::exception& failure)
			{
				writer().next_purge = now + purge_interval;
				hb::logger::error("logistics: purge of {} failed: {}", writer().file, failure.what());
			}
		}
	} // namespace logistics_log

	std::string_view chat_key(chat_kind kind)
	{
		switch (kind)
		{
		case chat_kind::local: return "local";
		case chat_kind::shout: return "shout";
		case chat_kind::faction: return "faction";
		case chat_kind::party: return "party";
		case chat_kind::gm_broadcast: return "gm_broadcast";
		case chat_kind::whisper: return "whisper";
		case chat_kind::server_broadcast: return "server_broadcast";
		}
		return "local";
	}

	std::string_view audit_key(audit_channel channel)
	{
		switch (channel)
		{
		case audit_channel::player_trade: return "player_trade";
		case audit_channel::shop: return "shop";
		case audit_channel::bank: return "bank";
		case audit_channel::monster_drops: return "monster_drops";
		case audit_channel::crafting: return "crafting";
		case audit_channel::upgrades: return "upgrades";
		case audit_channel::commands: return "commands";
		case audit_channel::security: return "security";
		}
		return "security";
	}

	std::array<std::string_view, chat_kind_count> chat_keys()
	{
		std::array<std::string_view, chat_kind_count> keys{};
		for (std::size_t i = 0; i < chat_kind_count; ++i)
		{
			keys[i] = chat_key(static_cast<chat_kind>(i));
		}
		return keys;
	}

	std::array<std::string_view, audit_channel_count> audit_keys()
	{
		std::array<std::string_view, audit_channel_count> keys{};
		for (std::size_t i = 0; i < audit_channel_count; ++i)
		{
			keys[i] = audit_key(static_cast<audit_channel>(i));
		}
		return keys;
	}

	void record_chat(chat_kind kind, std::string_view from, std::string_view to, std::string_view map,
		std::string_view message)
	{
		logistics_log::chat_row row{logistics_log::unix_now(), kind, std::string(from), std::string(to), std::string(map), std::string(message)};
		logistics_log::row_queue& q = logistics_log::queue();
		std::lock_guard lock(q.mutex);
		if (!q.accepting)
		{
			return;
		}
		if (logistics_log::is_full(q))
		{
			++q.dropped_chat;
			return;
		}
		q.chat.push_back(std::move(row));
	}

	bool record_audit(audit_channel channel, int level, std::string_view message)
	{
		// an unknown level would fail the table's level CHECK and roll back the whole batch
		if (level < hb::logger::level::error || level > hb::logger::level::debug)
		{
			level = hb::logger::level::log;
		}
		logistics_log::audit_row row{logistics_log::unix_now(), channel, level, std::string(message)};
		logistics_log::row_queue& q = logistics_log::queue();
		std::lock_guard lock(q.mutex);
		if (!q.accepting)
		{
			return false;
		}
		if (logistics_log::is_full(q))
		{
			// audit lines outrank chat: the newest queued chat line makes room
			if (q.chat.empty())
			{
				return false;
			}
			q.chat.pop_back();
			++q.dropped_chat;
		}
		q.audit.push_back(std::move(row));
		return true;
	}

	void set_logistics_connection(schemata::driver::Connection* connection, std::string path)
	{
		logistics_log::writer().connection = connection;
		logistics_log::writer().file = std::move(path);
		// the first maintain_logistics() writes and purges at once
		logistics_log::writer().next_write = {};
		logistics_log::writer().next_purge = {};
		logistics_log::row_queue& q = logistics_log::queue();
		std::lock_guard lock(q.mutex);
		q.accepting = connection != nullptr;
	}

	void set_logistics_retention_days(int days)
	{
		logistics_log::writer().retention_days = days;
	}

	void maintain_logistics()
	{
		if (logistics_log::writer().connection == nullptr)
		{
			return;
		}
		const logistics_log::steady::time_point now = logistics_log::steady::now();
		if (now >= logistics_log::writer().next_write)
		{
			logistics_log::write_queue();
			logistics_log::writer().next_write = now + logistics_log::write_interval;
		}
		if (now >= logistics_log::writer().next_purge)
		{
			logistics_log::purge(now);
		}
	}

	std::optional<std::vector<std::string>> recent_chat_lines(int count)
	{
		std::vector<std::string> lines;
		if (logistics_log::writer().connection == nullptr)
		{
			hb::logger::error("logistics: chat log requested while no logistics connection is set");
			return std::nullopt;
		}
		logistics_log::write_queue();
		try
		{
			const auto statement = logistics_log::writer().connection->prepare(std::format(
				"SELECT sent_at, channel, from_character, to_character, map, message FROM "
				"(SELECT * FROM {} ORDER BY id DESC LIMIT ?) ORDER BY id",
				chat_messages_table));
			statement->bind(0, static_cast<std::int64_t>(count));
			while (statement->step())
			{
				const std::time_t at = static_cast<std::time_t>(statement->get_int64(0));
				std::tm local{};
#ifdef _WIN32
				localtime_s(&local, &at);
#else
				localtime_r(&at, &local);
#endif
				std::string line = std::format("{:02d}:{:02d}:{:02d} [{}] {}", local.tm_hour, local.tm_min, local.tm_sec,
					statement->get_string(1), statement->get_string(2));
				if (!statement->is_null(3))
				{
					line += "->" + statement->get_string(3);
				}
				if (!statement->is_null(4))
				{
					line += " (" + statement->get_string(4) + ")";
				}
				lines.push_back(logistics_log::printable(line + ": " + statement->get_string(5)));
			}
		}
		catch (const std::exception& failure)
		{
			hb::logger::error("logistics: cannot read the chat log from {}: {}", logistics_log::writer().file, failure.what());
			return std::nullopt;
		}
		return lines;
	}

	void close_logistics()
	{
		// stop queueing first: what is logged from here on (the shutdown lines) goes to server.log
		{
			logistics_log::row_queue& q = logistics_log::queue();
			std::lock_guard lock(q.mutex);
			q.accepting = false;
		}
		if (logistics_log::writer().connection != nullptr)
		{
			logistics_log::write_queue();
		}
		set_logistics_connection(nullptr, {});
	}

} // namespace hb::server::db
