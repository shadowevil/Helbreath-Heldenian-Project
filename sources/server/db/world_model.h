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
	// The world database's structure as code (d-044 item 1): the static content today's gamedata.db and mapinfo.db
	// hold, with the same table and column names so the existing loaders read it unchanged. Not in it: formulas
	// (external files, d-044 amendment), the operator tables admins / admin_command_permissions / banned_list
	// (player.db, HH-0146), event_schedule (server.json, HH-0145) and the old meta table. Its rows come from the seed
	// migrations in sources/database/world/data/ (build_world_seed.py).
	[[nodiscard]] const schemata::Model& world_model();

	// The one-row table naming the channel (DEV, TEST, PROD) that created a database, so a server never adopts
	// another channel's file.
	inline constexpr std::string_view environment_table = "database_environment";
	inline constexpr std::int64_t environment_row_id = 1;

	// That table's definition, for every model that carries the stamp (all four databases).
	[[nodiscard]] schemata::Table environment_stamp_table();

} // namespace hb::server::db
