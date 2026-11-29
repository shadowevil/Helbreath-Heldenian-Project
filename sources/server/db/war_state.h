#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace schemata::driver
{
	class Connection;
}

namespace hb::server::db
{
	/// <summary>The wars whose state is stored: one row per war, with the GUID of its latest run and, for crusade and heldenian, the side that won it.</summary>
	/// <tags>crusade, apocalypse, heldenian, gamedata</tags>
	/// <remarks>HH-0147. The state lives in the Schemata gamedata database (paths.databases.gamedata, db/gamedata.db by default). Before HH-0147 it was GameData/CrusadeGUID.txt and its siblings, which gamedata_schema.h imports once.</remarks>
	enum class war_kind
	{
		crusade,
		apocalypse,
		heldenian,
	};

	inline constexpr std::string_view war_state_table = "war_state";

	/// <summary>Returns the row key: crusade, apocalypse or heldenian.</summary>
	[[nodiscard]] std::string_view war_key(war_kind kind);

	struct war_record
	{
		std::uint32_t guid = 0;
		// nullopt for apocalypse, which records no winner
		std::optional<int> winner_side;
	};

	/// <summary>Returns the winner for a log line: the side, or none.</summary>
	[[nodiscard]] std::string winner_text(const war_record& record);

	enum class write_mode
	{
		replace,
		// leave a row that is already there (the seed)
		keep_existing,
	};

	/// <summary>Writes one war row on that connection; false when keep_existing left a row already there.</summary>
	/// <tags>crusade, apocalypse, heldenian</tags>
	/// <remarks>Throws on a database failure.</remarks>
	bool write_war_state(schemata::driver::Connection& connection, war_kind kind, const war_record& record, write_mode mode);

	/// <summary>Hands over database_set's gamedata connection once its ensure has passed at boot, with its file path for the log lines, and takes it back before database_set closes.</summary>
	/// <tags>startup</tags>
	/// <remarks>Main thread only, as are load_war_state and save_war_state.</remarks>
	void set_gamedata_connection(schemata::driver::Connection* connection, std::string path);

	/// <summary>Returns the stored war row; nullopt when there is none, or after logging when the read fails.</summary>
	/// <tags>crusade, heldenian, gamedata</tags>
	[[nodiscard]] std::optional<war_record> load_war_state(war_kind kind);

	/// <summary>Replaces the war row; false after logging on a failure.</summary>
	/// <tags>crusade, heldenian, gamedata</tags>
	/// <remarks>The war goes on after a failure; the state is lost at the next restart.</remarks>
	bool save_war_state(war_kind kind, const war_record& record);

} // namespace hb::server::db
