// bot_world_db.cpp: reads map_teleport_locations and maps from world.db, read-only.

#include "bot_world_db.h"
#include "bot_log_channels.h"
#include "log.h"
#include "sqlite3.h"
#include <memory>
#include <set>

namespace hb::bot_host
{

struct sqlite_closer
{
	void operator()(sqlite3* db) const { sqlite3_close(db); }
};

struct statement_finalizer
{
	void operator()(sqlite3_stmt* statement) const { sqlite3_finalize(statement); }
};

using sqlite_handle = std::unique_ptr<sqlite3, sqlite_closer>;
using statement_handle = std::unique_ptr<sqlite3_stmt, statement_finalizer>;

/// <summary>A text column as a std::string; empty for NULL.</summary>
static std::string column_text(sqlite3_stmt* statement, int column)
{
	const unsigned char* text = sqlite3_column_text(statement, column);
	return text ? std::string(reinterpret_cast<const char*>(text)) : std::string();
}

/// <summary>Runs a query and calls on_row for each row; false (logged) when it cannot be prepared or fails part way.</summary>
template <typename row_handler>
static bool for_each_row(sqlite3* db, const char* sql, row_handler&& on_row)
{
	sqlite3_stmt* raw = nullptr;
	if (sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) != SQLITE_OK)
	{
		hb::logger::error("world.db: cannot prepare a query ({})", sqlite3_errmsg(db));
		return false;
	}
	const statement_handle statement(raw);
	int result = SQLITE_ROW;
	while ((result = sqlite3_step(statement.get())) == SQLITE_ROW)
	{
		on_row(statement.get());
	}
	if (result != SQLITE_DONE)
	{
		hb::logger::error("world.db: a query failed ({})", sqlite3_errmsg(db));
		return false;
	}
	return true;
}

std::optional<world_data> world_data::load(const std::filesystem::path& file)
{
	sqlite3* raw = nullptr;
	const int opened = sqlite3_open_v2(file.string().c_str(), &raw, SQLITE_OPEN_READONLY, nullptr);
	const sqlite_handle db(raw);
	if (opened != SQLITE_OK)
	{
		hb::logger::error("Cannot open {} read-only ({})", file.string(), raw ? sqlite3_errmsg(raw) : "out of memory");
		return std::nullopt;
	}

	world_data data;
	const bool teleports_read = for_each_row(db.get(),
		"SELECT map_name, src_x, src_y, dest_map_name, dest_x, dest_y FROM map_teleport_locations ORDER BY map_name, teleport_index",
		[&data](sqlite3_stmt* row)
		{
			teleport_row entry;
			entry.src = {sqlite3_column_int(row, 1), sqlite3_column_int(row, 2)};
			entry.dest_map = lowercase_map_name(column_text(row, 3));
			entry.dest = {sqlite3_column_int(row, 4), sqlite3_column_int(row, 5)};
			data.m_teleports[lowercase_map_name(column_text(row, 0))].push_back(std::move(entry));
		});
	const bool maps_read = for_each_row(db.get(),
		"SELECT map_name, location_name, level_limit, upper_level_limit, random_mob_generator_enabled FROM maps",
		[&data](sqlite3_stmt* row)
		{
			map_info info;
			info.location = lowercase_map_name(column_text(row, 1));
			info.level_limit = sqlite3_column_int(row, 2);
			info.upper_level_limit = sqlite3_column_int(row, 3);
			info.random_mobs = sqlite3_column_int(row, 4) != 0;
			data.m_maps[lowercase_map_name(column_text(row, 0))] = std::move(info);
		});
	if (!teleports_read || !maps_read) return std::nullopt;

	std::size_t rows = 0;
	for (const auto& [map, entries] : data.m_teleports) rows += entries.size();
	hb::logger::log("Read {}: {} maps, {} teleport rows", file.string(), data.m_maps.size(), rows);
	return data;
}

const std::vector<teleport_row>& world_data::teleports_from(std::string_view map) const
{
	static const std::vector<teleport_row> none;
	const auto found = m_teleports.find(lowercase_map_name(map));
	return found != m_teleports.end() ? found->second : none;
}

std::vector<tile_pos> world_data::door_tiles(std::string_view map, std::string_view dest_map) const
{
	// A source tile with several rows teleports to one of them at random (map.cpp search_teleport_dest): a tile counts
	// only when every row on it leads to dest_map
	const std::string dest = lowercase_map_name(dest_map);
	const auto& rows = teleports_from(map);
	std::set<std::pair<int, int>> leads_there;
	std::set<std::pair<int, int>> leads_elsewhere;
	for (const auto& row : rows)
	{
		(row.dest_map == dest ? leads_there : leads_elsewhere).insert({row.src.x, row.src.y});
	}
	std::vector<tile_pos> tiles;
	for (const auto& [x, y] : leads_there)
	{
		if (!leads_elsewhere.contains({x, y})) tiles.push_back({x, y});
	}
	return tiles;
}

const map_info* world_data::find_map(std::string_view map) const
{
	const auto found = m_maps.find(lowercase_map_name(map));
	return found != m_maps.end() ? &found->second : nullptr;
}

} // namespace hb::bot_host
