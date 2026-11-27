#pragma once

#include "content_reader.h"

#include <string>

namespace hb::server::db
{
	// Game content (items, NPCs, magic, skills, maps, ...) is read from world.db, created and seeded by Schemata at
	// boot (world_schema.h). The operator tables (admins, admin_command_permissions, banned_list) stay in gamedata.db
	// and the formulas are files (d-044; formula_files.h).

	// Hands over database_set's world connection once its ensure has passed at boot (with world.db's path, for the
	// log lines), and takes it back (nullptr, "") before database_set closes. Main thread only.
	void set_world_content(schemata::driver::Connection* connection, std::string path);

	// That path (paths.databases.world), or empty while no connection is set.
	[[nodiscard]] const std::string& world_content_file();

	// The content loaders' source on the world connection, borrowed for one load; empty after logging when no
	// connection is set.
	[[nodiscard]] content_source open_world_content();

} // namespace hb::server::db
