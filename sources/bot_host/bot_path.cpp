// bot_path.cpp: A* and BFS for the bots. Notes: bot_path.h.

#include "bot_path.h"
#include "game/direction_helpers.h"
#include <algorithm>
#include <cstdlib>
#include <deque>
#include <limits>
#include <queue>
#include <tuple>

namespace hb::bot_host
{

namespace dir = hb::shared::direction;

void path_finder::prepare(const map_grid& grid)
{
	const std::size_t tiles = static_cast<std::size_t>(grid.size_x()) * static_cast<std::size_t>(grid.size_y());
	if (tiles != m_tiles)
	{
		m_tiles = tiles;
		m_seen.assign(tiles, 0);
		m_closed.assign(tiles, 0);
		m_cost.assign(tiles, 0);
		m_parent.assign(tiles, -1);
		m_generation = 0;
	}
	if (++m_generation == 0)
	{
		// The stamp wrapped: clear so no old stamp matches
		std::fill(m_seen.begin(), m_seen.end(), 0u);
		std::fill(m_closed.begin(), m_closed.end(), 0u);
		m_generation = 1;
	}
}

bool path_finder::open_tile(const map_grid& grid, int x, int y, const tile_filter& blocked) const
{
	return grid.walkable(x, y) && !(blocked && blocked(x, y));
}

std::optional<std::vector<tile_pos>> path_finder::find(const map_grid& grid, tile_pos start, std::span<const tile_pos> goals,
	const tile_filter& blocked, std::size_t max_expansions)
{
	std::vector<tile_pos> targets;
	for (const tile_pos goal : goals)
	{
		if (goal == start) return std::vector<tile_pos>{};
		if (open_tile(grid, goal.x, goal.y, blocked)) targets.push_back(goal);
	}
	if (targets.empty() || !grid.inside(start.x, start.y)) return std::nullopt;

	prepare(grid);
	const auto heuristic = [&targets](int x, int y)
	{
		int best = std::numeric_limits<int>::max();
		for (const tile_pos goal : targets)
		{
			best = std::min(best, std::max(std::abs(goal.x - x), std::abs(goal.y - y)));
		}
		return best;
	};
	const auto is_goal = [&targets](int x, int y)
	{
		return std::any_of(targets.begin(), targets.end(), [x, y](tile_pos goal) { return goal.x == x && goal.y == y; });
	};

	// (f, h, index): ties on f go to the node nearer the goal, which keeps the search narrow on open ground
	using node = std::tuple<int, int, std::size_t>;
	std::priority_queue<node, std::vector<node>, std::greater<node>> open;
	const std::size_t start_index = grid.index(start.x, start.y);
	m_seen[start_index] = m_generation;
	m_cost[start_index] = 0;
	m_parent[start_index] = -1;
	open.emplace(heuristic(start.x, start.y), heuristic(start.x, start.y), start_index);

	std::size_t expansions = 0;
	while (!open.empty() && expansions < max_expansions)
	{
		const std::size_t current = std::get<2>(open.top());
		open.pop();
		if (m_closed[current] == m_generation) continue;
		m_closed[current] = m_generation;
		++expansions;

		const int cx = static_cast<int>(current % static_cast<std::size_t>(grid.size_x()));
		const int cy = static_cast<int>(current / static_cast<std::size_t>(grid.size_x()));
		if (is_goal(cx, cy))
		{
			std::vector<tile_pos> steps;
			for (std::int32_t at = static_cast<std::int32_t>(current); at != static_cast<std::int32_t>(start_index); at = m_parent[at])
			{
				steps.push_back({at % grid.size_x(), at / grid.size_x()});
			}
			std::reverse(steps.begin(), steps.end());
			return steps;
		}

		for (int d = dir::north; d <= dir::northwest; ++d)
		{
			const int nx = cx + dir::OffsetX[d];
			const int ny = cy + dir::OffsetY[d];
			if (!open_tile(grid, nx, ny, blocked)) continue;
			const std::size_t next = grid.index(nx, ny);
			const int cost = m_cost[current] + 1;
			if (m_seen[next] == m_generation && m_cost[next] <= cost) continue;
			m_seen[next] = m_generation;
			m_cost[next] = cost;
			m_parent[next] = static_cast<std::int32_t>(current);
			const int h = heuristic(nx, ny);
			open.emplace(cost + h, h, next);
		}
	}
	return std::nullopt;
}

std::optional<tile_pos> path_finder::tile_at_distance(const map_grid& grid, tile_pos start, int min_steps, const tile_filter& blocked)
{
	if (!grid.inside(start.x, start.y)) return std::nullopt;
	prepare(grid);
	std::deque<std::size_t> frontier;
	const std::size_t start_index = grid.index(start.x, start.y);
	m_seen[start_index] = m_generation;
	m_cost[start_index] = 0;
	frontier.push_back(start_index);
	while (!frontier.empty())
	{
		const std::size_t current = frontier.front();
		frontier.pop_front();
		const int cx = static_cast<int>(current % static_cast<std::size_t>(grid.size_x()));
		const int cy = static_cast<int>(current / static_cast<std::size_t>(grid.size_x()));
		if (m_cost[current] >= min_steps) return tile_pos{cx, cy};
		for (int d = dir::north; d <= dir::northwest; ++d)
		{
			const int nx = cx + dir::OffsetX[d];
			const int ny = cy + dir::OffsetY[d];
			if (!open_tile(grid, nx, ny, blocked)) continue;
			const std::size_t next = grid.index(nx, ny);
			if (m_seen[next] == m_generation) continue;
			m_seen[next] = m_generation;
			m_cost[next] = m_cost[current] + 1;
			frontier.push_back(next);
		}
	}
	return std::nullopt;
}

} // namespace hb::bot_host
