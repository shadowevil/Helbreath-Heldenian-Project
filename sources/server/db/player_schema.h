#pragma once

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
	/// <summary>The structure of player.db: the accounts, their characters and everything a character owns, each account's block list, and the operator tables (admins, admin_command_permissions, banned_list).</summary>
	/// <tags>player db, accounts, characters, block list</tags>
	/// <remarks>HH-0146, d-043, d-044. It replaces the per-account accounts/NAME.db files, whose v6 tables it keeps column for column, with two changes. block_list gains its owner (account_name), since the old file was the owner. Account and character names compare without case (NOCASE), as every lookup and the global name checks already did, so the one shared file keeps one character per name and its name indexes serve those lookups. sources/database/import_player_db.py fills a server-ensured empty player.db from the old files.</remarks>
	[[nodiscard]] const schemata::Model& player_model();

	/// <summary>Brings player.db in line with player_model() (additive only); false after logging.</summary>
	/// <tags>player db, migration</tags>
	/// <remarks>Stamps a new file with this build's channel and refuses one stamped by another. A missing file is created empty: a new server starts with no accounts.</remarks>
	[[nodiscard]] bool ensure_player(schemata::driver::Connection& connection);

} // namespace hb::server::db
