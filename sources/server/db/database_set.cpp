#include "database_set.h"

#include "log.h"

#include <schemata/sqlite.h>

#include <chrono>
#include <exception>
#include <filesystem>
#include <system_error>
#include <utility>

namespace hb::server::db
{
	/// <summary>How long a save waits for another process's lock: the wait stops the game thread (HH-0505).</summary>
	static constexpr std::chrono::milliseconds player_busy_timeout{1000};

	std::string_view database_key(schema_kind kind)
	{
		switch (kind)
		{
		case schema_kind::gamedata: return "gamedata";
		case schema_kind::player: return "player";
		case schema_kind::world: return "world";
		case schema_kind::logistics: return "logistics";
		}
		return "unknown";
	}

	database_paths database_paths::defaults(std::string_view directory)
	{
		database_paths paths;
		for (std::size_t i = 0; i < schema_kind_count; ++i)
		{
			const auto kind = static_cast<schema_kind>(i);
			std::filesystem::path file(directory);
			file /= std::string(database_key(kind)) + ".db";
			paths.files[i] = file.generic_string();
		}
		return paths;
	}

	const std::string& database_paths::path(schema_kind kind) const
	{
		return files[static_cast<std::size_t>(kind)];
	}

	database_set::database_set() = default;

	database_set::~database_set()
	{
		close();
	}

	bool database_set::is_open() const
	{
		for (const auto& connection : m_connections)
		{
			if (!connection)
			{
				return false;
			}
		}
		return true;
	}

	schemata::driver::Connection* database_set::connection(schema_kind kind)
	{
		return m_connections[static_cast<std::size_t>(kind)].get();
	}

	bool database_set::open(const database_paths& paths, const ensure_schema_hook& ensure)
	{
		if (m_connections[0])
		{
			hb::logger::error("database: open called while already open");
			return false;
		}

		for (std::size_t i = 0; i < schema_kind_count; ++i)
		{
			const auto kind = static_cast<schema_kind>(i);
			const std::string& path = paths.path(kind);
			try
			{
				const std::filesystem::path parent = std::filesystem::path(path).parent_path();
				if (!parent.empty())
				{
					std::error_code ec;
					std::filesystem::create_directories(parent, ec);
					if (ec)
					{
						hb::logger::error("database: cannot create folder {} for {}: {}", parent.generic_string(), database_key(kind), ec.message());
						close();
						return false;
					}
				}

				schemata::SqliteOptions options;
				options.path = path;
				if (kind == schema_kind::player)
				{
					options.busy_timeout = player_busy_timeout;
				}
				auto connection = schemata::sqlite(std::move(options));
				if (!connection || !connection->is_alive())
				{
					hb::logger::error("database: {} opened but is not usable ({})", database_key(kind), path);
					close();
					return false;
				}
				if (ensure && !ensure(kind, *connection))
				{
					hb::logger::error("database: ensure-schema refused {} ({})", database_key(kind), path);
					close();
					return false;
				}
				hb::logger::log("database: {} open ({}, SQLite {})", database_key(kind), path, connection->server_version());
				m_connections[i] = std::move(connection);
			}
			catch (const std::exception& failure)
			{
				hb::logger::error("database: cannot open {} ({}): {}", database_key(kind), path, failure.what());
				close();
				return false;
			}
		}
		return true;
	}

	void database_set::close()
	{
		bool any = false;
		for (auto& connection : m_connections)
		{
			if (connection)
			{
				any = true;
				connection.reset();
			}
		}
		if (any)
		{
			hb::logger::log("database: closed");
		}
	}

} // namespace hb::server::db
