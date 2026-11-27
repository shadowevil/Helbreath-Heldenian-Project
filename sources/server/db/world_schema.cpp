#include "world_schema.h"

#include "world_content.h"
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
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace hb::server::db
{
	namespace
	{
		// The channel the file was stamped with; nullopt when it has no stamp yet (a new or empty file).
		std::optional<std::string> stamped_channel(schemata::driver::Connection& connection)
		{
			if (!schemata::table_exists(connection, environment_table))
			{
				return std::nullopt;
			}
			const auto statement = connection.prepare(std::format("SELECT channel FROM {} WHERE id = ?", environment_table));
			statement->bind(0, environment_row_id);
			if (!statement->step())
			{
				return std::nullopt;
			}
			return statement->get_string(0);
		}

		// Run between the schema pass and the seed: a new file gets this build's channel.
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
	}

	std::filesystem::path migrations_dir(const std::filesystem::path& root, schema_kind kind)
	{
		return root / std::string(database_key(kind));
	}

	bool ensure_world(schemata::driver::Connection& connection, const std::filesystem::path& migrations)
	{
		const std::string_view channel = hb::shared::version::channel_name();
		try
		{
			const std::optional<std::string> stamped = stamped_channel(connection);
			if (stamped && *stamped != channel)
			{
				hb::logger::error("database: world was created by a {} server, this one is {}; give this server its own "
					"world file (paths.databases.world)", *stamped, channel);
				return false;
			}

			std::error_code ec;
			if (!std::filesystem::is_directory(migrations, ec))
			{
				// Nothing reads world.db until the content switch is on, so a missing folder must not close the other
				// three databases; with the switch on, empty world tables would be a refused start anyway.
				if constexpr (!content_from_world)
				{
					hb::logger::warn("database: world migrations folder {} is missing; world.db is left unseeded "
						"(game content still comes from gamedata.db and mapinfo.db)", migrations.generic_string());
					return true;
				}
				hb::logger::error("database: world migrations folder {} is missing; the world tables would be empty",
					migrations.generic_string());
				return false;
			}

			schemata::DirectoryOptions directory;
			directory.default_phase = schemata::MigrationPhase::after_schema;
			const schemata::DirectoryListing listing = schemata::list_migration_directory(migrations,
				connection.dialect(), directory);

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
			if (kind != schema_kind::world)
			{
				return true;
			}
			return ensure_world(connection, migrations_dir(root, kind));
		};
	}

} // namespace hb::server::db
