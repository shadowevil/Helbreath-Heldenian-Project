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
	// War state in the Schemata gamedata database (paths.databases.gamedata, db/gamedata.db by default; HH-0147): one row per war, the GUID of its latest run and, for crusade and
	// heldenian, the side that won it. Before HH-0147 this was GameData/<War>GUID.txt (gamedata_schema.h seeds
	// from them once).
	enum class war_kind
	{
		crusade,
		apocalypse,
		heldenian,
	};

	inline constexpr std::string_view war_state_table = "war_state";

	// The row key: "crusade", "apocalypse", "heldenian".
	[[nodiscard]] std::string_view war_key(war_kind kind);

	struct war_record
	{
		std::uint32_t guid = 0;
		// nullopt for apocalypse, which records no winner
		std::optional<int> winner_side;
	};

	// The winner for a log line: the side, or "none".
	[[nodiscard]] std::string winner_text(const war_record& record);

	enum class write_mode
	{
		replace,
		// leave a row that is already there (the seed)
		keep_existing,
	};

	// Writes one row on that connection; false when keep_existing left a row already there. Throws on a database
	// failure.
	bool write_war_state(schemata::driver::Connection& connection, war_kind kind, const war_record& record, write_mode mode);

	// Hands over database_set's gamedata connection once its ensure has passed at boot, with its file
	// (paths.databases.gamedata) for the log lines, and takes it back (nullptr, "") before database_set closes. Main
	// thread only, as are the two calls below.
	void set_gamedata_connection(schemata::driver::Connection* connection, std::string path);

	// The stored row; nullopt when there is none, or after logging when the read fails.
	[[nodiscard]] std::optional<war_record> load_war_state(war_kind kind);

	// Replaces the row; false after logging on a failure (the war goes on, the state is lost at the next restart).
	bool save_war_state(war_kind kind, const war_record& record);

} // namespace hb::server::db
