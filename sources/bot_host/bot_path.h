// bot_path.h: 8-neighbour A* and breadth-first search over a map grid, for the bots' walking.

#pragma once

#include "bot_map.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace hb::bot_host
{

/// <summary>Extra blocked tiles beyond the grid's terrain (players, NPCs, tiles the server just refused); empty means none.</summary>
using tile_filter = std::function<bool(int x, int y)>;

/// <summary>A* and BFS over one map at a time, reusing its search buffers between calls.</summary>
/// <tags>pathfinding, a star, walking</tags>
/// <remarks>Every step, straight or diagonal, takes the same walk time, so each costs 1 and the heuristic is the Chebyshev distance.
/// The server tests only the target tile of a step (no corner rule, action_pipeline.cpp client_motion_move_handler), so diagonals
/// pass between two blocked tiles too.</remarks>
class path_finder
{
public:
	/// <summary>The steps from start to the nearest goal, start excluded: empty when start is a goal, nullopt when no goal is reachable within max_expansions.</summary>
	/// <remarks>Goals that are not walkable, or that blocked filters out, are skipped.</remarks>
	std::optional<std::vector<tile_pos>> find(const map_grid& grid, tile_pos start, std::span<const tile_pos> goals,
		const tile_filter& blocked, std::size_t max_expansions = 60000);

	/// <summary>A walkable tile exactly min_steps steps from start (breadth first, 8 neighbours); nullopt when the reachable area is smaller.</summary>
	std::optional<tile_pos> tile_at_distance(const map_grid& grid, tile_pos start, int min_steps, const tile_filter& blocked);

private:
	void prepare(const map_grid& grid);
	bool open_tile(const map_grid& grid, int x, int y, const tile_filter& blocked) const;

	std::vector<std::uint32_t> m_seen;     // == m_generation: tile reached in this search (m_cost and m_parent valid)
	std::vector<std::uint32_t> m_closed;   // == m_generation: tile expanded in this search
	std::vector<int> m_cost;
	std::vector<std::int32_t> m_parent;
	std::uint32_t m_generation = 0;
	std::size_t m_tiles = 0;
};

} // namespace hb::bot_host
