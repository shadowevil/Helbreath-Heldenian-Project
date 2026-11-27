#pragma once

#include <schemata/model/model.h>

#include <string>
#include <utility>
#include <vector>

namespace hb::server::db
{
	// One schemata::Table, a chainable line per column. NOT NULL unless null() follows.
	class table_builder
	{
	public:
		explicit table_builder(std::string name)
		{
			m_table.name = std::move(name);
		}

		table_builder& integer(std::string name)
		{
			return add(std::move(name), schemata::ColumnType::int64);
		}

		table_builder& real(std::string name)
		{
			return add(std::move(name), schemata::ColumnType::real);
		}

		table_builder& text(std::string name)
		{
			return add(std::move(name), schemata::ColumnType::text);
		}

		table_builder& null()
		{
			last().nullable = true;
			return *this;
		}

		// Part of the primary key; on more than one column, a composite key in declaration order.
		table_builder& key()
		{
			last().primary_key = true;
			return *this;
		}

		// INTEGER PRIMARY KEY AUTOINCREMENT, as the old table had it (a lone integer key).
		table_builder& autoincrement()
		{
			last().identity = true;
			last().autoincrement = true;
			return *this;
		}

		// Raw SQL for the column default, verbatim into CREATE TABLE.
		table_builder& defaults(std::string sql)
		{
			last().default_sql = std::move(sql);
			return *this;
		}

		// Compare and sort this column under a collation alias the model maps (schemata::Model::collation).
		table_builder& collate(std::string alias)
		{
			last().collation = std::move(alias);
			return *this;
		}

		// A CHECK on this column, the expression alone.
		table_builder& check(std::string expression)
		{
			last().check = std::move(expression);
			return *this;
		}

		table_builder& references(std::string column, std::string referenced_table, std::string referenced_column,
			schemata::ReferentialAction on_delete)
		{
			schemata::ForeignKey key;
			key.columns.push_back(std::move(column));
			key.referenced_table = std::move(referenced_table);
			key.referenced_columns.push_back(std::move(referenced_column));
			key.on_delete = on_delete;
			m_table.foreign_keys.push_back(std::move(key));
			return *this;
		}

		table_builder& index(std::string name, std::vector<std::string> columns)
		{
			m_table.indexes.push_back(schemata::Index{std::move(name), std::move(columns), false});
			return *this;
		}

		[[nodiscard]] schemata::Table take()
		{
			return std::move(m_table);
		}

	private:
		table_builder& add(std::string name, schemata::ColumnType type)
		{
			schemata::Column column;
			column.name = std::move(name);
			column.type = type;
			m_table.columns.push_back(std::move(column));
			return *this;
		}

		[[nodiscard]] schemata::Column& last()
		{
			return m_table.columns.back();
		}

		schemata::Table m_table;
	};

} // namespace hb::server::db
