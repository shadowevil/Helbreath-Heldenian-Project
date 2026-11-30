#include "gamedata_schema.h"

#include "table_builder.h"
#include "war_state.h"
#include "world_model.h"
#include "world_schema.h"

#include "log.h"
#include "../string_compat.h"

#include <schemata/driver/driver.h>

#include <array>
#include <charconv>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>

namespace hb::server::db
{
	namespace gamedata_schema
	{
		schemata::Model build()
		{
			schemata::Model model;
			{
				table_builder t{std::string(war_state_table)};
				t.text("war").key().check("war IN ('crusade', 'apocalypse', 'heldenian')");
				// the uint32 GUID of the war's latest run
				t.integer("guid").check("guid BETWEEN 0 AND 4294967295");
				// the side that won it; NULL for apocalypse
				t.integer("winner_side").null();
				// Unix seconds of the last write
				t.integer("updated_at");
				model.add_table(t.take());
			}
			model.add_table(environment_stamp_table());
			return model;
		}

		/// <summary>Finds a war file in the folder, matched without case.</summary>
		/// <tags>war, import</tags>
		/// <remarks>The old server read CrusadeGUID.txt but wrote CrusadeGUID.Txt (likewise for the other wars), so on Linux the file is matched without case; when both spellings exist, the .Txt the server last wrote wins.</remarks>
		std::optional<std::filesystem::path> find_war_file(const std::filesystem::path& folder, std::string_view guid_key)
		{
			const std::string written = std::string(guid_key) + ".Txt";
			std::optional<std::filesystem::path> found;
			std::error_code ec;
			for (const auto& entry : std::filesystem::directory_iterator(folder, ec))
			{
				const std::string name = entry.path().filename().string();
				if (!entry.is_regular_file(ec) || hb_stricmp(name.c_str(), written.c_str()) != 0)
				{
					continue;
				}
				if (name == written)
				{
					return entry.path();
				}
				found = entry.path();
			}
			return found;
		}

		/// <summary>Returns the connection's main database file as SQLite opened it, for the log lines and the marker.</summary>
		std::string database_file(schemata::driver::Connection& connection)
		{
			const auto statement = connection.prepare("SELECT file FROM pragma_database_list WHERE name = 'main'");
			return statement->step() ? statement->get_string(0) : std::string("the gamedata database");
		}

		/// <summary>Returns the number after key and its equals sign; nullopt when the key or the number is missing.</summary>
		/// <tags>war, import</tags>
		/// <remarks>Reads 'HeldenianGUID = 5winner-side = 1' too, the line the old server wrote without a newline.</remarks>
		std::optional<std::int64_t> value_after(const std::string& text, std::string_view key)
		{
			std::size_t at = text.find(key);
			if (at == std::string::npos)
			{
				return std::nullopt;
			}
			at = text.find_first_not_of(" \t=", at + key.size());
			if (at == std::string::npos)
			{
				return std::nullopt;
			}
			std::int64_t value = 0;
			const auto [end, error] = std::from_chars(text.data() + at, text.data() + text.size(), value);
			if (error != std::errc{})
			{
				return std::nullopt;
			}
			return value;
		}

		/// <summary>Imports each war file found into a row not yet there, then writes the marker.</summary>
		/// <tags>war, import, crusade</tags>
		/// <remarks>Nothing is imported once the marker exists, nor when the folder is missing (a server that never ran a war).</remarks>
		void import_war_files(schemata::driver::Connection& connection, const std::filesystem::path& folder)
		{
			std::error_code ec;
			const std::filesystem::path marker = folder / war_files_import_marker;
			if (std::filesystem::exists(marker, ec) || !std::filesystem::is_directory(folder, ec))
			{
				return;
			}

			struct war_file
			{
				war_kind kind;
				std::string_view guid_key;
				// the winner when the file has no winner-side line (the game's own default); nullopt: no winner kept
				std::optional<int> missing_winner;
			};
			constexpr std::array<war_file, 3> files = {{
				{war_kind::crusade, "CrusadeGUID", 0},
				{war_kind::apocalypse, "ApocalypseGUID", std::nullopt},
				{war_kind::heldenian, "HeldenianGUID", -1},
			}};

			const std::string database = database_file(connection);
			int handled = 0;
			for (const war_file& file : files)
			{
				const std::optional<std::filesystem::path> path = find_war_file(folder, file.guid_key);
				if (!path)
				{
					continue;
				}
				std::ifstream in(*path, std::ios::binary);
				const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
				const std::optional<std::int64_t> guid = value_after(text, file.guid_key);
				// the old server wrote the uint32 with %d: -2^31 to 2^32 - 1 covers both readings of the same 32 bits
				if (!guid || *guid < -2147483648LL || *guid > 4294967295LL)
				{
					hb::logger::warn("database: {} has no {} value in the 32-bit range; not imported", path->generic_string(),
						file.guid_key);
					continue;
				}
				war_record record;
				record.guid = static_cast<std::uint32_t>(*guid);
				if (file.missing_winner)
				{
					record.winner_side = static_cast<int>(value_after(text, "winner-side").value_or(*file.missing_winner));
				}
				++handled;
				if (!write_war_state(connection, file.kind, record, write_mode::keep_existing))
				{
					hb::logger::log("database: {} war state: {} kept the existing row, file {} ignored", war_key(file.kind),
						database, path->generic_string());
					continue;
				}
				hb::logger::log("database: {} war state imported from {} into {} (GUID {}, winner {})", war_key(file.kind),
					path->generic_string(), database, record.guid, winner_text(record));
			}

			if (handled == 0)
			{
				return;
			}
			std::ofstream out(marker, std::ios::binary);
			out << "The war files in this folder were imported into " << database << " (paths.databases.gamedata, "
				"HH-0147) and are no longer read or written. It is not the generated gamedata.db beside the server.\n"
				"Delete this file to import them once more, into rows that database does not have yet.\n";
			if (!out)
			{
				hb::logger::warn("database: cannot write {}; the war files will be offered again at the next start",
					marker.generic_string());
			}
		}
	} // namespace gamedata_schema

	const schemata::Model& gamedata_model()
	{
		static const schemata::Model model = gamedata_schema::build();
		return model;
	}

	bool ensure_gamedata(schemata::driver::Connection& connection, const std::filesystem::path& war_files)
	{
		try
		{
			if (!ensure_model(connection, schema_kind::gamedata, gamedata_model()))
			{
				return false;
			}
			gamedata_schema::import_war_files(connection, war_files);
			return true;
		}
		catch (const std::exception& failure)
		{
			hb::logger::error("database: gamedata ensure refused: {}", failure.what());
			return false;
		}
	}

} // namespace hb::server::db
