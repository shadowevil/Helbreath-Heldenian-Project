// bot_pvp.cpp: the PvP rules, odds, lines and grudges. Notes: bot_pvp.h.

#include "bot_pvp.h"
#include "bot_game_data.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace hb::bot_host
{

constexpr double min_hp_share = 0.05;
constexpr double forget_below = 0.05;

std::string_view pvp_verdict_name(pvp_verdict::type verdict)
{
	switch (verdict)
	{
	case pvp_verdict::refused:       return "refused";
	case pvp_verdict::lawful:        return "lawful";
	case pvp_verdict::crime:         return "a crime";
	}
	return "unknown";
}

bool in_no_attack(const map_info& map, tile_pos tile)
{
	return std::any_of(map.no_attack.begin(), map.no_attack.end(), [tile](const no_attack_area& area)
	{
		if (area.y == -10) return true;
		return area.y > 0 && tile.x >= area.x && tile.x <= area.x + area.width && tile.y >= area.y && tile.y <= area.y + area.height;
	});
}

bool in_own_town(const map_info& map, const pvp_fighter& player)
{
	if (player.side == "none") return map.location == "aresden" || map.location == "elvine";
	return map.location == player.side;
}

pvp_verdict::type pvp_verdict_of(const pvp_fighter& attacker, const pvp_fighter& target, const map_info* map, bool same_party)
{
	if (!map || !map->attack_enabled || in_no_attack(*map, attacker.tile) || in_no_attack(*map, target.tile)) return pvp_verdict::refused;
	if (same_party || target.untouchable || attacker.hunter || (target.hunter && !target.pk)) return pvp_verdict::refused;
	const bool attacker_traveller = attacker.side == "none";
	const bool target_traveller = target.side == "none";
	if (!target.pk)
	{
		if (attacker_traveller) return pvp_verdict::refused;
		if ((target_traveller || target.side == attacker.side) && in_own_town(*map, target)) return pvp_verdict::refused;
	}
	if (map->fight_zone || map->map_type == 1 || target.pk) return pvp_verdict::lawful;
	if (!attacker_traveller && !target_traveller && target.side != attacker.side) return pvp_verdict::lawful;
	return pvp_verdict::crime;
}

bool verdict_accepted(const pvp_settings& settings, double aggression, pvp_verdict::type verdict)
{
	if (verdict == pvp_verdict::lawful) return true;
	return verdict == pvp_verdict::crime && settings.allow_crimes && aggression >= settings.crime_min_aggression;
}

bool may_start_fight(const pvp_settings& settings, double aggression, pvp_verdict::type verdict, bool target_is_bot, bool cooling)
{
	return settings.start_fights && aggression >= settings.min_aggression && !cooling && (settings.attack_bots || !target_is_bot)
		&& verdict_accepted(settings, aggression, verdict);
}

double pvp_level_readiness(const pvp_settings& settings, int level)
{
	if (level < settings.start_min_level) return 0.0;
	const int span = std::max(settings.start_full_level, settings.start_min_level) - settings.start_min_level + 1;
	return std::clamp(static_cast<double>(level - settings.start_min_level + 1) / span, 0.0, 1.0);
}

double gear_value(const game_data& data, const std::array<std::int16_t, 8>& gear)
{
	double total = 0.0;
	for (const std::int16_t id : gear)
	{
		if (const item_info* item = id > 0 ? data.item(id) : nullptr) total += std::max(item->sell_price, 0);
	}
	return total;
}

int estimate_level(const game_data& data, const std::array<std::int16_t, 8>& gear, int own_level, const map_info* map)
{
	int level = std::max(own_level, 1);
	for (const std::int16_t id : gear)
	{
		if (const item_info* item = id > 0 ? data.item(id) : nullptr) level = std::max(level, item->level_requirement);
	}
	if (map)
	{
		level = std::max(level, map->level_limit);
		if (map->upper_level_limit > 0) level = std::min(level, map->upper_level_limit);
	}
	return std::max(level, 1);
}

double estimate_hp_share(int damage_seen, int own_max_hp, int own_level, int target_level)
{
	const double max_hp = std::max(own_max_hp, 1) * static_cast<double>(std::max(target_level, 1)) / std::max(own_level, 1);
	return std::clamp(1.0 - std::max(damage_seen, 0) / max_hp, min_hp_share, 1.0);
}

double pvp_odds(const pvp_settings& settings, const pvp_strength& me, const pvp_strength& them, double wins, double losses)
{
	const auto ratio = [](double mine, double theirs, double weight) { return std::pow(mine / theirs, weight); };
	const double unit = std::max(settings.gear_price_unit, 1.0);
	return ratio(std::max(me.level, 1), std::max(them.level, 1), settings.level_weight)
		* ratio(1.0 + std::max(me.gear, 0.0) / unit, 1.0 + std::max(them.gear, 0.0) / unit, settings.gear_weight)
		* ratio(std::max(me.hp_share, min_hp_share), std::max(them.hp_share, min_hp_share), settings.hp_weight)
		* ratio(std::max(me.side_count, 1), std::max(them.side_count, 1), settings.numbers_weight)
		* ratio(1.0 + std::max(wins, 0.0), 1.0 + std::max(losses, 0.0), settings.record_weight);
}

double pvp_line(const pvp_settings& settings, double base, double aggression, double caution)
{
	return base * std::exp(settings.caution_weight * (std::clamp(caution, 0.0, 1.0) - 0.5) - settings.aggression_weight * (std::clamp(aggression, 0.0, 1.0) - 0.5));
}

double start_line(const pvp_settings& settings, double aggression, double caution, double grudge)
{
	return pvp_line(settings, settings.start_odds, aggression, caution)
		* std::exp(-settings.grudge_seek * std::max(grudge, 0.0) * 2.0 * (std::clamp(aggression, 0.0, 1.0) - 0.5));
}

double misjudged_odds(const pvp_settings& settings, double odds, const wits& mind, std::mt19937& random)
{
	return mind.slips(random) ? odds * mind.grow(settings.misjudge_mild, settings.misjudge_gross) : odds;
}

pvp_answer::type answer_of(const pvp_settings& settings, double aggression, pvp_verdict::type verdict, double odds, double line)
{
	return verdict_accepted(settings, aggression, verdict) && odds >= line ? pvp_answer::fight : pvp_answer::flee;
}

/// <summary>A count faded from one play time to another.</summary>
static double faded(double value, double from_seconds, double to_seconds, double memory_seconds)
{
	return value * std::exp(-std::max(to_seconds - from_seconds, 0.0) / std::max(memory_seconds, 1.0));
}

void fade_grudge(grudge_record& grudge, double play_seconds, double memory_seconds)
{
	grudge.attacks = faded(grudge.attacks, grudge.play_seconds, play_seconds, memory_seconds);
	grudge.kills = faded(grudge.kills, grudge.play_seconds, play_seconds, memory_seconds);
	grudge.wins = faded(grudge.wins, grudge.play_seconds, play_seconds, memory_seconds);
	grudge.play_seconds = std::max(grudge.play_seconds, play_seconds);
}

double grudge_weight(const grudge_record& grudge, double play_seconds, double memory_seconds)
{
	return faded(grudge.attacks + 2.0 * grudge.kills, grudge.play_seconds, play_seconds, memory_seconds);
}

/// <summary>Whether two character names are the same, case blind (the server's names are).</summary>
static bool same_name(std::string_view a, std::string_view b)
{
	return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y)
	{
		return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
	});
}

const grudge_record* find_grudge(const std::vector<grudge_record>& grudges, std::string_view name)
{
	const auto found = std::find_if(grudges.begin(), grudges.end(), [name](const grudge_record& grudge) { return same_name(grudge.name, name); });
	return found != grudges.end() ? &*found : nullptr;
}

grudge_record& grudge_for(std::vector<grudge_record>& grudges, std::string_view name, double play_seconds, double memory_seconds)
{
	auto found = std::find_if(grudges.begin(), grudges.end(), [name](const grudge_record& grudge) { return same_name(grudge.name, name); });
	if (found == grudges.end())
	{
		grudges.push_back({std::string(name), 0.0, 0.0, 0.0, play_seconds, 0});
		return grudges.back();
	}
	fade_grudge(*found, play_seconds, memory_seconds);
	return *found;
}

void forget_old_grudges(std::vector<grudge_record>& grudges, double play_seconds, double memory_seconds, int max_kept)
{
	std::erase_if(grudges, [&](const grudge_record& grudge)
	{
		return faded(std::max({grudge.attacks, grudge.kills, grudge.wins}), grudge.play_seconds, play_seconds, memory_seconds) < forget_below;
	});
	const std::size_t keep = static_cast<std::size_t>(std::max(max_kept, 1));
	if (grudges.size() <= keep) return;
	std::sort(grudges.begin(), grudges.end(), [](const grudge_record& a, const grudge_record& b) { return a.play_seconds > b.play_seconds; });
	grudges.resize(keep);
}

} // namespace hb::bot_host
