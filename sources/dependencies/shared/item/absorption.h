// absorption.h: How much of a hit absorption takes away, for the server that applies it and the client that states it (d-133)

#pragma once

#include <algorithm>

namespace hb::shared::item::absorption
{

/// <summary>The most of a spell, in percent, that magic absorption takes away.</summary>
/// <tags>magic absorption, cap</tags>
constexpr int magic_cap = 80;

/// <summary>The most of a hit, in percent, that the armor of one body part takes away.</summary>
/// <tags>physical absorption, armor, cap</tags>
constexpr int part_cap = 80;

/// <summary>The most of a hit, in percent, that a shield takes away.</summary>
/// <tags>physical absorption, shield, cap</tags>
constexpr int shield_cap = 80;

/// <summary>The most of a hit, in percent, that armor and shield take away together.</summary>
/// <tags>physical absorption, armor, shield, cap</tags>
constexpr int physical_total_cap = 90;

/// <summary>The least damage a hit that landed does.</summary>
/// <tags>physical absorption, damage</tags>
constexpr int least_damage = 1;

/// <summary>The percent of a hit that the struck part's armor and the shield that parried take away; 0 stands for none.</summary>
/// <tags>physical absorption, armor, shield</tags>
constexpr int physical_percent(int armor, int shield)
{
	return std::min(std::clamp(armor, 0, part_cap) + std::clamp(shield, 0, shield_cap), physical_total_cap);
}

/// <summary>What is left of a landed hit: the absorbed part is cut to a whole number once, and at least 1 stays (2.20 and 3.82).</summary>
/// <tags>physical absorption, damage</tags>
constexpr int damage_left(int damage, int percent)
{
	return std::max(damage - static_cast<int>((percent / 100.0) * damage), least_damage);
}

} // namespace hb::shared::item::absorption
