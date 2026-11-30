#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace schemata::driver
{
	class Connection;
	class Statement;
}

namespace hb::server::db
{
	/// <summary>The result codes of player_stmt and player_db, matching sqlite3's SQLITE_OK, SQLITE_ERROR, SQLITE_ROW and SQLITE_DONE.</summary>
	inline constexpr int player_ok = 0;
	inline constexpr int player_error = 1;
	inline constexpr int player_row = 100;
	inline constexpr int player_done = 101;

	class player_db;

	/// <summary>One prepared statement on player.db (paths.databases.player), owned by the std::unique_ptr that player_db::prepare() returns.</summary>
	/// <tags>player db, sqlite, accounts, characters</tags>
	/// <remarks>HH-0146: accounts, characters and the operator tables, on database_set's player connection. The stores that read and write it (player_store, operator_store) were written against the sqlite3_* API, so this keeps its semantics over the Schemata connection: result codes instead of exceptions, 1-based binds, NULL reading as 0 / nullptr, column text valid until the next step. Main thread only, as is everything on database_set's connections.</remarks>
	class player_stmt
	{
	public:
		// db receives the error text of a failed step; it outlives the statement.
		player_stmt(std::unique_ptr<schemata::driver::Statement> statement, player_db& db);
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
		/// <summary>True when the column is NULL or does not exist.</summary>
		[[nodiscard]] bool is_null(int column) const;
		/// <summary>The column's text, nullptr for NULL; valid until the next step() or reset().</summary>
		/// <remarks>Legacy: callers outside db/ (game.cpp, operator_store.cpp, teleport_list_manager.cpp) still read through it; use column_string().</remarks>
		[[nodiscard]] const unsigned char* column_text(int column) const;

	private:
		[[nodiscard]] bool has_value(int column) const;
		[[nodiscard]] const std::string* text_cell(int column) const;

		std::unique_ptr<schemata::driver::Statement> m_statement;
		player_db* m_db;
		// the row's text, NUL-terminated; cleared by step()
		mutable std::vector<std::optional<std::string>> m_text;
	};

	class player_db
	{
	public:
		explicit player_db(schemata::driver::Connection& connection) : m_connection(&connection) {}

		/// <summary>The prepared statement, or nullptr with last_error() saying why.</summary>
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
		void set_error(std::string error) { m_error = std::move(error); }

	private:
		/// <summary>Runs one connection call, turning an exception into false and last_error().</summary>
		template <typename Action>
		bool run(Action&& action);

		schemata::driver::Connection* m_connection;
		std::string m_error;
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
