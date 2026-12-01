#include "player_database.h"

#include "log.h"
#include "text_copy.h"

#include <schemata/core/error.h>
#include <schemata/driver/driver.h>

#include <cctype>
#include <cstddef>
#include <exception>
#include <format>
#include <span>
#include <utility>

namespace hb::server::db
{
	namespace player_database_detail
	{
		// Set and cleared by the main thread around database_set's lifetime.
		std::string g_path;
		std::unique_ptr<player_db> g_db;

		/// <summary>The statement's first word, in capitals.</summary>
		std::string first_word(std::string_view sql)
		{
			std::size_t start = 0;
			while (start < sql.size() && std::isspace(static_cast<unsigned char>(sql[start])))
				++start;
			std::string word;
			for (std::size_t i = start; i < sql.size() && std::isalpha(static_cast<unsigned char>(sql[i])); ++i)
				word += static_cast<char>(std::toupper(static_cast<unsigned char>(sql[i])));
			return word;
		}

		bool is_write(std::string_view sql)
		{
			const std::string word = first_word(sql);
			return word == "INSERT" || word == "UPDATE" || word == "DELETE" || word == "REPLACE";
		}

		/// <summary>Only a constraint is the caller's own data; a lock, a full disk and everything unknown is the database.</summary>
		player_failure classify(const std::exception& failure)
		{
			constexpr int primary_code_mask = 0xFF;
			const auto* database = dynamic_cast<const schemata::database_error*>(&failure);
			const int code = database != nullptr ? database->native_code() & primary_code_mask : 0;
			const bool constraint = dynamic_cast<const schemata::constraint_violation*>(&failure) != nullptr;
			return {constraint ? failure_kind::own_data : failure_kind::database, code};
		}
	} // namespace player_database_detail

	using namespace player_database_detail;

	player_stmt::player_stmt(std::unique_ptr<schemata::driver::CachedStatement> statement, player_db& db, bool writes)
		: m_statement(std::move(statement)), m_db(&db), m_writes(writes)
	{
	}

	player_stmt::~player_stmt() = default;

	int player_stmt::bind_int(int index, int value)
	{
		return bind_int64(index, value);
	}

	int player_stmt::bind_int64(int index, std::int64_t value)
	{
		try
		{
			(*m_statement)->bind(index - 1, value);
			return player_ok;
		}
		catch (const std::exception& failure)
		{
			m_db->fail_own_data(failure.what());
			return player_error;
		}
	}

	int player_stmt::bind_text(int index, std::string_view value)
	{
		try
		{
			// a default-constructed view has no data pointer and would bind NULL
			(*m_statement)->bind(index - 1, value.data() != nullptr ? value : std::string_view(""));
			return player_ok;
		}
		catch (const std::exception& failure)
		{
			m_db->fail_own_data(failure.what());
			return player_error;
		}
	}

	int player_stmt::step()
	{
		m_text.clear();
		try
		{
			const bool row = (*m_statement)->step();
			if (m_writes && !row)
				m_db->note_written();
			return row ? player_row : player_done;
		}
		catch (const std::exception& failure)
		{
			m_db->fail(failure, m_writes);
			return player_error;
		}
	}

	void player_stmt::reset()
	{
		m_text.clear();
		try
		{
			(*m_statement)->reset();
		}
		catch (const std::exception& failure)
		{
			m_db->set_error(failure.what());
		}
	}

	int player_stmt::column_int(int column) const
	{
		// as sqlite3_column_int: the low 32 bits of the 64-bit value
		return static_cast<int>(column_int64(column));
	}

	std::int64_t player_stmt::column_int64(int column) const
	{
		try
		{
			return has_value(column) ? (*m_statement)->get_int64(column) : 0;
		}
		catch (const std::exception&)
		{
			return 0;
		}
	}

	std::string_view player_stmt::column_string(int column) const
	{
		const std::string* cell = text_cell(column);
		return cell != nullptr ? std::string_view(*cell) : std::string_view();
	}

	bool player_stmt::is_integer(int column) const
	{
		return has_value(column) && (*m_statement)->cell_kind(column) == schemata::driver::CellKind::integer;
	}

	bool player_stmt::is_null(int column) const
	{
		return !has_value(column);
	}

	const unsigned char* player_stmt::column_text(int column) const
	{
		const std::string* cell = text_cell(column);
		return cell != nullptr ? reinterpret_cast<const unsigned char*>(cell->c_str()) : nullptr;
	}

	/// <summary>The column's cached text, nullptr for NULL or an error.</summary>
	/// <remarks>The cache is sized once per row, so text handed out for one column stays valid while another is read.</remarks>
	const std::string* player_stmt::text_cell(int column) const
	{
		try
		{
			if (!has_value(column))
				return nullptr;
			if (m_text.empty())
				m_text.resize(static_cast<std::size_t>((*m_statement)->column_count()));
			std::optional<std::string>& cell = m_text.at(static_cast<std::size_t>(column));
			if (!cell)
				cell = (*m_statement)->get_string(column);
			return &*cell;
		}
		catch (const std::exception&)
		{
			return nullptr;
		}
	}

	bool player_stmt::has_value(int column) const
	{
		return column >= 0 && column < (*m_statement)->column_count() && !(*m_statement)->is_null(column);
	}

	player_db::player_db(schemata::driver::Connection& connection) : m_connection(&connection)
	{
		static std::uint64_t connections = 0;
		m_connection_number = ++connections;
		// More than the statements there are: a save alone has 50 (db/saved_rows.cpp)
		constexpr std::size_t kept_statements = 256;
		schemata::driver::StatementCacheOptions cache;
		cache.max_statements = kept_statements;
		m_connection->set_statement_cache(cache);
	}

	void player_db::close_statements()
	{
		m_connection->set_statement_cache({});
	}

	std::optional<rows_version> player_db::current_rows_version()
	{
		const std::unique_ptr<player_stmt> stmt = prepare("PRAGMA data_version");
		if (!stmt || stmt->step() != player_row)
		{
			return std::nullopt;
		}
		return rows_version{m_connection_number, m_own_row_writes, stmt->column_int64(0)};
	}

	std::unique_ptr<player_stmt> player_db::prepare(std::string_view sql)
	{
		try
		{
			return std::make_unique<player_stmt>(std::make_unique<schemata::driver::CachedStatement>(m_connection->prepare_cached(sql)), *this, is_write(sql));
		}
		catch (const std::exception& failure)
		{
			fail(failure, is_write(sql));
			return nullptr;
		}
	}

	void player_db::fail_own_data(std::string error)
	{
		m_error = std::move(error);
		m_failure = {failure_kind::own_data, 0};
	}

	void player_db::fail(const std::exception& failure, bool write)
	{
		m_error = failure.what();
		m_failure = classify(failure);
		if (write && m_failure.kind == failure_kind::database)
			m_outcome.failed = true;
	}

	void player_db::note_written()
	{
		if (m_in_transaction)
			m_wrote = true;
		else
			m_outcome.committed = true;
	}

	template <typename Action>
	bool player_db::run(Action&& action, bool write)
	{
		try
		{
			action();
			return true;
		}
		catch (const std::exception& failure)
		{
			fail(failure, write);
			return false;
		}
	}

	bool player_db::exec(std::string_view sql)
	{
		const std::string word = first_word(sql);
		if (word == "BEGIN" || word == "COMMIT" || word == "ROLLBACK" || word == "END" || word == "SAVEPOINT" ||
			word == "RELEASE")
		{
			m_error = "transaction control goes through begin() / commit() / rollback(), not exec()";
			return false;
		}
		const bool write = is_write(sql);
		const bool done = run([&] { m_connection->execute(sql); }, write);
		if (done && write)
			note_written();
		return done;
	}

	bool player_db::begin()
	{
		m_failure = {};
		m_in_transaction = run([&] { m_connection->begin(); }, true);
		++m_transaction;
		m_wrote = false;
		return m_in_transaction;
	}

	bool player_db::commit()
	{
		const bool done = run([&] { m_connection->commit(); }, true);
		if (done && m_wrote)
			m_outcome.committed = true;
		if (done && m_in_transaction)
			m_committed_transaction = m_transaction;
		m_in_transaction = false;
		m_wrote = false;
		return done;
	}

	bool player_db::rollback()
	{
		const player_failure cause = m_failure;
		const bool done = run([&] { m_connection->rollback(); }, true);
		m_failure = cause;
		m_in_transaction = false;
		m_wrote = false;
		return done;
	}

	int player_db::changes() const
	{
		return static_cast<int>(m_connection->affected_rows());
	}

	bool player_db::set_lock_wait(std::chrono::milliseconds wait)
	{
		// The pragma answers with the value it set, so it is a query
		return run([&] { (void)m_connection->prepare(std::format("PRAGMA busy_timeout = {}", wait.count()))->step(); }, false);
	}

	bool player_exec_logged(player_db* db, std::string_view sql)
	{
		if (!db->exec(sql))
		{
			hb::logger::error("SQLite exec failed: {}", db->last_error());
			return false;
		}
		return true;
	}

	namespace player_database_detail
	{
		bool logged(player_db* db, bool ok, std::string_view what)
		{
			if (!ok)
				hb::logger::error("SQLite {} failed: {}", what, db->last_error());
			return ok;
		}
	}

	bool player_begin(player_db* db)
	{
		return logged(db, db->begin(), "BEGIN");
	}

	bool player_commit(player_db* db)
	{
		return logged(db, db->commit(), "COMMIT");
	}

	bool player_rollback(player_db* db)
	{
		return logged(db, db->rollback(), "ROLLBACK");
	}

	void player_copy_text(const player_stmt& stmt, int column, char* dest, std::size_t dest_size)
	{
		copy_text(std::span<char>(dest, dest_size), stmt.column_string(column));
	}

	void set_player_connection(schemata::driver::Connection* connection, std::string path)
	{
		player_database_detail::g_path = connection != nullptr ? std::move(path) : std::string();
		if (player_database_detail::g_db != nullptr)
		{
			player_database_detail::g_db->close_statements();
		}
		player_database_detail::g_db = connection != nullptr ? std::make_unique<player_db>(*connection) : nullptr;
	}

	const std::string& player_database_file()
	{
		return player_database_detail::g_path;
	}

	player_db* open_player_database()
	{
		if (player_database_detail::g_db == nullptr)
		{
			hb::logger::error("database: the player database is not open");
		}
		return player_database_detail::g_db.get();
	}

} // namespace hb::server::db
