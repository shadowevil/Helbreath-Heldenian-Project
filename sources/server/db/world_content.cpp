#include "world_content.h"

#include "log.h"
#include "sqlite3.h"

#include <utility>

namespace hb::server::db
{
	namespace
	{
		// Set by the main thread at boot, before any loader runs; read only afterwards.
		std::string& world_file()
		{
			static std::string file;
			return file;
		}
	}

	void set_world_content_file(std::string path)
	{
		world_file() = std::move(path);
	}

	const std::string& world_content_file()
	{
		return world_file();
	}

	sqlite3* open_world_content()
	{
		const std::string& file = world_content_file();
		if (file.empty())
		{
			hb::logger::error("database: world content requested but world.db did not open and pass its ensure at boot");
			return nullptr;
		}
		sqlite3* db = nullptr;
		if (sqlite3_open_v2(file.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
		{
			hb::logger::error("database: cannot open {} for reading: {}", file,
				db != nullptr ? sqlite3_errmsg(db) : "out of memory");
			sqlite3_close(db);
			return nullptr;
		}
		sqlite3_busy_timeout(db, 1000);
		return db;
	}

} // namespace hb::server::db
