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
	/// <summary>The model of gamedata.db (paths.databases.gamedata), which holds runtime state the server writes as it runs; today the war state (war_state.h).</summary>
	/// <tags>war state</tags>
	/// <remarks>HH-0147, d-044. It has no migrations and no seed data: a missing file is created at the next start, empty but for the one-time import of the war files. It is not the generated gamedata.db beside the server, which the server no longer reads (its operator tables moved to player.db in HH-0146).</remarks>
	[[nodiscard]] const schemata::Model& gamedata_model();

	/// <summary>Where the server before HH-0147 kept its war state (CrusadeGUID.txt, ApocalypseGUID.txt, HeldenianGUID.txt), relative to the working directory.</summary>
	inline constexpr std::string_view war_files_dir = "GameData";

	/// <summary>The marker file written into war_files_dir once the war files are imported.</summary>
	/// <remarks>While it exists the files are never read again, even when gamedata.db is deleted (the state then starts empty). Delete it to import the files once more.</remarks>
	inline constexpr std::string_view war_files_import_marker = "war_state.imported";

	/// <summary>Brings gamedata.db in line with gamedata_model() (additive only) and imports the war files into rows not yet there; false after logging.</summary>
	/// <tags>war, crusade, apocalypse, heldenian</tags>
	/// <remarks>Stamps a new file with this build's channel and refuses one stamped by another. The import is skipped when the marker says the files were imported before.</remarks>
	[[nodiscard]] bool ensure_gamedata(schemata::driver::Connection& connection, const std::filesystem::path& war_files);

} // namespace hb::server::db
