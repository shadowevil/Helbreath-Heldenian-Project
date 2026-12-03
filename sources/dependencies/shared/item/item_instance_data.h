#pragma once
#include <algorithm>
#include <cstdint>

namespace hb::shared::item {

/// <summary>All dynamic/mutable item fields — the per-instance data layered on top of base config. item_id is NOT included —
/// it's a lookup key that travels separately (CItem::m_id_num, CTile::m_item_id, function parameters, etc.).</summary>
/// <tags>item instance, db row, mutable fields</tags>
/// <remarks>Field names match CItem::copy_attributes_to / load_attributes_from templates for the 6 attribute fields
/// (custom_made through enchant_bonus).</remarks>
struct item_instance_data
{
	uint64_t count = 0;
	int16_t touch_effect_type = 0;
	int16_t touch_effect_value1 = 0;
	int16_t touch_effect_value2 = 0;
	int16_t touch_effect_value3 = 0;
	int16_t special_effect_value1 = 0;
	int16_t special_effect_value2 = 0;
	int16_t special_effect_value3 = 0;
	uint16_t cur_durability = 0;
	std::uint8_t item_color = 0;
	uint8_t custom_made = 0;
	uint8_t prefix_type = 0;
	uint8_t prefix_value = 0;
	uint8_t secondary_type = 0;
	uint8_t secondary_value = 0;
	/// <summary>Two values: the levels from upgrade stones in the low 4 bits, the +N the item was made with in the high 4 (d-117). Saved, sent and compared whole; read through the accessors below.</summary>
	uint8_t enchant_bonus = 0;

	void clear() { *this = {}; }
	bool has_attributes() const { return custom_made || prefix_type || secondary_type || stone_level(); }

	/// <summary>The levels upgrade stones or majestic points gave the item, 0 to 15.</summary>
	/// <tags>item upgrade, level</tags>
	constexpr int stone_level() const { return enchant_bonus & 0x0F; }

	/// <summary>The +N the item was made with: 0 to its config's plus_max.</summary>
	/// <tags>item, made with</tags>
	constexpr int made_plus() const { return enchant_bonus >> 4; }

	/// <summary>The +N a player sees and the upgrade rules count.</summary>
	/// <tags>item upgrade, item name</tags>
	constexpr int plus_total() const { return stone_level() + made_plus(); }

	/// <summary>Sets the stone levels and keeps the +N the item was made with.</summary>
	/// <tags>item upgrade, level</tags>
	constexpr void set_stone_level(int level) { enchant_bonus = static_cast<uint8_t>((enchant_bonus & 0xF0) | (level & 0x0F)); }

	/// <summary>Sets the +N the item was made with and keeps the stone levels. CItem::take_numbers must follow.</summary>
	/// <tags>item, made with</tags>
	constexpr void set_made_plus(int plus) { enchant_bonus = static_cast<uint8_t>(((plus & 0x0F) << 4) | (enchant_bonus & 0x0F)); }

	/// <summary>Populate from any packet type that has matching field names (e.g. PacketEventGroundItem).</summary>
	/// <tags>ground item, network packet</tags>
	/// <remarks>Keeps this header dependency-free. item_id is NOT set — caller reads pkt.item_id separately.</remarks>
	template<typename Packet>
	static item_instance_data from_ground_item_packet(const Packet& pkt)
	{
		item_instance_data d;
		d.count = static_cast<uint64_t>(std::max<int16_t>(pkt.count, 0));
		d.item_color = static_cast<std::uint8_t>(pkt.item_color);
		d.touch_effect_type = pkt.touch_effect_type;
		d.touch_effect_value1 = pkt.touch_effect_value1;
		d.touch_effect_value2 = pkt.touch_effect_value2;
		d.touch_effect_value3 = pkt.touch_effect_value3;
		d.special_effect_value1 = pkt.special_effect_value1;
		d.special_effect_value2 = pkt.special_effect_value2;
		d.special_effect_value3 = pkt.special_effect_value3;
		d.cur_durability = pkt.cur_durability;
		d.custom_made = pkt.custom_made;
		d.prefix_type = pkt.prefix_type;
		d.prefix_value = pkt.prefix_value;
		d.secondary_type = pkt.secondary_type;
		d.secondary_value = pkt.secondary_value;
		d.enchant_bonus = pkt.enchant_bonus;
		return d;
	}
};

}
