// bot_map.h: a map's tile grid from its .amd file (read-only), and a cache of the grids the bots have needed.

#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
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

/// <summary>A door from a map onto the same map (HH-0762: dglv2's static regions are joined only by these), from one region to another;
/// built by bot_routes region_doors.</summary>
/// <tags>routing, teleport, regions</tags>
struct region_door
{
	tile_pos src;
	std::uint32_t from = 0;   // the source tile's region
	std::uint32_t to = 0;     // the landing's region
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

	/// <summary>The static region of a walkable tile (1, 2, ...); 0 for one that cannot be walked on or lies off the map.</summary>
	/// <tags>map, regions</tags>
	std::uint32_t region_at(tile_pos tile) const { return region(tile.x, tile.y); }

	/// <summary>The regions a bot standing on tile walks into, as statically_reachable counts them: the tile's own, or for a tile that
	/// cannot be walked on (a spawn tile in the edge margin, a door's landing on a wall) those of its walkable neighbours.</summary>
	/// <tags>map, regions</tags>
	std::vector<std::uint32_t> regions_touching(tile_pos tile) const
	{
		if (const std::uint32_t own = region_at(tile)) return {own};
		std::vector<std::uint32_t> touching;
		for (int dy = -1; dy <= 1; ++dy)
		{
			for (int dx = -1; dx <= 1; ++dx)
			{
				const std::uint32_t next = region(tile.x + dx, tile.y + dy);
				if (next != 0 && std::find(touching.begin(), touching.end(), next) == touching.end()) touching.push_back(next);
			}
		}
		return touching;
	}

	std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(m_size_x) + static_cast<std::size_t>(x); }

	/// <summary>The map's doors onto itself as bot_routes region_doors last built them; nullptr before. They depend only on this map's tiles
	/// and world.db's teleport rows, both fixed for the run, so they are built once (main thread only, like map_cache).</summary>
	/// <tags>map, regions, cache</tags>
	const std::vector<region_door>* cached_region_doors() const { return m_region_doors ? &*m_region_doors : nullptr; }
	/// <summary>Keeps doors as the map's region doors and returns them.</summary>
	const std::vector<region_door>& cache_region_doors(std::vector<region_door> doors) const
	{
		m_region_doors = std::move(doors);
		return *m_region_doors;
	}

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
	mutable std::optional<std::vector<region_door>> m_region_doors;   // cache_region_doors()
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
