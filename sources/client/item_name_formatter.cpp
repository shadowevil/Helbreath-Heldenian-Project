#include "item_name_formatter.h"
#include "client_items.h"
#include "item/absorption.h"
#include "item/magic_gem.h"
#include "item/item.h"
#include "item/item_attributes.h"
#include "localization.h"
#include "game_constants.h"
#include "server_text.h"

#include <format>
#include <string>
#include <string_view>

using hb::shared::item::AttributePrefixType;
using hb::shared::item::EquipPos;
using hb::shared::item::SecondaryEffectType;

namespace hb::client
{
	/// <summary>Resolves the separately rendered label and value of an affix effect.</summary>
	/// <tags>item tooltip, affix, localization</tags>
	static tooltip_effect affix_label_and_value(std::string_view key, unsigned int amount,
		effect_category category = effect_category::standalone)
	{
		return {
			server_text::text(std::format("{}.effect_label", key)),
			server_text::format(std::format("{}.effect_value", key), {{"value", std::to_string(amount)}}),
			category
		};
	}

	/// <summary>Adds the localized prefix title and its tooltip effect, when defined.</summary>
	/// <tags>item tooltip, prefix, localization</tags>
	static void apply_affix_prefix(ItemNameInfo& result, AttributePrefixType prefix, unsigned int amount)
	{
		const auto key = std::format("affix.prefix_{}", static_cast<unsigned int>(prefix));
		result.name = tr("ui.item.affix.prefixed_name",
			{{"prefix", server_text::text(key + ".name")}, {"item", result.name}});

		switch (prefix)
		{
		case AttributePrefixType::Critical:
		case AttributePrefixType::Poisoning:
		case AttributePrefixType::Special:
		case AttributePrefixType::CritChance:
			result.effects.push_back(affix_label_and_value(key, amount));
			break;
		case AttributePrefixType::Strong:
			result.effects.push_back(affix_label_and_value(key, amount, effect_category::inline_durability));
			break;
		case AttributePrefixType::Agile:
			result.effects.push_back({server_text::text(key + ".effect_label"), {}});
			break;
		case AttributePrefixType::Light:
			result.effects.push_back({server_text::format(key + ".effect_label", {{"value", std::to_string(amount)}}),
				{}, effect_category::inline_weight});
			break;
		case AttributePrefixType::Sharp:
		case AttributePrefixType::Ancient:
			result.effects.push_back({server_text::format(key + ".effect_label", {{"value", std::to_string(amount)}}),
				{}, effect_category::inline_damage});
			break;
		case AttributePrefixType::ManaConverting:
			result.effects.push_back({server_text::format(key + ".effect_label", {{"value", std::to_string(amount)}}), {}});
			break;
		default:
			break;
		}
	}
}

item_name_formatter& item_name_formatter::get()
{
	static item_name_formatter instance;
	return instance;
}

void item_name_formatter::set_item_configs(const std::array<std::unique_ptr<CItem>, 5000>& configs)
{
	m_item_configs = &configs;
}

void item_name_formatter::set_multipliers(const uint8_t* prefix, const uint8_t* secondary)
{
	m_prefix_multiplier = prefix;
	m_secondary_multiplier = secondary;
}

/// <summary>The tooltip line of a magic gem: what the server does with its completion, as a range when that is not known yet.</summary>
/// <tags>item tooltip, magic gem, completion</tags>
tooltip_effect hb::client::magic_gem_effect(hb::shared::item::AddEffectType effect, int lowest, int highest)
{
	using hb::shared::item::AddEffectType;
	namespace absorption = hb::shared::item::absorption;
	namespace magic_gem = hb::shared::item::magic_gem;
	const int low = magic_gem::bonus(effect, lowest);
	const int high = magic_gem::bonus(effect, highest);
	const std::string amount = (low == high) ? std::to_string(low)
		: tr("ui.item.tooltip.gem.amount_range", {{"minimum", std::to_string(low)}, {"maximum", std::to_string(high)}});
	switch (effect)
	{
	case AddEffectType::AttackRatio:
		return {
			tr("ui.item.tooltip.gem.attack_ratio.label"),
			tr("ui.item.tooltip.gem.attack_ratio.value", {{"amount", amount}})
		};
	case AddEffectType::HpRecovery:
		return {
			tr("ui.item.tooltip.gem.hp_recovery.label"),
			tr("ui.item.tooltip.bonus_percent", {{"amount", amount}})
		};
	case AddEffectType::MagicAbsorb:
		return {
			tr("ui.item.tooltip.gem.magic_absorb.label"),
			tr("ui.item.tooltip.gem.magic_absorb.value", {{"amount", amount}, {"cap", std::to_string(absorption::magic_cap)}})
		};
	case AddEffectType::PhysicalAbsorb:
		return {
			tr("ui.item.tooltip.gem.physical_absorb.label"),
			tr("ui.item.tooltip.gem.physical_absorb.value", {{"amount", amount}, {"part_cap", std::to_string(absorption::part_cap)},
					{"total_cap", std::to_string(absorption::physical_total_cap)}})
		};
	default:
		return {};
	}
}

CItem* item_name_formatter::get_config(int item_id) const
{
	if (!m_item_configs || item_id <= 0 || item_id >= 5000) return nullptr;
	return (*m_item_configs)[item_id].get();
}

/// <summary>Formats the label for an item ID with no usable config.</summary>
static std::string unknown_item_name(short item_id)
{
	return hb::client::tr("ui.item.unknown_name", {{"id", std::to_string(item_id)}});
}

ItemNameInfo item_name_formatter::format(CItem* item)
{
	auto result = format(item->m_id_num, item->to_instance_data());

	// Mana save effect comes from item config, not instance data
	CItem* cfg = get_config(item->m_id_num);
	if (cfg)
	{
		auto effectType = cfg->get_item_effect_type();
		int mana_save_value = 0;
		if (effectType == hb::shared::item::ItemEffectType::AttackManaSave)
		{
			mana_save_value = cfg->m_item_effect_value4;
		}
		else if (effectType == hb::shared::item::ItemEffectType::add_effect &&
		         cfg->m_item_effect_value1 == hb::shared::item::to_int(hb::shared::item::AddEffectType::ManaSave))
		{
			mana_save_value = cfg->m_item_effect_value2;
		}

		if (mana_save_value > 0)
		{
			result.is_special = true;
			result.effects.push_back({
				hb::client::tr("ui.item.tooltip.mana_save"),
				hb::client::tr("ui.item.tooltip.bonus_percent", {{"amount", std::to_string(mana_save_value)}})
			});
		}
	}

	return result;
}

ItemNameInfo item_name_formatter::format(short item_id)
{
	ItemNameInfo result;
	CItem* cfg = get_config(item_id);
	if (!cfg || cfg->m_name_key.empty())
	{
		result.name = unknown_item_name(item_id);
		return result;
	}
	result.name = hb::client::get_item_base_name(*cfg);
	if (hb::shared::item::is_special_item(item_id)) result.is_special = true;
	return result;
}

ItemNameInfo item_name_formatter::format(short item_id, int made_plus)
{
	hb::shared::item::item_instance_data made;
	made.set_made_plus(made_plus);
	return format(item_id, made);
}

ItemNameInfo item_name_formatter::format(short item_id, const hb::shared::item::item_instance_data& data)
{
	ItemNameInfo result;

	CItem* cfg = get_config(item_id);
	if (!cfg || cfg->m_name_key.empty())
	{
		result.name = unknown_item_name(item_id);
		return result;
	}
	const std::string name = hb::client::get_item_base_name(*cfg);

	if (hb::shared::item::is_special_item(item_id)) result.is_special = true;

	if (data.custom_made)
	{
		result.is_special = true;
		result.name = name;
		if (cfg->get_item_type() == hb::shared::item::item_type::material)
			result.effects.push_back({
				hb::client::tr("ui.item.tooltip.purity"),
				hb::client::tr("ui.item.tooltip.craft_quality_percent", {{"percent", std::to_string(data.special_effect_value2)}})
			});
		else
		{
			const int completion = data.special_effect_value2 + (cfg->get_equip_pos() == EquipPos::LeftFinger ? 0 : 100);
			result.effects.push_back({
				hb::client::tr("ui.item.tooltip.completion"),
				hb::client::tr("ui.item.tooltip.craft_quality_percent", {{"percent", std::to_string(completion)}})
			});
		}
	}
	else
	{
		if (data.count <= 1)
			result.name = name;
		else
			result.name = hb::client::tr("ui.item.stack_name",
				{{"count", std::to_string(data.count)}, {"item_name", name}});
	}

	const auto effect = static_cast<hb::shared::item::AddEffectType>(cfg->m_item_effect_value1);
	if (cfg->get_item_effect_type() == hb::shared::item::ItemEffectType::add_effect && hb::shared::item::magic_gem::is_effect(effect))
	{
		result.effects.push_back(hb::client::magic_gem_effect(effect, data.special_effect_value2, data.special_effect_value2));
	}

	const auto prefix = static_cast<AttributePrefixType>(data.prefix_type);
	const auto secondary = static_cast<SecondaryEffectType>(data.secondary_type);
	if (prefix != AttributePrefixType::None || secondary != SecondaryEffectType::None)
		result.is_special = true;

	if (prefix != AttributePrefixType::None && prefix != AttributePrefixType::Reserved4
		&& prefix <= AttributePrefixType::CritChance)
	{
		const auto multiplier = m_prefix_multiplier ? m_prefix_multiplier[data.prefix_type] : 1;
		hb::client::apply_affix_prefix(result, prefix, data.prefix_value * multiplier);
	}

	if (secondary != SecondaryEffectType::None && secondary <= SecondaryEffectType::GoldBonus)
	{
		const auto multiplier = m_secondary_multiplier ? m_secondary_multiplier[data.secondary_type] : 1;
		result.effects.push_back(hb::client::affix_label_and_value(
			std::format("affix.secondary_{}", static_cast<unsigned int>(secondary)), data.secondary_value * multiplier));
	}

	const int total_upgrade = data.plus_total();
	if (total_upgrade > 0)
		result.name = hb::client::tr("ui.item.affix.upgraded_name",
			{{"item", result.name}, {"upgrade", std::to_string(total_upgrade)}});

	return result;
}
