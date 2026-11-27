#include "world_schema.h"

#include "gamedata_schema.h"
#include "logistics_schema.h"
#include "player_schema.h"
#include "world_model.h"

#include "log.h"
#include "version.h"

#include <schemata/driver/driver.h>
#include <schemata/model/model.h>
#include <schemata/schema/manage.h>
#include <schemata/schema/migration_files.h>

#include <chrono>
#include <cstdint>
#include <exception>
#include <format>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

namespace hb::server::db
{
	bool channel_matches(schemata::driver::Connection& connection, schema_kind kind)
	{
		if (!schemata::table_exists(connection, environment_table))
		{
			return true;
		}
		const auto statement = connection.prepare(std::format("SELECT channel FROM {} WHERE id = ?", environment_table));
		statement->bind(0, environment_row_id);
		if (!statement->step())
		{
			return true;
		}
		const std::string stamped = statement->get_string(0);
		const std::string_view channel = hb::shared::version::channel_name();
		if (stamped == channel)
		{
			return true;
		}
		hb::logger::error("database: {0} was created by a {1} server, this one is {2}; give this server its own {0} file "
			"(paths.databases.{0})", database_key(kind), stamped, channel);
		return false;
	}

	void stamp_channel(schemata::driver::Connection& connection)
	{
		const auto statement = connection.prepare(std::format(
			"INSERT INTO {0} (id, channel, created_at) SELECT ?, ?, ? WHERE NOT EXISTS (SELECT 1 FROM {0} WHERE id = ?)",
			environment_table));
		const std::int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
			std::chrono::system_clock::now().time_since_epoch()).count();
		statement->bind(0, environment_row_id);
		statement->bind(1, hb::shared::version::channel_name());
		statement->bind(2, now);
		statement->bind(3, environment_row_id);
		static_cast<void>(statement->step());
	}

	bool ensure_model(schemata::driver::Connection& connection, schema_kind kind, const schemata::Model& model)
	{
		if (!channel_matches(connection, kind))
		{
			return false;
		}
		const schemata::EnsureResult result = schemata::ensure_schema(connection, model);
		stamp_channel(connection);
		hb::logger::log("database: {} schema {} ({} statement(s))", database_key(kind),
			result.skipped_by_fingerprint ? "unchanged" : "ensured", result.applied);
		return true;
	}

	std::filesystem::path migrations_dir(const std::filesystem::path& root, schema_kind kind)
	{
		return root / std::string(database_key(kind));
	}

	bool ensure_world(schemata::driver::Connection& connection, const std::filesystem::path& migrations)
	{
		try
		{
			if (!channel_matches(connection, schema_kind::world))
			{
				return false;
			}

			std::error_code ec;
			if (!std::filesystem::is_directory(migrations, ec))
			{
				hb::logger::error("database: world migrations folder {} is missing; the server cannot run without game "
					"content (deploy copies it from sources/database/world/data)", migrations.generic_string());
				return false;
			}

			schemata::DirectoryOptions directory;
			directory.default_phase = schemata::MigrationPhase::after_schema;
			const schemata::DirectoryListing listing = schemata::list_migration_directory(migrations,
				connection.dialect(), directory);
			if (listing.migrations.empty() && listing.superseded.empty())
			{
				hb::logger::error("database: world migrations folder {} has no migrations; the server cannot run without "
					"game content (deploy copies them from sources/database/world/data)", migrations.generic_string());
				return false;
			}

			schemata::StartupOptions startup;
			// every .sql file is named, in the list or as superseded by a baseline: a recorded id with no file is refused
			startup.migrate.refuse_missing = true;
			startup.migrate.known_ids = listing.superseded;
			startup.before_seed = [](schemata::driver::Connection& stamped_connection, const schemata::EnsureResult&)
			{
				stamp_channel(stamped_connection);
			};

			const schemata::StartupResult result = schemata::migrate_and_ensure(connection, listing.migrations,
				world_model(), startup);
			hb::logger::log("database: world schema {} ({} statement(s)), {} migration(s) applied",
				result.schema.skipped_by_fingerprint ? "unchanged" : "ensured", result.schema.applied,
				result.after.applied.size());
			for (const std::string& id : result.after.applied)
			{
				hb::logger::log("database: world migration {} applied", id);
			}
			return true;
		}
		catch (const std::exception& failure)
		{
			// A changed seed on a file that already ran it lands here: in DEV, stop the server and delete world.db,
			// which is static content rebuilt at the next start (build_world_seed.py).
			hb::logger::error("database: world ensure refused: {}", failure.what());
			return false;
		}
	}

	ensure_schema_hook schema_hook(std::filesystem::path root)
	{
		return [root = std::move(root)](schema_kind kind, schemata::driver::Connection& connection)
		{
			switch (kind)
			{
			case schema_kind::world: return ensure_world(connection, migrations_dir(root, kind));
			case schema_kind::gamedata: return ensure_gamedata(connection, std::filesystem::path(war_files_dir));
			case schema_kind::logistics: return ensure_logistics(connection);
			case schema_kind::player: return ensure_player(connection);
			}
			return false;
		};
	}

} // namespace hb::server::db
