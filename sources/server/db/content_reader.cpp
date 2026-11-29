#include "content_reader.h"

#include <schemata/driver/driver.h>

#include <cstddef>
#include <exception>
#include <string_view>
#include <utility>

namespace hb::server::db
{
	content_statement::content_statement(std::unique_ptr<schemata::driver::Statement> statement)
		: m_statement(std::move(statement))
	{
	}

	content_statement::~content_statement() = default;

	bool content_statement::bind_text(int index, const char* value)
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

	bool content_statement::step()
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

	int content_statement::column_int(int column) const
	{
		// as sqlite3_column_int: the low 32 bits of the 64-bit value; a driver error reads as NULL
		try
		{
			return has_value(column) ? static_cast<int>(m_statement->get_int64(column)) : 0;
		}
		catch (const std::exception&)
		{
			return 0;
		}
	}

	double content_statement::column_double(int column) const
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

	const unsigned char* content_statement::column_text(int column) const
	{
		try
		{
			if (!has_value(column))
				return nullptr;
			// Sized once per row to every column, so a pointer handed out for one column stays valid while another
			// is read; a column read twice keeps its first text, as sqlite3_column_text does.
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

	/// <summary>True when the column exists and is not NULL.</summary>
	/// <remarks>Schemata throws for a column out of range; the loaders expect sqlite3's NULL answer.</remarks>
	bool content_statement::has_value(int column) const
	{
		return column >= 0 && column < m_statement->column_count() && !m_statement->is_null(column);
	}

	std::unique_ptr<content_statement> content_source::prepare(const char* sql)
	{
		if (m_connection == nullptr)
		{
			m_error = "no database";
			return nullptr;
		}
		try
		{
			return std::make_unique<content_statement>(m_connection->prepare(sql));
		}
		catch (const std::exception& failure)
		{
			m_error = failure.what();
			return nullptr;
		}
	}

} // namespace hb::server::db
