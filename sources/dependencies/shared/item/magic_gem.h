// magic_gem.h: What the four magic gems do, for the server that applies it and the client that states it (HH-0567, d-129)

#pragma once

#include "item_enums.h"

#include <algorithm>
#include <span>

namespace hb::shared::item::magic_gem
{

/// <summary>A magic gem and the ware two of which make it, with one Crystal Ware and one Stone of Merien.</summary>
struct recipe
{
	short gem_id;
	short ware_id;
	AddEffectType effect;
};

/// <summary>The gem recipes; crafting_configs 22 to 25 hold the same for the server.</summary>
constexpr recipe recipes[] =
{
	{ ItemId::MagicDiamond,  ItemId::DiamondWare,  AddEffectType::AttackRatio },
	{ ItemId::MagicRuby,     ItemId::RubyWare,     AddEffectType::HpRecovery },
	{ ItemId::MagicEmerald,  ItemId::EmeraldWare,  AddEffectType::MagicAbsorb },
	{ ItemId::MagicSapphire, ItemId::SapphireWare, AddEffectType::PhysicalAbsorb }
};

/// <summary>True for the four gems.</summary>
/// <tags>magic gem</tags>
constexpr bool is_gem(short item_id)
{
	return std::any_of(std::begin(recipes), std::end(recipes), [item_id](const recipe& r) { return r.gem_id == item_id; });
}

/// <summary>The most of a hit, in percent, that magic absorption or the armor of one area takes away.</summary>
/// <tags>magic absorption, armor absorption, cap</tags>
constexpr int absorption_cap = 80;

/// <summary>What a gem adds for its completion: hit ratio points, or percent of HP recovery, magic or physical absorption.</summary>
/// <tags>magic gem, completion, hit ratio, absorption</tags>
constexpr int bonus(AddEffectType effect, int completion)
{
	switch (effect)
	{
	case AddEffectType::AttackRatio:
	case AddEffectType::HpRecovery:     return completion / 5;
	case AddEffectType::MagicAbsorb:
	case AddEffectType::PhysicalAbsorb: return completion / 10;
	default:                            return 0;
	}
}

constexpr bool is_effect(AddEffectType effect)
{
	return std::any_of(std::begin(recipes), std::end(recipes), [effect](const recipe& r) { return r.effect == effect; });
}

/// <summary>The completion a craft can give: from four fifths of the materials' average, and one more, up to the average.</summary>
/// <tags>crafting, purity, completion</tags>
struct completion_range
{
	int lowest;
	int highest;
};

constexpr completion_range crafted_completion(int total_purity, int materials)
{
	const int average = total_purity / materials;
	return { average * 4 / 5 + 1, average };
}

/// <summary>The recipe the item ids make, or null: four items, the order does not matter.</summary>
/// <tags>crafting, magic gem, recipe</tags>
constexpr const recipe* find_recipe(std::span<const short> ids)
{
	if (ids.size() != 4) return nullptr;
	const auto holds = [ids](short id, int n) { return std::count(ids.begin(), ids.end(), id) == n; };
	if (!holds(ItemId::CrystalWare, 1) || !holds(ItemId::StoneOfMerien, 1)) return nullptr;
	for (const recipe& r : recipes)
	{
		if (holds(r.ware_id, 2)) return &r;
	}
	return nullptr;
}

} // namespace hb::shared::item::magic_gem
