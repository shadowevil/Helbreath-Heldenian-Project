// bot_map.h: a map's tile grid from its .amd file (read-only), and a cache of the grids the bots have needed.

#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>A tile position on a map.</summary>
struct tile_pos
{
	int x = 0;
	int y = 0;

	bool operator==(const tile_pos&) const = default;
};

/// <summary>Map names as the files and the tables keep them: lowercase (the client lowercases, map_data.cpp).</summary>
std::string lowercase_map_name(std::string_view name);

/// <summary>The static tiles of one map: what blocks a step and where the teleport tiles are.</summary>
/// <tags>map, amd, tiles, walkable</tags>
/// <remarks>The .amd layout (server map.cpp decode_map_data_file_contents): a 256-byte ASCII header naming MAPSIZEX, MAPSIZEY and
/// TILESIZE, then size_x * size_y tiles of TILESIZE bytes, row-major with x fastest. Byte 8 of a tile holds the flags: 0x80 blocked,
/// 0x40 teleport. The server refuses a step onto any tile within edge_margin of the map edge (map.cpp get_moveable).</remarks>
class map_grid
{
public:
	static constexpr int edge_margin = 20;

	/// <summary>Reads mapdata/&lt;name&gt;.amd; nullptr (logged) when it is missing or not a whole map.</summary>
	static std::unique_ptr<map_grid> load(const std::filesystem::path& file, std::string name);

	const std::string& name() const { return m_name; }
	int size_x() const { return m_size_x; }
	int size_y() const { return m_size_y; }

	bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < m_size_x && y < m_size_y; }

	/// <summary>Whether the server can ever let a player step onto the tile: inside the edge margin and not blocked terrain.</summary>
	bool walkable(int x, int y) const
	{
		return x >= edge_margin && y >= edge_margin && x < m_size_x - edge_margin && y < m_size_y - edge_margin
			&& (m_flags[index(x, y)] & blocked_flag) == 0;
	}

	bool teleport_tile(int x, int y) const { return inside(x, y) && (m_flags[index(x, y)] & teleport_flag) != 0; }

	/// <summary>Whether to can ever be walked to from from over the terrain alone (the same static region); from need not be walkable
	/// itself (a spawn tile in the edge margin), then its walkable neighbours count.</summary>
	/// <tags>map, regions, reachability</tags>
	bool statically_reachable(tile_pos from, tile_pos to) const;

	std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(m_size_x) + static_cast<std::size_t>(x); }

private:
	static constexpr std::uint8_t blocked_flag = 0x80;
	static constexpr std::uint8_t teleport_flag = 0x40;

	/// <summary>Labels every walkable tile with its 8-connected region (1, 2, ...); 0 for tiles that cannot be walked on.</summary>
	void label_regions();
	std::uint32_t region(int x, int y) const { return inside(x, y) ? m_region[index(x, y)] : 0; }

	std::string m_name;
	int m_size_x = 0;
	int m_size_y = 0;
	std::vector<std::uint8_t> m_flags;     // byte 8 of each tile
	std::vector<std::uint32_t> m_region;   // static region of each tile, from label_regions()
};

/// <summary>The maps loaded so far, each read once from the server's mapdata folder and shared by every bot.</summary>
/// <tags>map, cache</tags>
/// <remarks>Main thread only, like the sessions that use it.</remarks>
class map_cache
{
public:
	explicit map_cache(std::filesystem::path mapdata_dir) : m_dir(std::move(mapdata_dir)) {}

	/// <summary>The map's grid, loaded on first use; nullptr when its file cannot be read (tried once).</summary>
	const map_grid* get(std::string_view name);

private:
	std::filesystem::path m_dir;
	std::map<std::string, std::unique_ptr<map_grid>, std::less<>> m_maps;   // nullptr: tried and failed
};

} // namespace hb::bot_host
