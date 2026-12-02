// item.h: Unified CItem class for Helbreath Client and Server
//
// This class combines the item definitions from both Client/Item.h and server/item.h
// with the addition of m_cDisplayName for localized display names.
//
// Note: Display names are now stored directly in the database (name column).
// The server sends display names directly, so no client-side lookup is needed.

#pragma once

#include "item_enums.h"
#include "item_attributes.h"
#include "item_instance_data.h"
#include "item_numbers.h"
#include "net_constants.h"
#include "game/balance_constants.h"
#include <cstring>
#include <cstdint>
#include <algorithm>
#include <string>

struct dice_range
{
	int min;
	int max;
};

constexpr dice_range parse_dice(int num_rolls, int num_sides, int bonus = 0)
{
	return { num_rolls + bonus, num_rolls * num_sides + bonus };
}

class CItem
{
public:
    inline CItem()
    {
        std::memset(m_name, 0, sizeof(m_name));

        m_id_num = 0;
        m_item_type = 0;
        m_item_sub_type = 0;
        m_equip_pos = 0;
        m_item_effect_type = 0;

        m_item_effect_value1 = 0;
        m_item_effect_value2 = 0;
        m_item_effect_value3 = 0;
        m_item_effect_value4 = 0;
        m_item_effect_value5 = 0;
        m_item_effect_value6 = 0;

        m_durability = 0;
        m_special_effect = 0;
        m_special_effect_value1 = 0;
        m_special_effect_value2 = 0;

        m_x = 0;
        m_y = 0;

        m_display_id = -1;

        m_weapon_class = 0;
        m_swing_speed = 0;

        m_sell_price = 0;
        m_weight = 0;
        m_level_requirement = 0;
        m_gender_requirement = 0;

        m_related_skill = 0;

        m_hide_armor = 0;
        m_is_skirt = 0;
        m_stackable = 0;
        m_is_dyeable = 0;
        m_armor_class = 0;
        m_set_id = 0;

        // m_instance is zero-initialized by its default member initializers
    }

    inline virtual ~CItem()
    {
    }

    //------------------------------------------------------------------------
    // Core Item Data
    //------------------------------------------------------------------------

    std::string m_name_key;                          // Key in the server localization catalog
    char  m_name[hb::shared::limits::ItemNameLen];    // Canonical enUS for legacy server selectors and logs

    short m_id_num;                 // Item ID number (unique identifier / lookup key — NOT instance data)
    char  m_item_type;              // Item type (see item_type enum)
    char  m_item_sub_type;          // Item sub-type (see item_sub_type enum)
    char  m_equip_pos;              // Equipment position (see EquipPos enum)

    //------------------------------------------------------------------------
    // Item Effects
    //------------------------------------------------------------------------

    short m_item_effect_type;        // Primary effect type (see ItemEffectType enum)
    short m_item_effect_value1;      // Effect value 1
    short m_item_effect_value2;      // Effect value 2
    short m_item_effect_value3;      // Effect value 3
    short m_item_effect_value4;      // Effect value 4 (for armor: stat bonus type)
    short m_item_effect_value5;      // Effect value 5 (for armor: stat bonus amount)
    short m_item_effect_value6;      // Effect value 6

    //------------------------------------------------------------------------
    // Special Effects
    //------------------------------------------------------------------------

    short m_special_effect;         // Special effect type
    short m_special_effect_value1;   // Special effect value 1
    short m_special_effect_value2;   // Special effect value 2

    //------------------------------------------------------------------------
    // Visual Properties
    //------------------------------------------------------------------------

    short m_display_id = -1;       // Atlas display ID (maps to ItemSpriteMetadata, -1 = unmapped)

    //------------------------------------------------------------------------
    // Position (client-side for inventory/ground display)
    //------------------------------------------------------------------------

    short m_x;                     // X position
    short m_y;                     // Y position

    //------------------------------------------------------------------------
    // Weapon Properties
    //------------------------------------------------------------------------

    char  m_weapon_class;          // Weapon class (see weapon_class enum)
    char  m_swing_speed;           // Weapon attack speed

    //------------------------------------------------------------------------
    // Stats and Limits
    //------------------------------------------------------------------------

    uint32_t m_sell_price;         // Sell price in gold (0 = cannot sell)
    uint16_t m_weight;             // Weight (affects encumbrance)
    short m_level_requirement;     // Minimum level to use
    char  m_gender_requirement;    // Gender restriction (0=none, 1=male, 2=female)
    short m_related_skill;         // Related skill for proficiency

    //------------------------------------------------------------------------
    // Durability (config — maximum)
    //------------------------------------------------------------------------

    uint16_t m_durability;         // Maximum durability

    //------------------------------------------------------------------------
    // Made-with +N (config): what replaces the numbers above, set on the base item's config only (d-117)
    //------------------------------------------------------------------------

    char m_plus_max = 0;           // The highest +N the item can be made with (0 = none)
    hb::shared::item::plus_numbers m_plus_numbers[hb::shared::item::max_made_plus];

    //------------------------------------------------------------------------
    // Behavioral Flags
    //------------------------------------------------------------------------

    char  m_hide_armor;            // Body armor hides sprite when equipped
    char  m_is_skirt;              // Pants render as skirt for female characters
    char  m_stackable;             // Item merges into a single slot with count
    char  m_is_dyeable;            // Item can be a dye target
    char  m_armor_class;           // Armor class (0=none, 1=clothing, 2=armor)
    int16_t m_set_id;              // Equipment set ID (0 = no set)

    //------------------------------------------------------------------------
    // Client-side lock (prevents interaction while item is in a pending operation)
    //------------------------------------------------------------------------

    bool m_locked = false;

    bool is_locked() const { return m_locked; }
    bool try_lock() { if (m_locked) return false; m_locked = true; return true; }
    void unlock() { m_locked = false; }

    //------------------------------------------------------------------------
    // Instance Data (per-instance mutable fields)
    //------------------------------------------------------------------------

    hb::shared::item::item_instance_data m_instance;

    //------------------------------------------------------------------------
    // Display Name Helpers
    //------------------------------------------------------------------------

    /// <summary>Returns the display name; the item name already holds it since the DB migration.</summary>
    /// <tags>item name, database</tags>
    const char* get_display_name() const
    {
        return m_name;
    }

    //------------------------------------------------------------------------
    // Type-Safe Enum Accessors
    //------------------------------------------------------------------------

    hb::shared::item::EquipPos get_equip_pos() const
    {
        return hb::shared::item::to_equip_pos(m_equip_pos);
    }

    void set_equip_pos(hb::shared::item::EquipPos pos)
    {
        m_equip_pos = hb::shared::item::to_int(pos);
    }

    hb::shared::item::item_type::item_type get_item_type() const
    {
        return hb::shared::item::to_item_type(m_item_type);
    }

    void set_item_type(hb::shared::item::item_type::item_type type)
    {
        m_item_type = hb::shared::item::to_int(type);
    }

    hb::shared::item::item_sub_type::item_sub_type get_item_sub_type() const
    {
        return hb::shared::item::to_item_sub_type(m_item_sub_type);
    }

    void set_item_sub_type(hb::shared::item::item_sub_type::item_sub_type type)
    {
        m_item_sub_type = hb::shared::item::to_int(type);
    }

    hb::shared::item::weapon_class::weapon_class get_weapon_class() const
    {
        return hb::shared::item::to_weapon_class(m_weapon_class);
    }

    void set_weapon_class(hb::shared::item::weapon_class::weapon_class wc)
    {
        m_weapon_class = hb::shared::item::to_int(wc);
    }

    hb::shared::item::ItemEffectType get_item_effect_type() const
    {
        return hb::shared::item::to_item_effect_type(m_item_effect_type);
    }

    void set_item_effect_type(hb::shared::item::ItemEffectType type)
    {
        m_item_effect_type = hb::shared::item::to_int(type);
    }

    bool sprite_is_female() const
    {
        return m_gender_requirement == 2;
    }

    hb::shared::item::TouchEffectType get_touch_effect_type() const
    {
        return hb::shared::item::to_touch_effect_type(m_instance.touch_effect_type);
    }

    void set_touch_effect_type(hb::shared::item::TouchEffectType type)
    {
        m_instance.touch_effect_type = hb::shared::item::to_int(type);
    }

    //------------------------------------------------------------------------
    // Attribute Helpers
    //------------------------------------------------------------------------

    hb::shared::item::AttributePrefixType get_prefix_type() const
    {
        return static_cast<hb::shared::item::AttributePrefixType>(m_instance.prefix_type);
    }

    hb::shared::item::SecondaryEffectType get_secondary_type() const
    {
        return static_cast<hb::shared::item::SecondaryEffectType>(m_instance.secondary_type);
    }

    bool is_custom_made() const
    {
        return m_instance.custom_made != 0;
    }

    void set_custom_made(bool custom)
    {
        m_instance.custom_made = custom ? 1 : 0;
    }

    bool has_special_attributes() const
    {
        return m_instance.prefix_type != 0 ||
               m_instance.secondary_type != 0 ||
               m_instance.stone_level() > 0 ||
               m_instance.custom_made != 0;
    }

    /// <summary>Copies the attribute fields to a packet or DB struct that has matching field names.</summary>
    /// <tags>item sync, packet, db</tags>
    template <typename T>
    void copy_attributes_to(T& target) const
    {
        target.custom_made = m_instance.custom_made;
        target.prefix_type = m_instance.prefix_type;
        target.prefix_value = m_instance.prefix_value;
        target.secondary_type = m_instance.secondary_type;
        target.secondary_value = m_instance.secondary_value;
        target.enchant_bonus = m_instance.enchant_bonus;
    }

    /// <summary>Loads the attribute fields from a packet or DB struct that has matching field names.</summary>
    /// <tags>item sync, packet, db</tags>
    template <typename T>
    void load_attributes_from(const T& source)
    {
        m_instance.custom_made = source.custom_made;
        m_instance.prefix_type = source.prefix_type;
        m_instance.prefix_value = source.prefix_value;
        m_instance.secondary_type = source.secondary_type;
        m_instance.secondary_value = source.secondary_value;
        m_instance.enchant_bonus = source.enchant_bonus;
    }

    /// <summary>Copies all attribute fields from another CItem.</summary>
    /// <tags>item clone</tags>
    void copy_attributes_from(const CItem* other)
    {
        m_instance.custom_made = other->m_instance.custom_made;
        m_instance.prefix_type = other->m_instance.prefix_type;
        m_instance.prefix_value = other->m_instance.prefix_value;
        m_instance.secondary_type = other->m_instance.secondary_type;
        m_instance.secondary_value = other->m_instance.secondary_value;
        m_instance.enchant_bonus = other->m_instance.enchant_bonus;
    }

    const hb::shared::item::item_instance_data& to_instance_data() const { return m_instance; }

    bool is_stackable() const
    {
        return m_stackable != 0;
    }

    /// <summary>Whether this config's item can be made with +N; every item can be made with none.</summary>
    /// <tags>item config, made with</tags>
    bool can_be_made(int made_plus) const
    {
        return made_plus == 0 || (made_plus > 0 && made_plus <= m_plus_max && made_plus <= hb::shared::item::max_made_plus);
    }

    /// <summary>This config's numbers for an item made with +N; one it cannot be made with has the plain numbers.</summary>
    /// <tags>item config, made with, level, price, weight, durability</tags>
    hb::shared::item::item_numbers numbers(int made_plus) const
    {
        if (made_plus == 0 || !can_be_made(made_plus)) return { m_level_requirement, m_durability, m_sell_price, m_weight, 0 };
        const hb::shared::item::plus_numbers& plus = m_plus_numbers[made_plus - 1];
        return { plus.level, plus.durability, plus.price, plus.weight, made_plus };
    }

    /// <summary>Takes the numbers the config has for the +N this item was made with. Sets them from the config, so the steps that change the durability (manufacture, prefix, stones) come after it.</summary>
    /// <tags>item, made with, level, price, weight, durability, damage</tags>
    void take_numbers(const CItem& config)
    {
        const hb::shared::item::item_numbers own = config.numbers(m_instance.made_plus());
        m_level_requirement = own.level;
        m_durability = own.durability;
        m_sell_price = own.price;
        m_weight = own.weight;
        m_item_effect_value3 = static_cast<short>(config.m_item_effect_value3 + own.damage);
        m_item_effect_value6 = static_cast<short>(config.m_item_effect_value6 + own.damage);
    }

    /// <summary>The name with the +N the item was made with, without its stone levels.</summary>
    /// <tags>item name, made with, log</tags>
    std::string made_name() const
    {
        std::string name = m_name;
        if (m_instance.made_plus() > 0) name += "+" + std::to_string(m_instance.made_plus());
        return name;
    }

    /// <summary>Base damage range from the dice values (throw D range + bonus).</summary>
    /// <tags>weapon damage, dice roll</tags>
    dice_range get_damage_range() const
    {
        return parse_dice(m_item_effect_value1, m_item_effect_value2, m_item_effect_value3);
    }

    /// <summary>The light attribute percentage; prefix_value is already the actual percentage.</summary>
    /// <tags>item light attribute, weight reduction</tags>
    int get_light_percent() const
    {
        if (m_instance.prefix_type == static_cast<uint8_t>(hb::shared::item::AttributePrefixType::Light))
            return m_instance.prefix_value;
        return 0;
    }

    /// <summary>The item's weight adjusted for the light attribute.</summary>
    /// <tags>carry capacity, light attribute, inventory</tags>
    int get_effective_weight() const
    {
        int light = get_light_percent();
        if (light > 0)
            return static_cast<int>(m_weight) * (100 - light) / 100;
        return m_weight;
    }

    /// <summary>Total weight of a stack (effective_weight * count); 0 for zero-weight items.</summary>
    /// <tags>stack weight, carry capacity, inventory</tags>
    static inline constexpr int calc_item_stack_weight(int effective_weight, int count)
    {
        if (effective_weight <= 0) return 0;
        return effective_weight * count;
    }

    /// <summary>Clamps an item count to the int16_t range of the wire protocol (v2 field).</summary>
    /// <tags>item count, int16, wire limit</tags>
    static inline constexpr short count_to_v2(uint64_t count)
    {
        return static_cast<short>(count > 32767 ? 32767 : count);
    }

    /// <summary>Converts raw weight units to stones.</summary>
    /// <tags>weight, stones, display units</tags>
    static inline constexpr float weight_to_stones(int raw_weight)
    {
        return static_cast<float>(raw_weight) / hb::shared::balance::weight_units_per_stone;
    }

    /// <summary>The least strength (angelic bonus included) that carries an equipped item of this weight.</summary>
    /// <tags>equip, weight, strength requirement</tags>
    static inline constexpr int required_strength(int effective_weight)
    {
        return (effective_weight + hb::shared::balance::weight_units_per_stone - 1) / hb::shared::balance::weight_units_per_stone;
    }

    bool is_weapon() const
    {
        return hb::shared::item::is_weapon_slot(get_equip_pos());
    }

    bool is_armor() const
    {
        return hb::shared::item::is_armor_slot(get_equip_pos());
    }

    bool is_accessory() const
    {
        return hb::shared::item::is_accessory_slot(get_equip_pos());
    }
};
