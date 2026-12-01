#pragma once

#include <cstdint>

class CGame;

namespace hb::server::player_stats
{

/// <param name="with_angelic_str">False leaves out the bonus of an angelic pendant of strength.</param>
int calc_max_load(CGame& game, int client_h, bool with_angelic_str = true);

int calc_total_weight(CGame& game, int client_h);

/// <summary>The load of a stack in 64 bits; a count too large for it comes to a fixed, huge load.</summary>
/// <tags>carry capacity, stack weight</tags>
constexpr int64_t stack_load(int unit_weight, uint64_t count)
{
	constexpr uint64_t heaviest = 1'000'000'000'000'000;
	if (unit_weight <= 0) return 0;
	if (count > heaviest / static_cast<uint64_t>(unit_weight)) return static_cast<int64_t>(heaviest);
	return static_cast<int64_t>(count * static_cast<uint64_t>(unit_weight));
}

/// <summary>Whether a sale keeps the seller within his limit, or makes him lighter (d-127).</summary>
/// <tags>carry capacity, sell</tags>
constexpr bool sale_fits_load(int64_t load, int64_t max_load, int64_t removed, int64_t added)
{
	const int64_t after = load - removed + added;
	return after <= max_load || after < load;
}

/// <summary>Whether a side of a trade may receive what it is given: nothing always, and else only within its limit,
/// what it gives away not counted (d-127).</summary>
/// <tags>carry capacity, trade</tags>
constexpr bool trade_fits_load(int64_t load, int64_t max_load, bool receives, int64_t received)
{
	return !receives || (load <= max_load && load + received <= max_load);
}

void restore_player_characteristics(CGame& game, int client_h);

int  get_max_hp(CGame& game, int client_h);

int  get_max_mp(CGame& game, int client_h);

int  get_max_sp(CGame& game, int client_h);

bool add_client_short_cut(CGame& game, int client_h);

void remove_client_short_cut(CGame& game, int client_h);

} // namespace hb::server::player_stats
