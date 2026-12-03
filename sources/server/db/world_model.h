#pragma once

#include <cstdint>
#include <string_view>

namespace schemata
{
	class Model;
	struct Table;
}

namespace hb::server::db
{
	/// <summary>Returns the world database's structure as code: the static content gamedata.db and mapinfo.db held, with the same table and column names so the loaders read it unchanged.</summary>
	/// <tags>world db, schema</tags>
	/// <remarks>Not in it: formulas (external files, d-044 amendment), the operator tables (player.db, HH-0146), event_schedule (server.json, HH-0145) and the old meta table. Its rows come from the seed migrations in sources/database/world/data/ (build_world_seed.py) (d-044).</remarks>
	[[nodiscard]] const schemata::Model& world_model();

	// The one-row table naming the channel (DEV, TEST, PROD) that created a database, so a server never adopts
	// another channel's file.
	inline constexpr std::string_view environment_table = "database_environment";
	inline constexpr std::int64_t environment_row_id = 1;

	/// <summary>Returns the stamp table's definition, for every model that carries the stamp (all four databases).</summary>
	[[nodiscard]] schemata::Table environment_stamp_table();

} // namespace hb::server::db
