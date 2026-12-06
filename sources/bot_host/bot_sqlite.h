// bot_sqlite.h: the read-only SQLite helpers the bot host reads world.db with.

#pragma once

#include "log.h"
#include "sqlite3.h"
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace hb::bot_host
{

struct sqlite_closer
{
	void operator()(sqlite3* db) const { sqlite3_close(db); }
};

struct statement_finalizer
{
	void operator()(sqlite3_stmt* statement) const { sqlite3_finalize(statement); }
};

using sqlite_handle = std::unique_ptr<sqlite3, sqlite_closer>;
using statement_handle = std::unique_ptr<sqlite3_stmt, statement_finalizer>;

/// <summary>Opens a database read-only (SQLITE_OPEN_READONLY, so the server's live WAL is honoured); nullptr, logged, on failure.</summary>
/// <tags>sqlite, read-only, world.db</tags>
sqlite_handle open_read_only(const std::filesystem::path& file);

/// <summary>A text column as a std::string; empty for NULL.</summary>
std::string column_text(sqlite3_stmt* statement, int column);

/// <summary>Runs a query and calls on_row for each row; false, with one log line naming what was read, when it cannot be prepared or
/// fails part way (a missing table among them).</summary>
/// <tags>sqlite, query</tags>
template <typename row_handler>
bool for_each_row(sqlite3* db, std::string_view what, const char* sql, row_handler&& on_row)
{
	sqlite3_stmt* raw = nullptr;
	if (sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) != SQLITE_OK)
	{
		hb::logger::error("world.db: cannot read {} ({})", what, sqlite3_errmsg(db));
		return false;
	}
	const statement_handle statement(raw);
	int result = SQLITE_ROW;
	while ((result = sqlite3_step(statement.get())) == SQLITE_ROW)
	{
		on_row(statement.get());
	}
	if (result != SQLITE_DONE)
	{
		hb::logger::error("world.db: reading {} failed ({})", what, sqlite3_errmsg(db));
		return false;
	}
	return true;
}

} // namespace hb::bot_host
