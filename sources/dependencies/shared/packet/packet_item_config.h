#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include "packet_notify.h"
#include "net_constants.h"
#include "item/item_numbers.h"
#include <cstdint>

namespace hb {
namespace net {

HB_PACK_BEGIN
/// <summary>What an item made with one +N has instead of its config's numbers.</summary>
/// <tags>config, item config, made with</tags>
struct HB_PACKED PacketItemPlusNumbers
{
	int16_t  level;                 // Minimum level requirement
	uint16_t durability;            // Maximum durability
	uint32_t price;                 // Sell price
	uint16_t weight;                // Item weight
};
HB_PACK_END
static_assert(sizeof(PacketItemPlusNumbers) == 10, "PacketItemPlusNumbers wire size changed");

HB_PACK_BEGIN
/// <summary>One item's config and canonical display key.</summary>
/// <remarks>name_key_size counts key bytes. Unused name_key bytes are zero for deterministic cache hashes.</remarks>
/// <tags>config, item config</tags>
struct HB_PACKED PacketItemConfigEntry
{
	int16_t  itemId;                // Item ID number
	std::uint8_t name_key_size;
	char name_key[notice_wire::max_key_size];
	int8_t   itemType;              // Item type (see item_type enum)
	int8_t   itemSubType;           // Item sub-type (see item_sub_type enum)
	int8_t   equipPos;              // Equipment position (see EquipPos enum)
	int8_t   weaponClass;           // Weapon class (see weapon_class enum)
	int16_t  effectType;            // Primary effect type
	int16_t  effectValue1;          // Effect value 1
	int16_t  effectValue2;          // Effect value 2
	int16_t  effectValue3;          // Effect value 3
	int16_t  effectValue4;          // Effect value 4
	int16_t  effectValue5;          // Effect value 5
	int16_t  effectValue6;          // Effect value 6
	uint16_t durability;            // Maximum durability
	int16_t  specialEffect;         // Special effect type
	uint32_t sellPrice;             // Sell price (0 = cannot sell)
	uint16_t weight;                // Item weight
	int8_t   swingSpeed;            // Weapon attack speed
	int16_t  levelRequirement;      // Minimum level requirement
	int8_t   genderRequirement;     // Gender restriction
	int16_t  specialEffectValue1;   // Special effect value 1
	int16_t  specialEffectValue2;   // Special effect value 2
	int16_t  relatedSkill;          // Related skill ID
	int8_t   hideArmor;             // Body armor hides sprite
	int8_t   isSkirt;               // Pants render as skirt
	int8_t   stackable;             // Item is stackable
	int8_t   isDyeable;             // Item can be dyed
	int8_t   armorClass;            // Armor class (0=none, 1=clothing, 2=armor)
	int16_t  setId;                 // Equipment set ID (0 = no set)
	int8_t   itemColor;             // Item color variant
	int16_t  displayId;             // Atlas display ID (maps to ItemSpriteMetadata)
	int8_t   plusMax;               // The highest +N the item can be made with
	PacketItemPlusNumbers plusNumbers[hb::shared::item::max_made_plus]; // Of +1, +2, ...
};
HB_PACK_END
static_assert(sizeof(PacketItemConfigEntry) == 178, "PacketItemConfigEntry wire size changed");

HB_PACK_BEGIN
/// <summary>The header sent before a batch of item config entries.</summary>
/// <tags>config, item config</tags>
struct HB_PACKED PacketItemConfigHeader
{
	PacketHeader header;            // Standard packet header (msg_id = hb::shared::net::MsgId::ItemConfigContents)
	uint16_t     itemCount;         // Number of items in this packet
	uint16_t     totalItems;        // Total items across all packets (0 if unknown/single packet)
	uint16_t     packetIndex;       // Index of this packet (0-based, for multi-packet sends)
};
HB_PACK_END

} // namespace net
} // namespace hb
