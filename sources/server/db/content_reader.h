#pragma once

#include <memory>
#include <string>

struct sqlite3;

namespace schemata::driver
{
	class Connection;
}

namespace hb::server::db
{
	// One prepared query of the static-content loaders (game_config_sqlite_store, map_info_sqlite_store): exactly the
	// part of the sqlite3 API they use, so one loader body reads either backend (HH-0144 G5).
	class content_statement
	{
	public:
		virtual ~content_statement() = default;

		// 1-based like sqlite3_bind_text; the text is copied. A nullptr binds NULL.
		virtual bool bind_text(int index, const char* value) = 0;
		// True when a row is ready (sqlite3_step() == SQLITE_ROW); false at the end or on an error.
		virtual bool step() = 0;
		// As sqlite3_column_int / _double: 0 for NULL.
		[[nodiscard]] virtual int column_int(int column) const = 0;
		[[nodiscard]] virtual double column_double(int column) const = 0;
		// As sqlite3_column_text: nullptr for NULL, valid until the next step() or the statement's end.
		[[nodiscard]] virtual const unsigned char* column_text(int column) const = 0;
	};

	// Where the content loaders read from: a legacy file they own (gamedata.db / mapinfo.db, the same sqlite3_* calls
	// as before) or the world Schemata connection, borrowed from database_set. Main thread only; read-only by use
	// (the loaders run SELECTs only). Movable, not copyable; an empty source is false.
	class content_source
	{
	public:
		content_source() = default;
		~content_source();
		content_source(content_source&& other) noexcept;
		content_source& operator=(content_source&& other) noexcept;
		content_source(const content_source&) = delete;
		content_source& operator=(const content_source&) = delete;

		// Takes ownership of an open legacy handle; it is closed with sqlite3_close.
		[[nodiscard]] static content_source adopt(sqlite3* db);
		// Borrows the world connection; it must outlive this source (database_set closes after every load ends).
		[[nodiscard]] static content_source borrow(schemata::driver::Connection& connection);

		[[nodiscard]] explicit operator bool() const;

		// nullptr when the SQL does not prepare; last_error() then says why.
		[[nodiscard]] std::unique_ptr<content_statement> prepare(const char* sql);
		// sqlite3_errmsg() for a legacy handle; the last prepare failure for the world connection.
		[[nodiscard]] const char* last_error() const;

		// Closes an owned handle, forgets a borrowed connection.
		void close();

	private:
		sqlite3* m_db = nullptr;
		schemata::driver::Connection* m_connection = nullptr;
		std::string m_error;
	};

} // namespace hb::server::db
