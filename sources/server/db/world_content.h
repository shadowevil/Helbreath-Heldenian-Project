#pragma once

#include "content_reader.h"

#include <string>

namespace hb::server::db
{
	/// <summary>Hands over database_set's world connection once its ensure has passed at boot, with world.db's path for the log lines, and takes it back before database_set closes.</summary>
	/// <tags>world db, startup, game content</tags>
	/// <remarks>Main thread only.</remarks>
	void set_world_content(schemata::driver::Connection* connection, std::string path);

	/// <summary>Returns the world.db path (paths.databases.world), or empty while no connection is set.</summary>
	[[nodiscard]] const std::string& world_content_file();

	/// <summary>Opens the content loaders' source on the world connection, borrowed for one load; empty after logging when no connection is set.</summary>
	/// <remarks>Game content (items, NPCs, magic, skills, maps) is read from world.db, created and seeded by Schemata at boot (world_schema.h). The operator tables (admins, admin_command_permissions, banned_list) are in player.db and the formulas are files (d-044; formula_files.h).</remarks>
	[[nodiscard]] content_source open_world_content();

} // namespace hb::server::db
