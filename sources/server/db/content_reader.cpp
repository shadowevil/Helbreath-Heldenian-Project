#include "content_reader.h"

#include "sqlite3.h"

#include <schemata/driver/driver.h>

#include <cstddef>
#include <exception>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::server::db
{
	namespace
	{
		// The legacy backend: the calls the loaders made before the port.
		class sqlite_statement final : public content_statement
		{
		public:
			explicit sqlite_statement(sqlite3_stmt* statement) : m_statement(statement) {}
			~sqlite_statement() override
			{
				sqlite3_finalize(m_statement);
			}
			sqlite_statement(const sqlite_statement&) = delete;
			sqlite_statement& operator=(const sqlite_statement&) = delete;

			bool bind_text(int index, const char* value) override
			{
				return sqlite3_bind_text(m_statement, index, value, -1, SQLITE_TRANSIENT) == SQLITE_OK;
			}
			bool step() override
			{
				return sqlite3_step(m_statement) == SQLITE_ROW;
			}
			int column_int(int column) const override
			{
				return sqlite3_column_int(m_statement, column);
			}
			double column_double(int column) const override
			{
				return sqlite3_column_double(m_statement, column);
			}
			const unsigned char* column_text(int column) const override
			{
				return sqlite3_column_text(m_statement, column);
			}

		private:
			sqlite3_stmt* m_statement;
		};

		// The world backend: a Schemata statement on database_set's world connection. Its errors are exceptions; they
		// are turned into the legacy backend's answers (false, no row), which is what the loaders test for.
		class schemata_statement final : public content_statement
		{
		public:
			explicit schemata_statement(std::unique_ptr<schemata::driver::Statement> statement)
				: m_statement(std::move(statement))
			{
			}

			bool bind_text(int index, const char* value) override
			{
				try
				{
					if (value == nullptr)
						m_statement->bind_null(index - 1);
					else
						m_statement->bind(index - 1, std::string_view(value));
					return true;
				}
				catch (const std::exception&)
				{
					return false;
				}
			}
			bool step() override
			{
				m_text.clear();
				try
				{
					return m_statement->step();
				}
				catch (const std::exception&)
				{
					return false;
				}
			}
			int column_int(int column) const override
			{
				// sqlite3_column_int keeps the low 32 bits of the 64-bit value; a driver failure reads as NULL
				try
				{
					return has_value(column) ? static_cast<int>(m_statement->get_int64(column)) : 0;
				}
				catch (const std::exception&)
				{
					return 0;
				}
			}
			double column_double(int column) const override
			{
				try
				{
					return has_value(column) ? m_statement->get_double(column) : 0.0;
				}
				catch (const std::exception&)
				{
					return 0.0;
				}
			}
			const unsigned char* column_text(int column) const override
			{
				try
				{
					if (!has_value(column))
						return nullptr;
					// Sized once per row to every column, so a pointer handed out for one column stays valid while
					// another is read; a column read twice keeps its first text, as sqlite3_column_text does.
					if (m_text.empty())
						m_text.resize(static_cast<std::size_t>(m_statement->column_count()));
					std::optional<std::string>& cell = m_text.at(static_cast<std::size_t>(column));
					if (!cell)
						cell = m_statement->get_string(column);
					return reinterpret_cast<const unsigned char*>(cell->c_str());
				}
				catch (const std::exception&)
				{
					return nullptr;
				}
			}

		private:
			// sqlite3 answers NULL (0, nullptr) for a column out of range; Schemata would throw
			[[nodiscard]] bool has_value(int column) const
			{
				return column >= 0 && column < m_statement->column_count() && !m_statement->is_null(column);
			}

			std::unique_ptr<schemata::driver::Statement> m_statement;
			// The row's text, NUL-terminated as sqlite3_column_text gives it; cleared by step()
			mutable std::vector<std::optional<std::string>> m_text;
		};
	}

	content_source::~content_source()
	{
		close();
	}

	content_source::content_source(content_source&& other) noexcept
		: m_db(std::exchange(other.m_db, nullptr)),
		m_connection(std::exchange(other.m_connection, nullptr)),
		m_error(std::move(other.m_error))
	{
	}

	content_source& content_source::operator=(content_source&& other) noexcept
	{
		if (this != &other)
		{
			close();
			m_db = std::exchange(other.m_db, nullptr);
			m_connection = std::exchange(other.m_connection, nullptr);
			m_error = std::move(other.m_error);
		}
		return *this;
	}

	content_source content_source::adopt(sqlite3* db)
	{
		content_source source;
		source.m_db = db;
		return source;
	}

	content_source content_source::borrow(schemata::driver::Connection& connection)
	{
		content_source source;
		source.m_connection = &connection;
		return source;
	}

	content_source::operator bool() const
	{
		return m_db != nullptr || m_connection != nullptr;
	}

	std::unique_ptr<content_statement> content_source::prepare(const char* sql)
	{
		m_error.clear();
		if (m_db != nullptr)
		{
			sqlite3_stmt* statement = nullptr;
			if (sqlite3_prepare_v2(m_db, sql, -1, &statement, nullptr) != SQLITE_OK)
			{
				sqlite3_finalize(statement);
				return nullptr;
			}
			return std::make_unique<sqlite_statement>(statement);
		}
		if (m_connection != nullptr)
		{
			try
			{
				return std::make_unique<schemata_statement>(m_connection->prepare(sql));
			}
			catch (const std::exception& failure)
			{
				m_error = failure.what();
				return nullptr;
			}
		}
		m_error = "no database";
		return nullptr;
	}

	const char* content_source::last_error() const
	{
		return m_db != nullptr ? sqlite3_errmsg(m_db) : m_error.c_str();
	}

	void content_source::close()
	{
		if (m_db != nullptr)
		{
			sqlite3_close(m_db);
			m_db = nullptr;
		}
		m_connection = nullptr;
	}

} // namespace hb::server::db
