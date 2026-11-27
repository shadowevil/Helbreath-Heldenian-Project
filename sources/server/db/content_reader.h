#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace schemata::driver
{
	class Connection;
	class Statement;
}

namespace hb::server::db
{
	// One prepared query of the static-content loaders (game_config_sqlite_store, map_info_sqlite_store) on the world
	// connection, with the sqlite3_* semantics those loaders were written against: errors are false rather than
	// exceptions, NULL or an absent column reads as 0 / nullptr, and text stays valid until the next step().
	class content_statement
	{
	public:
		explicit content_statement(std::unique_ptr<schemata::driver::Statement> statement);
		~content_statement();
		content_statement(const content_statement&) = delete;
		content_statement& operator=(const content_statement&) = delete;

		// 1-based like sqlite3_bind_text; the text is copied. A nullptr binds NULL.
		bool bind_text(int index, const char* value);
		// True when a row is ready; false at the end or on an error.
		bool step();
		[[nodiscard]] int column_int(int column) const;
		[[nodiscard]] double column_double(int column) const;
		// nullptr for NULL; valid until the next step() or the statement's end.
		[[nodiscard]] const unsigned char* column_text(int column) const;

	private:
		[[nodiscard]] bool has_value(int column) const;

		std::unique_ptr<schemata::driver::Statement> m_statement;
		// The row's text, NUL-terminated; cleared by step()
		mutable std::vector<std::optional<std::string>> m_text;
	};

	// Where the content loaders read from: database_set's world connection, borrowed for one load (it must outlive
	// this source; database_set closes after every load ends). Main thread only; read-only by use (the loaders run
	// SELECTs only). An empty source is false.
	class content_source
	{
	public:
		content_source() = default;
		explicit content_source(schemata::driver::Connection& connection) : m_connection(&connection) {}

		[[nodiscard]] explicit operator bool() const { return m_connection != nullptr; }

		// nullptr when the SQL does not prepare; last_error() then says why.
		[[nodiscard]] std::unique_ptr<content_statement> prepare(const char* sql);
		[[nodiscard]] const char* last_error() const { return m_error.c_str(); }

	private:
		schemata::driver::Connection* m_connection = nullptr;
		std::string m_error;
	};

} // namespace hb::server::db
