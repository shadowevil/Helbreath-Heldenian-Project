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

	bool content_statement::bind_text(int index, std::string_view value)
	{
		try
		{
			// a default-constructed view has no data pointer and would bind NULL
			m_statement->bind(index - 1, value.data() != nullptr ? value : std::string_view(""));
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
			m_failed = true;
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
			m_failed = true;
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
			m_failed = true;
			return 0.0;
		}
	}

	std::string_view content_statement::column_string(int column) const
	{
		const std::string* cell = text_cell(column);
		return cell != nullptr ? std::string_view(*cell) : std::string_view();
	}

	bool content_statement::is_null(int column) const
	{
		try
		{
			return !has_value(column);
		}
		catch (const std::exception&)
		{
			m_failed = true;
			return true;
		}
	}

	const unsigned char* content_statement::column_text(int column) const
	{
		const std::string* cell = text_cell(column);
		return cell != nullptr ? reinterpret_cast<const unsigned char*>(cell->c_str()) : nullptr;
	}

	/// <summary>The column's cached text, nullptr for NULL or an error.</summary>
	/// <remarks>The cache is sized once per row to every column, so text handed out for one column stays valid while another is read; a column read twice keeps its first text, as sqlite3_column_text does.</remarks>
	const std::string* content_statement::text_cell(int column) const
	{
		try
		{
			if (!has_value(column))
				return nullptr;
			if (m_text.empty())
				m_text.resize(static_cast<std::size_t>(m_statement->column_count()));
			std::optional<std::string>& cell = m_text.at(static_cast<std::size_t>(column));
			if (!cell)
				cell = m_statement->get_string(column);
			return &*cell;
		}
		catch (const std::exception&)
		{
			m_failed = true;
			return nullptr;
		}
	}

	/// <summary>True when the column exists and is not NULL.</summary>
	/// <remarks>Schemata throws for a column out of range; the loaders expect sqlite3's NULL answer.</remarks>
	bool content_statement::has_value(int column) const
	{
		return column >= 0 && column < m_statement->column_count() && !m_statement->is_null(column);
	}

	bool content_source::read_snapshot(const std::function<bool()>& read)
	{
		if (m_connection == nullptr) return false;
		bool begun = false;
		try
		{
			m_connection->begin();
			begun = true;
			if (!read())
			{
				m_connection->rollback();
				return false;
			}
			m_connection->commit();
			return true;
		}
		catch (const std::exception& failure)
		{
			if (begun) m_connection->rollback();
			m_error = failure.what();
			return false;
		}
	}

	std::unique_ptr<content_statement> content_source::prepare(std::string_view sql)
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
