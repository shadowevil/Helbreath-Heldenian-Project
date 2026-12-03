#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include <cstdint>

namespace hb {
namespace net {

// The shop flow: the client opens a shop NPC and sends PacketShopRequest with its NPC config id; the server answers
// with PacketShopResponseHeader and the shop's items; the client fills the shop from its item config and buys by
// item id and +N (PacketRequestPurchaseItem).

constexpr uint32_t CYCLIC_MSGID_REQUEST_SHOP_CONTENTS  = 0x0FA31500;
constexpr uint32_t CYCLIC_MSGID_RESPONSE_SHOP_CONTENTS = 0x0FA31501;

HB_PACK_BEGIN
/// <summary>Asks for the contents of a shop NPC's shop (client to server), when the player opens it.</summary>
/// <tags>shop, npc, request</tags>
struct HB_PACKED PacketShopRequest
{
	PacketHeader header;       // msg_id = MSGID_REQUEST_SHOP_CONTENTS
	int16_t      npcConfigId;  // NPC config ID (npc_id from npc_configs table)
};
HB_PACK_END

HB_PACK_BEGIN
/// <summary>One item a shop sells.</summary>
/// <tags>shop, npc, response</tags>
struct HB_PACKED PacketShopItem
{
	int16_t item_id;
	uint8_t made_plus;         // The +N it is made with
};
HB_PACK_END
static_assert(sizeof(PacketShopItem) == 3, "PacketShopItem wire size changed");

HB_PACK_BEGIN
/// <summary>The shop's contents (server to client): itemCount PacketShopItem follow.</summary>
/// <tags>shop, npc, response</tags>
struct HB_PACKED PacketShopResponseHeader
{
	PacketHeader header;       // msg_id = MSGID_RESPONSE_SHOP_CONTENTS
	int16_t      npcConfigId;  // Echo back the NPC config ID
	int16_t      shopId;       // Shop ID (for reference)
	uint16_t     itemCount;    // Number of items following this header
};
HB_PACK_END

constexpr uint16_t MAX_SHOP_ITEMS = 200;

} // namespace net
} // namespace hb

// Legacy macro definitions for compatibility
#define MSGID_REQUEST_SHOP_CONTENTS    hb::net::CYCLIC_MSGID_REQUEST_SHOP_CONTENTS
#define MSGID_RESPONSE_SHOP_CONTENTS   hb::net::CYCLIC_MSGID_RESPONSE_SHOP_CONTENTS
