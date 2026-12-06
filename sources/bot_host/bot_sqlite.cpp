// bot_sqlite.cpp: the read-only SQLite helpers. Notes: bot_sqlite.h.

#include "bot_sqlite.h"

namespace hb::bot_host
{

sqlite_handle open_read_only(const std::filesystem::path& file)
{
	sqlite3* raw = nullptr;
	const int opened = sqlite3_open_v2(file.string().c_str(), &raw, SQLITE_OPEN_READONLY, nullptr);
	sqlite_handle db(raw);
	if (opened != SQLITE_OK)
	{
		hb::logger::error("Cannot open {} read-only ({})", file.string(), raw ? sqlite3_errmsg(raw) : "out of memory");
		return nullptr;
	}
	return db;
}

std::string column_text(sqlite3_stmt* statement, int column)
{
	const unsigned char* text = sqlite3_column_text(statement, column);
	return text ? std::string(reinterpret_cast<const char*>(text)) : std::string();
}

} // namespace hb::bot_host
