#pragma once

#include "content_reader.h"

#include <string>

namespace schemata::driver
{
	class Connection;
}

namespace hb::server::db
{
	// HH-0144 transition switch: where the game config and map info stores read static content from.
	//   false  gamedata.db and mapinfo.db, as before (the default until deploy ships migrations/world/ and the
	//          Coordinator retires the old path, HH-0149)
	//   true   world.db, created and seeded by Schemata at boot (world_schema.h)
	// Either way the operator tables (admins, admin_command_permissions, banned_list) and formulas stay in gamedata.db.
	inline constexpr bool content_from_world = false;

	// Hands over database_set's world connection once its ensure has passed at boot (with world.db's path, for the
	// log lines), and takes it back (nullptr, "") before database_set closes. Main thread only.
	void set_world_content(schemata::driver::Connection* connection, std::string path);

	// That path (paths.databases.world), or empty while no connection is set.
	[[nodiscard]] const std::string& world_content_file();

	// The content loaders' source on the world connection, borrowed for one load; empty after logging when no
	// connection is set (world.db did not open or pass its ensure).
	[[nodiscard]] content_source open_world_content();

} // namespace hb::server::db
