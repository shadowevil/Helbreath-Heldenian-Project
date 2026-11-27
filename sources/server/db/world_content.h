#pragma once

#include <string>

struct sqlite3;

namespace hb::server::db
{
	// HH-0144 transition switch: where the game config and map info stores read static content from.
	//   false  gamedata.db and mapinfo.db, as before (the default until deploy ships migrations/world/ and the
	//          Coordinator retires the old path, HH-0149)
	//   true   world.db, created and seeded by Schemata at boot (world_schema.h)
	// Either way the operator tables (admins, admin_command_permissions, banned_list) and formulas stay in gamedata.db.
	inline constexpr bool content_from_world = false;

	// Records world.db's path once its ensure has passed at boot; until then open_world_content() refuses.
	void set_world_content_file(std::string path);

	// That path (paths.databases.world), or empty before it is set; what the loaders name in their log lines.
	[[nodiscard]] const std::string& world_content_file();

	// A read-only handle on world.db for the content loaders, or nullptr after logging. The Schemata connection in
	// database_set stays the file's owner (schema, seed, WAL); this handle only reads the tables it built.
	[[nodiscard]] sqlite3* open_world_content();

} // namespace hb::server::db
