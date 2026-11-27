#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace schemata::driver
{
	class Connection;
}

namespace hb::server::db
{
	// The four server databases (d-043, plan database-schemata-sqlite.md). SQLite has no cross-schema keys, so each
	// is its own file and its own Schemata connection; references between them are checked in application code.
	enum class schema_kind
	{
		gamedata,
		player,
		world,
		logistics,
	};

	inline constexpr std::size_t schema_kind_count = 4;

	// The kind's key: "gamedata", "player", "world", "logistics" (also the default file stem).
	[[nodiscard]] std::string_view database_key(schema_kind kind);

	// One file path per kind, from server.json paths.databases.*; the default keeps the files in a db/ folder beside
	// the server, so they cannot collide with the existing gamedata.db / mapinfo.db / accounts store.
	struct database_paths
	{
		std::array<std::string, schema_kind_count> files;

		[[nodiscard]] static database_paths defaults(std::string_view directory = "db");
		[[nodiscard]] const std::string& path(schema_kind kind) const;
	};

	// Called once per database right after it opens, to create or migrate its tables. Returns false to refuse the
	// start. The server passes world_schema.h's schema_hook(); the default does nothing.
	using ensure_schema_hook = std::function<bool(schema_kind kind, schemata::driver::Connection& connection)>;

	// Owns the four connections. Opened once at server start by the main thread, closed at shutdown.
	class database_set
	{
	public:
		database_set();
		~database_set();

		database_set(const database_set&) = delete;
		database_set& operator=(const database_set&) = delete;

		// Opens all four (creating empty files and the folder when missing), then runs `ensure` on each. On any
		// failure it logs, closes whatever opened and returns false. Opening twice is refused.
		[[nodiscard]] bool open(const database_paths& paths, const ensure_schema_hook& ensure = {});
		void close();
		[[nodiscard]] bool is_open() const;

		// The connection of one kind; nullptr when the set is closed.
		[[nodiscard]] schemata::driver::Connection* connection(schema_kind kind);

	private:
		std::array<std::unique_ptr<schemata::driver::Connection>, schema_kind_count> m_connections;
	};

} // namespace hb::server::db
