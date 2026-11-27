#pragma once

#include "database_set.h"

#include <filesystem>
#include <string_view>

namespace hb::server::db
{
	// Where a server finds the data migrations of each database: <root>/<kind>/, relative to the working directory
	// (as gamedata.db and mapinfo.db), holding the numbered .sql files of sources/database/<kind>/data/ that deploy
	// copies there (world: the seed 0001 that build_world_seed.py writes).
	inline constexpr std::string_view migrations_root = "migrations";

	[[nodiscard]] std::filesystem::path migrations_dir(const std::filesystem::path& root, schema_kind kind);

	// Brings world.db in line with world_model() and runs its migrations once each (Schemata's migrate_and_ensure:
	// tables first, then the seed, then the foreign keys the seed was waiting for). A file stamped by another channel
	// is refused before anything is written; a new file is stamped with this build's channel. Destructive schema
	// changes are refused. A missing migrations folder is a warning while content_from_world is off (db/world_content.h),
	// a refusal once it is on. False after logging.
	[[nodiscard]] bool ensure_world(schemata::driver::Connection& connection, const std::filesystem::path& migrations);

	// The database_set hook: world is ensured from <root>/world/; the other kinds have no model yet and are left
	// as they are.
	[[nodiscard]] ensure_schema_hook schema_hook(std::filesystem::path root = std::filesystem::path(migrations_root));

} // namespace hb::server::db
