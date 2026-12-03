#pragma once

#include <cstdint>
#include <memory>
#include <array>
#include <string>
#include <vector>
#include "item/item_enums.h"
#include "item/item_instance_data.h"

class CItem;

enum class effect_category
{
	standalone,         // shown as its own tooltip line
	inline_damage,      // appended to damage line (Sharp, Ancient, enchant)
	inline_defense,     // appended to defence line (enchant)
	inline_weight,      // appended to weight line (Light)
	inline_durability   // applied to durability line (Strong)
};

struct tooltip_effect
{
	std::string label;   // e.g., "Magic Casting Probability "
	std::string value;   // e.g., "+9%"
	effect_category category = effect_category::standalone;
};

struct ItemNameInfo
{
	std::string name;
	std::vector<tooltip_effect> effects;
	bool is_special = false;

	/// <summary>Rebuilds the combined effect text (all effects but the last, concatenated) for callers that do not render the tooltip list.</summary>
	std::string effect_text() const
	{
		if (effects.empty()) return "";
		if (effects.size() == 1) return effects[0].label + effects[0].value;
		std::string result;
		for (size_t i = 0; i + 1 < effects.size(); ++i)
			result += effects[i].label + effects[i].value;
		return result;
	}

	std::string extra_text() const
	{
		if (effects.size() < 2) return "";
		return effects.back().label + effects.back().value;
	}
};

namespace hb::client
{
	tooltip_effect magic_gem_effect(hb::shared::item::AddEffectType effect, int lowest, int highest);
}

class item_name_formatter
{
public:
	static item_name_formatter& get();

	/// <summary>Injects the item config list.</summary>
	/// <remarks>The array's address must stay stable.</remarks>
	void set_item_configs(const std::array<std::unique_ptr<CItem>, 5000>& configs);

	/// <summary>Injects the prefix and secondary multiplier lookup arrays.</summary>
	/// <remarks>The pointers must stay stable.</remarks>
	void set_multipliers(const uint8_t* prefix, const uint8_t* secondary);

	/// <summary>Formats an item name, returning the name, its attribute strings and the special flag.</summary>
	/// <tags>item tooltip, enchant, special item</tags>
	ItemNameInfo format(CItem* item);
	ItemNameInfo format(short item_id);
	/// <summary>The name of an item made with +N that has nothing else of its own.</summary>
	ItemNameInfo format(short item_id, int made_plus);
	ItemNameInfo format(short item_id, const hb::shared::item::item_instance_data& data);

private:
	item_name_formatter() = default;

	CItem* get_config(int item_id) const;

	const std::array<std::unique_ptr<CItem>, 5000>* m_item_configs = nullptr;
	const uint8_t* m_prefix_multiplier = nullptr;
	const uint8_t* m_secondary_multiplier = nullptr;
};
