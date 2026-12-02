#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace schemata::driver
{
	class Connection;
	class Statement;
}

namespace hb::server::db
{
	/// <summary>One prepared query of the static-content loaders (world_loaders, map_loaders) on the world connection.</summary>
	/// <tags>world content, loader, sqlite</tags>
	/// <remarks>Keeps the sqlite3_* semantics those loaders were written against: errors are false rather than exceptions, NULL or an absent column reads as 0 / nullptr, and text stays valid until the next step().</remarks>
	class content_statement
	{
	public:
		explicit content_statement(std::unique_ptr<schemata::driver::Statement> statement);
		~content_statement();
		content_statement(const content_statement&) = delete;
		content_statement& operator=(const content_statement&) = delete;

		/// <summary>Binds text at a 1-based index like sqlite3_bind_text; the text is copied.</summary>
		bool bind_text(int index, std::string_view value);
		/// <summary>Returns true when a row is ready; false at the end or on an error.</summary>
		bool step();
		[[nodiscard]] bool failed() const { return m_failed; }
		[[nodiscard]] int column_int(int column) const;
		[[nodiscard]] double column_double(int column) const;
		/// <summary>Returns the column text, empty for NULL; the view is valid until the next step() or the statement's end.</summary>
		[[nodiscard]] std::string_view column_string(int column) const;
		/// <summary>True when the column is NULL or does not exist.</summary>
		[[nodiscard]] bool is_null(int column) const;
		/// <summary>Returns the column text, nullptr for NULL; valid until the next step() or the statement's end.</summary>
		/// <remarks>Legacy: callers outside db/ (game.cpp, teleport_list_manager.cpp) still read through it; use column_string().</remarks>
		[[nodiscard]] const unsigned char* column_text(int column) const;

	private:
		[[nodiscard]] bool has_value(int column) const;
		[[nodiscard]] const std::string* text_cell(int column) const;

		std::unique_ptr<schemata::driver::Statement> m_statement;
		mutable bool m_failed = false;
		// the row's text, NUL-terminated; cleared by step()
		mutable std::vector<std::optional<std::string>> m_text;
	};

	/// <summary>Where the content loaders read from: database_set's world connection, borrowed for one load; an empty source converts to false.</summary>
	/// <remarks>The connection must outlive the source, and database_set closes after every load ends. Main thread only; read-only by use, since the loaders run SELECTs only.</remarks>
	class content_source
	{
	public:
		content_source() = default;
		explicit content_source(schemata::driver::Connection& connection) : m_connection(&connection) {}

		[[nodiscard]] explicit operator bool() const { return m_connection != nullptr; }

		/// <summary>Prepares the SQL; nullptr when it does not prepare, and last_error() then says why.</summary>
		[[nodiscard]] std::unique_ptr<content_statement> prepare(std::string_view sql);
		/// <summary>Reads related world tables from one snapshot and commits only if the reader succeeds.</summary>
		[[nodiscard]] bool read_snapshot(const std::function<bool()>& read);
		[[nodiscard]] const std::string& last_error() const { return m_error; }

	private:
		schemata::driver::Connection* m_connection = nullptr;
		std::string m_error;
	};

} // namespace hb::server::db
