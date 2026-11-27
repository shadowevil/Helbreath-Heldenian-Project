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
	// player.db (paths.databases.player; HH-0146): accounts, characters and the operator tables, on database_set's
	// player connection. The stores that read and write it (account_sqlite_store, operator_store) were written
	// against the sqlite3_* API, so this keeps that shape over the Schemata
	// connection: result codes instead of exceptions, 1-based binds, NULL reading as 0 / nullptr, column text valid
	// until the next step. Main thread only, as is everything on database_set's connections.

	// sqlite3's SQLITE_OK / SQLITE_ERROR / SQLITE_ROW / SQLITE_DONE
	inline constexpr int player_ok = 0;
	inline constexpr int player_error = 1;
	inline constexpr int player_row = 100;
	inline constexpr int player_done = 101;

	class player_db;

	class player_stmt
	{
	public:
		// db receives the error text of a failed step; it outlives the statement.
		player_stmt(std::unique_ptr<schemata::driver::Statement> statement, player_db& db);
		~player_stmt();
		player_stmt(const player_stmt&) = delete;
		player_stmt& operator=(const player_stmt&) = delete;

		// Narrowed to 32 bits as sqlite3_bind_int would be given an int.
		[[nodiscard]] int bind_int(int index, int value);
		[[nodiscard]] int bind_int64(int index, std::int64_t value);
		// The text is copied; nullptr binds NULL.
		[[nodiscard]] int bind_text(int index, const char* value);
		// player_row, player_done, or player_error with the db's last_error() saying why.
		[[nodiscard]] int step();
		// Also clears the bindings (Schemata's reset does); every caller binds every parameter after a reset.
		void reset();
		[[nodiscard]] int column_int(int column) const;
		[[nodiscard]] std::int64_t column_int64(int column) const;
		[[nodiscard]] const unsigned char* column_text(int column) const;

	private:
		[[nodiscard]] bool has_value(int column) const;

		std::unique_ptr<schemata::driver::Statement> m_statement;
		player_db* m_db;
		// The row's text, NUL-terminated; cleared by step()
		mutable std::vector<std::optional<std::string>> m_text;
	};

	class player_db
	{
	public:
		explicit player_db(schemata::driver::Connection& connection) : m_connection(&connection) {}

		// player_ok and *out set, or player_error with last_error() saying why.
		[[nodiscard]] int prepare(const char* sql, player_stmt** out);
		// One statement without results. Transaction control (BEGIN, COMMIT, ROLLBACK, END, SAVEPOINT, RELEASE) is
		// refused: it goes through begin() / commit() / rollback(), so the connection always knows its state. False
		// after recording the error.
		[[nodiscard]] bool exec(std::string_view sql);
		// The connection's own transaction calls; false after recording the error. A refused commit is already
		// rolled back (Schemata), and rollback() does nothing when no transaction is open.
		[[nodiscard]] bool begin();
		[[nodiscard]] bool commit();
		bool rollback();
		[[nodiscard]] const char* last_error() const { return m_error.c_str(); }
		// Rows the last INSERT, UPDATE or DELETE changed, as sqlite3_changes.
		[[nodiscard]] int changes() const;
		void set_error(std::string error) { m_error = std::move(error); }

	private:
		// Runs one connection call, turning an exception into false and last_error().
		template <typename Action>
		bool run(Action&& action);

		schemata::driver::Connection* m_connection;
		std::string m_error;
	};

	// The sqlite3_* names the stores call, over the classes above.
	inline int player_prepare(player_db* db, const char* sql, player_stmt** out) { return db->prepare(sql, out); }
	inline int player_bind_int(player_stmt* stmt, int index, int value) { return stmt->bind_int(index, value); }
	inline int player_bind_int64(player_stmt* stmt, int index, std::int64_t value) { return stmt->bind_int64(index, value); }
	inline int player_bind_text(player_stmt* stmt, int index, const char* value) { return stmt->bind_text(index, value); }
	inline int player_column_int(player_stmt* stmt, int column) { return stmt->column_int(column); }
	inline std::int64_t player_column_int64(player_stmt* stmt, int column) { return stmt->column_int64(column); }
	inline const unsigned char* player_column_text(player_stmt* stmt, int column) { return stmt->column_text(column); }
	inline void player_reset(player_stmt* stmt) { stmt->reset(); }
	inline void player_finalize(player_stmt* stmt) { delete stmt; }
	inline int player_step(player_stmt* stmt) { return stmt->step(); }
	inline const char* player_errmsg(player_db* db) { return db->last_error(); }
	inline int player_changes(player_db* db) { return db->changes(); }

	// Helpers both stores share: exec and the transaction calls, logging the error on failure, and a column's text
	// copied into a fixed buffer (NULL as an empty string, truncated to fit).
	bool player_exec_logged(player_db* db, const char* sql);
	bool player_begin(player_db* db);
	bool player_commit(player_db* db);
	bool player_rollback(player_db* db);
	void player_copy_text(player_stmt* stmt, int column, char* dest, std::size_t dest_size);

	// Hands over database_set's player connection once its ensure has passed at boot, with its file
	// (paths.databases.player) for the log lines, and takes it back (nullptr, "") before database_set closes. Main
	// thread only.
	void set_player_connection(schemata::driver::Connection* connection, std::string path);

	// That file, or empty while no connection is set.
	[[nodiscard]] const std::string& player_database_file();

	// The player database; nullptr after logging while no connection is set.
	[[nodiscard]] player_db* open_player_database();

} // namespace hb::server::db
