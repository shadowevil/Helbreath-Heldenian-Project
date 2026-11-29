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
	/// <summary>The four server databases, each its own file and its own Schemata connection.</summary>
	/// <tags>sqlite, gamedata, player, world, logistics</tags>
	/// <remarks>d-043, plan database-schemata-sqlite.md. SQLite has no cross-schema keys, so references between the databases are checked in application code.</remarks>
	enum class schema_kind
	{
		gamedata,
		player,
		world,
		logistics,
	};

	inline constexpr std::size_t schema_kind_count = 4;

	/// <summary>Returns the kind's key: gamedata, player, world or logistics (also the default file stem).</summary>
	[[nodiscard]] std::string_view database_key(schema_kind kind);

	/// <summary>One file path per kind, from server.json paths.databases.*.</summary>
	/// <remarks>The default keeps the files in a db/ folder beside the server, so they cannot collide with the existing gamedata.db / mapinfo.db / accounts store.</remarks>
	struct database_paths
	{
		std::array<std::string, schema_kind_count> files;

		[[nodiscard]] static database_paths defaults(std::string_view directory = "db");
		[[nodiscard]] const std::string& path(schema_kind kind) const;
	};

	/// <summary>Called once per database right after it opens, to create or migrate its tables.</summary>
	/// <returns>False to refuse the start.</returns>
	/// <remarks>The server passes world_schema.h's schema_hook(); the default does nothing.</remarks>
	using ensure_schema_hook = std::function<bool(schema_kind kind, schemata::driver::Connection& connection)>;

	/// <summary>Owns the four connections; opened once at server start by the main thread and closed at shutdown.</summary>
	class database_set
	{
	public:
		database_set();
		~database_set();

		database_set(const database_set&) = delete;
		database_set& operator=(const database_set&) = delete;

		/// <summary>Opens all four databases (creating empty files and the folder when missing), then runs ensure on each.</summary>
		/// <tags>startup</tags>
		/// <remarks>On any failure it logs, closes whatever opened and returns false. Opening twice is refused.</remarks>
		[[nodiscard]] bool open(const database_paths& paths, const ensure_schema_hook& ensure = {});
		void close();
		[[nodiscard]] bool is_open() const;

		/// <summary>Returns the connection of one kind; nullptr when the set is closed.</summary>
		[[nodiscard]] schemata::driver::Connection* connection(schema_kind kind);

	private:
		std::array<std::unique_ptr<schemata::driver::Connection>, schema_kind_count> m_connections;
	};

} // namespace hb::server::db
