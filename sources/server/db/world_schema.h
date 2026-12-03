#pragma once

#include "database_set.h"

#include <filesystem>
#include <string_view>

namespace schemata
{
	class Model;
}

namespace hb::server::db
{
	// Where a server finds the data migrations of each database: <root>/<kind>/, relative to the working directory
	// (as gamedata.db), holding the numbered .sql files of sources/database/<kind>/data/ that deploy
	// copies there (world: the seed 0001 that build_world_seed.py writes).
	inline constexpr std::string_view migrations_root = "migrations";

	[[nodiscard]] std::filesystem::path migrations_dir(const std::filesystem::path& root, schema_kind kind);

	/// <summary>Checks the channel stamp shared by every ensured database; true for a matching stamp or none yet, false after logging when another channel stamped the file.</summary>
	/// <tags>channel, database</tags>
	/// <remarks>The stamp table is defined in world_model.h (environment_table).</remarks>
	[[nodiscard]] bool channel_matches(schemata::driver::Connection& connection, schema_kind kind);

	/// <summary>Gives a new file this build's channel once the stamp table exists; a stamped file is left as it is.</summary>
	/// <tags>channel, database</tags>
	void stamp_channel(schemata::driver::Connection& connection);

	/// <summary>Ensures a database with no migrations (gamedata, logistics): refuses another channel's file, brings it in line with the model (additive only), stamps a new file and logs the result.</summary>
	/// <tags>database</tags>
	/// <remarks>Throws on a refused schema change; false after logging on a channel mismatch.</remarks>
	[[nodiscard]] bool ensure_model(schemata::driver::Connection& connection, schema_kind kind, const schemata::Model& model);

	/// <summary>Brings world.db in line with world_model() and runs its migrations once each; false after logging.</summary>
	/// <tags>world db, migration</tags>
	/// <remarks>Uses Schemata's migrate_and_ensure: tables first, then the seed, then the foreign keys the seed was waiting for. A file stamped by another channel is refused before anything is written, destructive schema changes are refused, and a missing migrations folder is refused because game content exists only here.</remarks>
	[[nodiscard]] bool ensure_world(schemata::driver::Connection& connection, const std::filesystem::path& migrations);

	/// <summary>Returns the database_set hook that ensures each database: world from <root>/world/, gamedata from its model (seeded from the war files), logistics and player from theirs.</summary>
	/// <tags>database, startup</tags>
	[[nodiscard]] ensure_schema_hook schema_hook(std::filesystem::path root = std::filesystem::path(migrations_root));

} // namespace hb::server::db
