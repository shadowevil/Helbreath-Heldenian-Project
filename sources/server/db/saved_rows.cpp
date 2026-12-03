#include "saved_rows.h"

#include "../refusal_log.h"
#include "log.h"

#include <algorithm>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace hb::server::db
{
	namespace saved_rows_detail
	{
		// Rows per statement: larger statements were not faster (measured), and fixed sizes keep every text in the statement cache
		constexpr std::array<std::size_t, 3> batch_sizes{32, 8, 1};

		struct table_description
		{
			std::string_view name;
			std::string_view slot_column;
			std::vector<std::string_view> columns;
		};

		/// <summary>The statements of one table, built once.</summary>
		struct table_sql
		{
			std::string_view name;
			std::size_t width = 0; // the slot and the columns
			std::string select;
			std::string clear;
			std::array<std::string, batch_sizes.size()> upsert;
			std::array<std::string, batch_sizes.size()> erase;
		};

		using row_view = std::span<const std::int64_t>;

		/// <summary>In the order of character_table.</summary>
		static std::array<table_description, character_table::count> describe_tables()
		{
			std::vector<std::string_view> bank_columns = {"item_id", "count", "touch_effect_type", "touch_effect_value1", "touch_effect_value2",
				"touch_effect_value3", "item_color", "spec_effect_value1", "spec_effect_value2", "spec_effect_value3", "cur_durability", "custom_made",
				"prefix_type", "prefix_value", "secondary_type", "secondary_value", "enchant_bonus"};
			std::vector<std::string_view> item_columns = bank_columns;
			item_columns.insert(item_columns.end(), {"pos_x", "pos_y", "is_equipped"});
			return {{
				{"character_items", "slot", std::move(item_columns)},
				{"character_bank_items", "slot", std::move(bank_columns)},
				{"character_item_positions", "slot", {"pos_x", "pos_y"}},
				{"character_item_equips", "slot", {"is_equipped"}},
				{"character_magic_mastery", "magic_index", {"mastery_value"}},
				{"character_skill_mastery", "skill_index", {"mastery_value"}},
				{"character_skill_ssn", "skill_index", {"ssn_value"}},
			}};
		}

		static std::string joined(std::size_t count, std::string_view text)
		{
			std::string list;
			for (std::size_t i = 0; i < count; ++i)
			{
				list += i > 0 ? "," : "";
				list += text;
			}
			return list;
		}

		static table_sql build_sql(const table_description& table)
		{
			std::string columns(table.slot_column);
			std::string assignments;
			for (const std::string_view column : table.columns)
			{
				columns += std::format(",{}", column);
				assignments += std::format("{}{}=excluded.{}", assignments.empty() ? "" : ",", column, column);
			}
			table_sql sql;
			sql.name = table.name;
			sql.width = table.columns.size() + 1;
			sql.select = std::format("SELECT {}, character_name FROM {} WHERE character_name = ? COLLATE NOCASE ORDER BY {}", columns, table.name, table.slot_column);
			sql.clear = std::format("DELETE FROM {} WHERE character_name = ? COLLATE NOCASE", table.name);
			const std::string row = std::format("(?1,{})", joined(sql.width, "?"));
			for (std::size_t i = 0; i < batch_sizes.size(); ++i)
			{
				sql.upsert[i] = std::format("INSERT INTO {}(character_name,{}) VALUES{} ON CONFLICT(character_name,{}) DO UPDATE SET {}",
					table.name, columns, joined(batch_sizes[i], row), table.slot_column, assignments);
				sql.erase[i] = std::format("DELETE FROM {} WHERE character_name = ? COLLATE NOCASE AND {} IN ({})",
					table.name, table.slot_column, joined(batch_sizes[i], "?"));
			}
			return sql;
		}

		static const table_sql& sql_of(std::size_t table)
		{
			static const std::array<table_sql, character_table::count> all = [] {
				std::array<table_sql, character_table::count> built;
				const std::array<table_description, character_table::count> tables = describe_tables();
				std::transform(tables.begin(), tables.end(), built.begin(), build_sql);
				return built;
			}();
			return all[table];
		}

		static bool failed(const player_db& db, const table_sql& sql, std::string_view step)
		{
			hb::logger::error("SQLite: save snapshot failed at {} of {}: {}", step, sql.name, db.last_error());
			return false;
		}

		/// <summary>The rows as views, in order of their slots; `unique` is false when a slot comes twice.</summary>
		static std::vector<row_view> sorted_rows(const row_cells& cells, std::size_t width, bool& unique)
		{
			std::vector<row_view> rows;
			rows.reserve(cells.size() / width);
			for (std::size_t at = 0; at + width <= cells.size(); at += width)
			{
				rows.emplace_back(cells.data() + at, width);
			}
			const auto before = [](row_view a, row_view b) { return a.front() < b.front(); };
			if (!std::is_sorted(rows.begin(), rows.end(), before))
			{
				std::stable_sort(rows.begin(), rows.end(), before);
			}
			unique = std::adjacent_find(rows.begin(), rows.end(), [](row_view a, row_view b) { return a.front() == b.front(); }) == rows.end();
			return rows;
		}

		/// <summary>The outcome of a step of a save. A mismatch is a statement that worked on other rows than the remembered ones.</summary>
		enum class outcome
		{
			done,
			failed,
			mismatch,
		};

		/// <summary>Reads every stored row, whatever its slot. `regular` is false when one cannot be compared or kept: a cell that is no integer, or another spelling of the name.</summary>
		static bool read_rows(player_db& db, const table_sql& sql, std::string_view character, row_cells& cells, bool& regular)
		{
			cells.clear();
			regular = true;
			const std::unique_ptr<player_stmt> stmt = db.prepare(sql.select);
			if (!stmt || stmt->bind_text(1, character) != player_ok)
			{
				return failed(db, sql, "reading");
			}
			int result = stmt->step();
			for (; result == player_row; result = stmt->step())
			{
				regular = regular && stmt->column_string(static_cast<int>(sql.width)) == character;
				for (std::size_t column = 0; column < sql.width; ++column)
				{
					regular = regular && stmt->is_integer(static_cast<int>(column));
					cells.push_back(stmt->column_int64(static_cast<int>(column)));
				}
			}
			return result == player_done || failed(db, sql, "reading");
		}

		/// <summary>Runs one statement over `rows`: the character, then the cells each row gives. It has to work on exactly those rows.</summary>
		static outcome run(player_db& db, const std::string& text, std::string_view character, std::span<const row_view> rows, std::size_t cells_per_row)
		{
			const std::unique_ptr<player_stmt> stmt = db.prepare(text);
			if (!stmt || stmt->bind_text(1, character) != player_ok)
			{
				return outcome::failed;
			}
			int index = 2;
			for (const row_view row : rows)
			{
				for (const std::int64_t cell : row.first(cells_per_row))
				{
					if (stmt->bind_int64(index++, cell) != player_ok)
					{
						return outcome::failed;
					}
				}
			}
			if (stmt->step() != player_done)
			{
				return outcome::failed;
			}
			return static_cast<std::size_t>(db.changes()) == rows.size() ? outcome::done : outcome::mismatch;
		}

		/// <summary>Runs the statements over all rows, the largest batches first; ends at the first that is not done.</summary>
		static outcome run_batches(player_db& db, const std::array<std::string, batch_sizes.size()>& texts, std::string_view character, std::span<const row_view> rows, std::size_t cells_per_row)
		{
			for (std::size_t i = 0; i < batch_sizes.size(); ++i)
			{
				while (rows.size() >= batch_sizes[i])
				{
					if (const outcome result = run(db, texts[i], character, rows.first(batch_sizes[i]), cells_per_row); result != outcome::done)
					{
						return result;
					}
					rows = rows.subspan(batch_sizes[i]);
				}
			}
			return outcome::done;
		}

		struct row_changes
		{
			std::vector<row_view> upserts;
			std::vector<row_view> deletes;
		};

		/// <summary>Both lists in order of their slots.</summary>
		static row_changes compare(const std::vector<row_view>& stored, const std::vector<row_view>& now)
		{
			row_changes changes;
			auto old_row = stored.begin();
			for (const row_view row : now)
			{
				for (; old_row != stored.end() && old_row->front() < row.front(); ++old_row)
				{
					changes.deletes.push_back(*old_row);
				}
				const bool is_there = old_row != stored.end() && old_row->front() == row.front();
				if (!is_there || !std::equal(row.begin(), row.end(), old_row->begin(), old_row->end()))
				{
					changes.upserts.push_back(row);
				}
				if (is_there)
				{
					++old_row;
				}
			}
			changes.deletes.insert(changes.deletes.end(), old_row, stored.end());
			return changes;
		}

		static outcome write_table(player_db& db, const table_sql& sql, std::string_view character, const row_cells& stored, const row_cells& now)
		{
			bool unique = true;
			const std::vector<row_view> rows = sorted_rows(now, sql.width, unique);
			if (!unique)
			{
				// ON CONFLICT would keep one of them and lose the other
				db.fail_own_data("two rows of one slot");
				failed(db, sql, "comparing");
				return outcome::failed;
			}
			const row_changes changes = compare(sorted_rows(stored, sql.width, unique), rows);
			outcome result = run_batches(db, sql.erase, character, changes.deletes, 1);
			if (result == outcome::done)
			{
				result = run_batches(db, sql.upsert, character, changes.upserts, sql.width);
			}
			if (result == outcome::failed)
			{
				failed(db, sql, "writing");
			}
			return result;
		}

		/// <summary>The stored rows of one table as they are read. What cannot be compared is deleted, so the table is written anew.</summary>
		static bool read_stored(player_db& db, const table_sql& sql, std::string_view character, row_cells& stored)
		{
			bool regular = true;
			if (!read_rows(db, sql, character, stored, regular))
			{
				return false;
			}
			if (regular)
			{
				return true;
			}
			hb::logger::warn("SQLite: {} of '{}' holds a value that is no number or another spelling of the name, its rows are written anew", sql.name, hb::server::escape_log_text(character));
			stored.clear();
			return run(db, sql.clear, character, {}, 0) != outcome::failed || failed(db, sql, "clearing");
		}
	} // namespace saved_rows_detail

	using namespace saved_rows_detail;

	std::size_t row_width(character_table::type table)
	{
		return sql_of(table).width;
	}

	/// <summary>Writes all tables against `remembered`, or, without it, against what is read; `expected` is what the read should find.</summary>
	static outcome write_tables(player_db& db, std::string_view character, const character_rows& now, const character_rows* remembered, const character_rows* expected)
	{
		for (std::size_t table = 0; table < character_table::count; ++table)
		{
			const table_sql& sql = sql_of(table);
			row_cells read;
			if (remembered == nullptr && !read_stored(db, sql, character, read))
			{
				return outcome::failed;
			}
			if (expected != nullptr && read != (*expected)[table])
			{
				hb::logger::warn("SQLite: the remembered rows of {} of '{}' were not the stored ones, healed", sql.name, hb::server::escape_log_text(character));
			}
			const outcome result = write_table(db, sql, character, remembered != nullptr ? (*remembered)[table] : read, now[table]);
			if (result != outcome::done)
			{
				return result;
			}
		}
		return outcome::done;
	}

	bool saved_rows::write(player_db& db, std::string_view character, character_rows rows)
	{
		// Unknown before the first statement: only note_ended() makes it known again
		drop_pending();
		const character_rows remembered = std::exchange(m_stored, {});
		const bool is_known = std::exchange(m_is_known, false);
		const bool verify = std::exchange(m_verify, false);
		const std::optional<rows_version> version = db.current_rows_version();
		if (!version)
		{
			hb::logger::error("SQLite: save snapshot failed at the data version: {}", db.last_error());
			return false;
		}
		const bool is_trusted = is_known && *version == m_version;
		outcome result = write_tables(db, character, rows, is_trusted && !verify ? &remembered : nullptr, is_trusted && verify ? &remembered : nullptr);
		if (result == outcome::mismatch)
		{
			// The transaction is whole, only other rows than expected were there: what is stored now is read and compared
			hb::logger::warn("SQLite: the remembered rows of '{}' were not the stored ones, read again", hb::server::escape_log_text(character));
			result = write_tables(db, character, rows, nullptr, nullptr);
		}
		if (result == outcome::mismatch)
		{
			db.fail_own_data("a statement changed other rows than it named");
			hb::logger::error("SQLite: save snapshot of '{}' failed: {}", hb::server::escape_log_text(character), db.last_error());
		}
		if (result != outcome::done)
		{
			return false;
		}
		m_pending = std::move(rows);
		m_pending_version = *version;
		m_pending_transaction = db.transaction();
		return true;
	}

	void saved_rows::note_ended(const player_db& db)
	{
		if (m_pending_transaction != 0 && m_pending_transaction == db.committed_transaction())
		{
			m_stored = std::move(m_pending);
			m_version = m_pending_version;
			m_is_known = true;
		}
		drop_pending();
	}

	void saved_rows::drop_pending()
	{
		m_pending = {};
		m_pending_transaction = 0;
	}

	void saved_rows::verify_next()
	{
		m_verify = true;
	}
} // namespace hb::server::db
