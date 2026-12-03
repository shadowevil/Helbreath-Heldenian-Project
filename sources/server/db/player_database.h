#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace schemata::driver
{
	class CachedStatement;
	class Connection;
}

namespace hb::server::db
{
	/// <summary>The result codes of player_stmt and player_db, matching sqlite3's SQLITE_OK, SQLITE_ERROR, SQLITE_ROW and SQLITE_DONE.</summary>
	inline constexpr int player_ok = 0;
	inline constexpr int player_error = 1;
	inline constexpr int player_row = 100;
	inline constexpr int player_done = 101;

	/// <summary>Whose fault a failed call was.</summary>
	enum class failure_kind
	{
		none,
		own_data, // a constraint, a failed bind, or a row that is not there: only this caller's data
		database, // everything else
	};

	/// <summary>The last failed call: its kind and SQLite's primary result code (0 when there is none).</summary>
	struct player_failure
	{
		failure_kind kind = failure_kind::none;
		int code = 0;
	};

	/// <summary>What became of the writes since the last look (player_db::take_write_outcome).</summary>
	struct write_outcome
	{
		bool committed = false;
		bool failed = false; // of the database kind
	};

	/// <summary>What became of one save of a player's data.</summary>
	/// <tags>character save, failed save</tags>
	enum class save_result
	{
		saved,
		own_data, // refused for what this character holds
		database, // the database failed
		skipped, // the database is down: nothing was tried
	};

	/// <summary>Tells whether the rows of characters may have been written by anyone but the save that remembers them.</summary>
	/// <tags>character save, data version</tags>
	struct rows_version
	{
		std::uint64_t connection = 0; // this process's count of player connections
		std::uint64_t own_writes = 0; // player_db::mark_rows_unknown() calls
		std::int64_t data_version = 0; // PRAGMA data_version: changes when another connection commits, not for our own writes

		bool operator==(const rows_version&) const = default;
	};

	class player_db;

	/// <summary>One prepared statement on player.db (paths.databases.player), owned by the std::unique_ptr that player_db::prepare() returns.</summary>
	/// <tags>player db, sqlite, accounts, characters</tags>
	/// <remarks>HH-0146: accounts, characters and the operator tables, on database_set's player connection. The stores that read and write it (player_store, operator_store) were written against the sqlite3_* API, so this keeps its semantics over the Schemata connection: result codes instead of exceptions, 1-based binds, NULL reading as 0 / nullptr, column text valid until the next step. Main thread only, as is everything on database_set's connections.</remarks>
	class player_stmt
	{
	public:
		// db receives the error of a failed step; it outlives the statement.
		player_stmt(std::unique_ptr<schemata::driver::CachedStatement> statement, player_db& db, bool writes);
		~player_stmt();
		player_stmt(const player_stmt&) = delete;
		player_stmt& operator=(const player_stmt&) = delete;

		/// <summary>Narrowed to 32 bits as sqlite3_bind_int would be given an int.</summary>
		[[nodiscard]] int bind_int(int index, int value);
		[[nodiscard]] int bind_int64(int index, std::int64_t value);
		/// <summary>The text is copied.</summary>
		[[nodiscard]] int bind_text(int index, std::string_view value);
		/// <summary>Returns player_row, player_done, or player_error with the db's last_error() saying why.</summary>
		[[nodiscard]] int step();
		/// <summary>Also clears the bindings (Schemata's reset does); every caller binds every parameter after a reset.</summary>
		void reset();
		[[nodiscard]] int column_int(int column) const;
		[[nodiscard]] std::int64_t column_int64(int column) const;
		/// <summary>The column's text, empty for NULL; the view is valid until the next step() or reset().</summary>
		[[nodiscard]] std::string_view column_string(int column) const;
		/// <summary>True when the row holds an integer there: no NULL, text, real or blob.</summary>
		[[nodiscard]] bool is_integer(int column) const;
		/// <summary>True when the column is NULL or does not exist.</summary>
		[[nodiscard]] bool is_null(int column) const;
		/// <summary>The column's text, nullptr for NULL; valid until the next step() or reset().</summary>
		/// <remarks>Legacy: callers outside db/ (game.cpp, operator_store.cpp, teleport_list_manager.cpp) still read through it; use column_string().</remarks>
		[[nodiscard]] const unsigned char* column_text(int column) const;

	private:
		[[nodiscard]] bool has_value(int column) const;
		[[nodiscard]] const std::string* text_cell(int column) const;

		std::unique_ptr<schemata::driver::CachedStatement> m_statement;
		player_db* m_db;
		bool m_writes;
		// the row's text, NUL-terminated; cleared by step()
		mutable std::vector<std::optional<std::string>> m_text;
	};

	class player_db
	{
	public:
		explicit player_db(schemata::driver::Connection& connection);

		/// <summary>The prepared statement, or nullptr with last_error() saying why.</summary>
		/// <remarks>Lent by the connection's statement cache, which takes it back, reset, when it is destroyed; so hold it for one use. One that failed is closed instead.</remarks>
		[[nodiscard]] std::unique_ptr<player_stmt> prepare(std::string_view sql);
		/// <summary>One statement without results.</summary>
		/// <remarks>Transaction control (BEGIN, COMMIT, ROLLBACK, END, SAVEPOINT, RELEASE) is refused: it goes through begin() / commit() / rollback(), so the connection always knows its state. False after recording the error.</remarks>
		[[nodiscard]] bool exec(std::string_view sql);
		/// <summary>The connection's own transaction calls; false after recording the error.</summary>
		/// <remarks>A refused commit is already rolled back (Schemata), and rollback() does nothing when no transaction is open.</remarks>
		[[nodiscard]] bool begin();
		[[nodiscard]] bool commit();
		bool rollback();
		[[nodiscard]] const std::string& last_error() const { return m_error; }
		/// <summary>Rows the last INSERT, UPDATE or DELETE changed, as sqlite3_changes.</summary>
		[[nodiscard]] int changes() const;
		/// <summary>How long a statement waits for another writer's lock from now on; false after recording the error.</summary>
		bool set_lock_wait(std::chrono::milliseconds wait);
		void set_error(std::string error) { m_error = std::move(error); }

		/// <summary>The failure since begin(); a rollback keeps it.</summary>
		[[nodiscard]] const player_failure& failure() const { return m_failure; }
		/// <summary>Records a failure of the caller's own data that SQLite does not report, such as a row that is not there.</summary>
		void fail_own_data(std::string error);
		/// <summary>Records a failed call; `write` tells whether it counts as a failed write.</summary>
		void fail(const std::exception& failure, bool write);
		/// <summary>A statement that writes ran to its end: committed at once unless a transaction is open.</summary>
		void note_written();
		/// <summary>The outcome of the writes since the last call. A caller reads it between statements, never inside a transaction.</summary>
		[[nodiscard]] write_outcome take_write_outcome() { return std::exchange(m_outcome, {}); }
		/// <summary>The number of the open transaction, or of the last one; never 0 after a begin().</summary>
		[[nodiscard]] std::uint64_t transaction() const { return m_transaction; }
		/// <summary>The number of the last transaction whose commit worked.</summary>
		[[nodiscard]] std::uint64_t committed_transaction() const { return m_committed_transaction; }
		/// <summary>The version of the characters' rows, read inside the open transaction; nullopt when it cannot be read.</summary>
		[[nodiscard]] std::optional<rows_version> current_rows_version();
		/// <summary>Called by every writer of a character's numbered rows but the session's own save, so that no session trusts what it remembers (HH-0554).</summary>
		void mark_rows_unknown() { ++m_own_row_writes; }
		/// <summary>Closes the prepared statements kept; before the connection closes.</summary>
		void close_statements();

	private:
		/// <summary>Runs one connection call, turning an exception into false and last_error().</summary>
		template <typename Action>
		bool run(Action&& action, bool write);

		schemata::driver::Connection* m_connection;
		std::uint64_t m_connection_number;
		std::uint64_t m_transaction = 0;
		std::uint64_t m_committed_transaction = 0;
		std::uint64_t m_own_row_writes = 0;
		std::string m_error;
		player_failure m_failure;
		write_outcome m_outcome;
		bool m_in_transaction = false;
		bool m_wrote = false; // a statement of the open transaction wrote
	};

	/// <summary>Helpers both stores share: exec and the transaction calls, logging the error on failure, and a column's text copied into a fixed buffer (NULL as an empty string, truncated to fit).</summary>
	bool player_exec_logged(player_db* db, std::string_view sql);
	bool player_begin(player_db* db);
	bool player_commit(player_db* db);
	bool player_rollback(player_db* db);
	/// <remarks>Legacy: operator_store.cpp still copies into char fields through it; inside db/ use copy_text (text_copy.h) with column_string().</remarks>
	void player_copy_text(const player_stmt& stmt, int column, char* dest, std::size_t dest_size);

	/// <summary>Hands over database_set's player connection once its ensure has passed at boot, with its file (paths.databases.player) for the log lines, and takes it back (nullptr, "") before database_set closes.</summary>
	/// <tags>player db, startup</tags>
	/// <remarks>Main thread only.</remarks>
	void set_player_connection(schemata::driver::Connection* connection, std::string path);

	/// <summary>That file, or empty while no connection is set.</summary>
	[[nodiscard]] const std::string& player_database_file();

	/// <summary>The player database; nullptr after logging while no connection is set.</summary>
	[[nodiscard]] player_db* open_player_database();

} // namespace hb::server::db
