// item_durability.h: An item's maximum durability as the server keeps it

#pragma once

#include "item/item.h"
#include "item/item_instance_data.h"

#include <cstdint>

namespace hb::client
{
	/// <summary>True for the shields and armor whose maximum durability a Merien stone raises.</summary>
	/// <tags>item upgrade, merien, durability</tags>
	inline bool takes_merien_durability(const CItem& config)
	{
		const auto kind = config.get_item_sub_type();
		const auto weapon = config.get_weapon_class();
		if (kind == hb::shared::item::item_sub_type::accessory || weapon == hb::shared::item::weapon_class::bow
			|| weapon == hb::shared::item::weapon_class::wand) return false;
		return config.get_equip_pos() == hb::shared::item::EquipPos::LeftHand
			|| kind == hb::shared::item::item_sub_type::armor;
	}

	/// <summary>Returns the maximum durability of one item: the one it carries when it is custom made or a Merien stone raised it (special_effect_value1), otherwise its config's, raised by the Strong or Ancient prefix.</summary>
	/// <tags>item, durability, custom made, merien upgrade, prefix</tags>
	/// <remarks>Follows the server's load: a custom-made maximum still takes the prefix, a Merien one already holds it. Left out: the server's list of items a Merien stone refuses (is_merien_upgradable: the Strong prefix and some ids). One of those with an enchant bonus and a stored special_effect_value1 would show that value; nothing makes one.</remarks>
	inline int max_durability(const CItem& config, const hb::shared::item::item_instance_data& instance, const uint8_t* prefix_multiplier)
	{
		const bool carried = instance.special_effect_value1 > 0;
		if (carried && !instance.custom_made && instance.stone_level() > 0 && takes_merien_durability(config))
			return instance.special_effect_value1;

		int durability = (carried && instance.custom_made) ? instance.special_effect_value1 : config.numbers(instance.made_plus()).durability;
		if (instance.prefix_type == static_cast<uint8_t>(hb::shared::item::AttributePrefixType::Strong)
			|| instance.prefix_type == static_cast<uint8_t>(hb::shared::item::AttributePrefixType::Ancient))
		{
			const double percent = static_cast<double>(instance.prefix_value * prefix_multiplier[instance.prefix_type]);
			durability += static_cast<int>((percent / 100.0f) * static_cast<double>(durability));
		}
		return durability;
	}
}
