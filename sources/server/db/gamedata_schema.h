#pragma once

#include <filesystem>
#include <string_view>

namespace schemata
{
	class Model;
}

namespace schemata::driver
{
	class Connection;
}

namespace hb::server::db
{
	// gamedata.db (paths.databases.gamedata) holds runtime state the server writes as it runs (HH-0147, d-044): today
	// the war state (war_state.h). It has no migrations and no seed data: a missing file is created at the next start,
	// empty but for the one-time import of the war files below. Not the generated gamedata.db beside the server, which
	// the server no longer reads (its operator tables moved to player.db in HH-0146).
	[[nodiscard]] const schemata::Model& gamedata_model();

	// Where the server before HH-0147 kept its war state (CrusadeGUID.txt, ApocalypseGUID.txt, HeldenianGUID.txt),
	// relative to the working directory.
	inline constexpr std::string_view war_files_dir = "GameData";

	// Written into war_files_dir once the files are imported: while it exists they are never read again, even when
	// gamedata.db is deleted (the state then starts empty). Delete it to import the files once more.
	inline constexpr std::string_view war_files_import_marker = "war_state.imported";

	// Brings gamedata.db in line with gamedata_model() (additive only, as world), stamps a new file with this build's
	// channel and refuses one stamped by another, then imports the war files in war_files into rows not yet there,
	// unless the marker says they were imported before. False after logging.
	[[nodiscard]] bool ensure_gamedata(schemata::driver::Connection& connection, const std::filesystem::path& war_files);

} // namespace hb::server::db
