// bot_explore.h: exploration of the present (HH-0792, IQ 6 of HH-0786, d-205): what a bot believes is about each place now (monsters,
// lethal ones, players), from its own looks, with an age and a fading weight over the rough prior; and the surprise when what it sees
// at a spot differs from what it expected there. Pure: --brain-check runs it without a server, and it draws nothing.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_map.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace hb::bot_host
{

struct hunting_spot;

/// <summary>A rectangle of tiles: x, y its top left corner.</summary>
/// <tags>explore, geometry</tags>
struct tile_rect
{
	int x = 0;
	int y = 0;
	int width = 0;
	int height = 0;

	int tiles() const { return width > 0 && height > 0 ? width * height : 0; }
	bool contains(tile_pos tile) const { return tile.x >= x && tile.y >= y && tile.x < x + width && tile.y < y + height; }
};

/// <summary>The tiles the view from self shows (in_sight: strictly inside the client's view).</summary>
tile_rect view_rect(tile_pos self);
/// <summary>The tiles a and b share.</summary>
int overlap_tiles(const tile_rect& a, const tile_rect& b);
/// <summary>A spot's rectangle grown by radius tiles on every side: the tiles within radius of it (hunt.crowd_radius_tiles).</summary>
tile_rect spot_area(const hunting_spot& spot, int radius);

/// <summary>One thing a look showed: a monster (exp and HP), lethal or not, or a player, hostile or not.</summary>
/// <tags>explore, belief</tags>
struct place_sight
{
	tile_pos tile;
	bool player = false;
	bool lethal = false;     // a monster the threat memory would mark lethal
	bool hostile = false;    // a player of the other side, or a criminal
};

/// <summary>Counts of what is about a place: monsters (lethal ones included), the lethal ones, players, the hostile ones.</summary>
/// <tags>explore, belief</tags>
struct place_counts
{
	double monsters = 0.0;
	double lethal = 0.0;
	double players = 0.0;
	double hostile = 0.0;
};

/// <summary>What the bot believes of one cell (explore.cell_tiles square) of a map: what its last telling look showed there, a tile of the
/// part it showed, and how much of the cell that was. A monster's and a player's weight fade apart (their half-lives).</summary>
/// <tags>explore, belief</tags>
struct place_belief
{
	bot_time looked_ms = 0;
	double coverage = 0.0;      // the share of the cell the look showed
	place_counts per_tile;      // a tile of the part looked at
};

/// <summary>A look's weight now: coverage halved every half_life_seconds since looked_ms.</summary>
/// <tags>explore, belief</tags>
double belief_weight(double coverage, bot_time looked_ms, bot_time now, int half_life_seconds);

/// <summary>What the bot expects about an area now: each cell's belief at its weight, the prior for the rest.</summary>
/// <tags>explore, belief</tags>
struct place_expectation
{
	place_counts counts;
	double monster_confidence = 0.0;   // the area's tiles under a monster look, by weight (0: the prior alone)
	double player_confidence = 0.0;
	double age_seconds = 0.0;          // of the looks behind it, by weight; 0 with none
	bool looked = false;               // a look with any weight is behind it
};

/// <summary>The prior of a spot (the rough knowledge, d-205): its monsters (a random cell's max_mobs, else its mix's counts) and of them
/// the kinds lethal says would kill the bot.</summary>
/// <tags>explore, prior, spots</tags>
place_counts spot_prior(const hunting_spot& spot, const std::function<bool(int config_id)>& lethal);

/// <summary>The bot's beliefs about the places it looked at (HH-0792), per map, kept through doors, escapes and hunts. Owned by the brain;
/// draws nothing.</summary>
/// <tags>explore, belief</tags>
class place_beliefs
{
public:
	/// <summary>One look from self on map at now: each cell the view shows takes what sights shows in its part, when that part is at
	/// least as much of the cell as its belief still weighs (a thin edge strip as the bot walks off tells less than what it saw, and is
	/// passed over). A look that shows nothing in a part is evidence too. Past rules.max_beliefs the forgotten beliefs go, then the
	/// least confident.</summary>
	void look(std::string_view map, tile_pos self, const std::vector<place_sight>& sights, const explore_settings& rules, bot_time now);
	/// <summary>What it expects about area on map now: per cell the area covers, its belief at its weight and the prior (spread evenly
	/// over the area) for the rest.</summary>
	place_expectation expect(std::string_view map, const tile_rect& area, const place_counts& prior, const explore_settings& rules, bot_time now) const;
	/// <summary>The belief of the cell at (cell_x, cell_y) on map, or nullptr.</summary>
	const place_belief* find(std::string_view map, int cell_x, int cell_y) const;
	/// <summary>The beliefs kept, all maps.</summary>
	std::size_t size() const { return m_size; }

private:
	using cell_map = std::unordered_map<std::uint64_t, place_belief>;   // by cell_key
	static std::uint64_t cell_key(int cell_x, int cell_y);
	const place_belief* find_in(const cell_map* cells, int cell_x, int cell_y) const;
	void forget(const explore_settings& rules, bot_time now);

	std::map<std::string, cell_map, std::less<>> m_maps;
	std::size_t m_size = 0;
};

/// <summary>What one look from self shows of area: the counts in the part it shows, and that part's share of the area.</summary>
/// <tags>explore, surprise</tags>
struct place_present
{
	place_counts counts;
	double coverage = 0.0;
};

/// <summary>The present of area from self, as sights shows it.</summary>
place_present present_in(const tile_rect& area, tile_pos self, const std::vector<place_sight>& sights);

/// <summary>One fact the present differs on from the expectation, in the part of the area the look showed.</summary>
/// <tags>explore, surprise</tags>
struct surprise_finding
{
	std::string_view fact;   // "monsters", "lethal" or "players"
	double expected = 0.0;
	double seen = 0.0;
};

/// <summary>Where the present differs from the expectation (HH-0792), each fact against the expectation scaled to the part the look
/// showed: monsters or players differing by rules.surprise_min_count or more and by rules.surprise_threshold x the expectation (at least
/// 1); lethal monsters when more are seen than expected by the threshold (one unexpected is enough). Empty when the look showed none of
/// the area.</summary>
/// <tags>explore, surprise</tags>
std::vector<surprise_finding> surprises_of(const place_expectation& expected, const place_present& present, const explore_settings& rules);

/// <summary>Whether the crowd it finds sends it to choose again (HH-0792): the spot's crowd factor (crowd_factor, free_players, penalty)
/// for the players now (those seen, plus the expectation for the part not shown) under the factor it chose by x (1 -
/// rules.replan_value_share).</summary>
/// <tags>explore, surprise, crowd</tags>
bool crowd_replans(const place_expectation& expected, const place_present& present, int free_players, double penalty, const explore_settings& rules);

/// <summary>The thought of a look at a spot (HH-0792), reasoning from what it expected to what it sees and what it does: "at farm 40,30:
/// expected about 5 monsters, no players (its look 6 min ago, confidence 0.40); sees 1 monster, 4 players (2 hostile): 4 players work
/// it; chooses again".</summary>
/// <tags>explore, surprise, thoughts</tags>
std::string describe_present(std::string_view spot_key, const place_expectation& expected, const place_present& present,
	const std::vector<surprise_finding>& findings, bool replan);

} // namespace hb::bot_host
