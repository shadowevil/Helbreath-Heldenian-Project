#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include <cstdint>

namespace hb {
namespace net {

// The shop flow: the client opens a shop NPC and sends PacketShopRequest with its NPC config id; the server answers
// with PacketShopResponseHeader and the shop's item ids; the client fills the shop from its item config and buys by
// item id (PacketRequestPurchaseItem).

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
/// <summary>The shop's contents (server to client): itemCount int16_t item ids follow.</summary>
/// <tags>shop, npc, response</tags>
struct HB_PACKED PacketShopResponseHeader
{
	PacketHeader header;       // msg_id = MSGID_RESPONSE_SHOP_CONTENTS
	int16_t      npcConfigId;  // Echo back the NPC config ID
	int16_t      shopId;       // Shop ID (for reference)
	uint16_t     itemCount;    // Number of item IDs following this header
	// Followed by: int16_t itemIds[itemCount]
};
HB_PACK_END

constexpr uint16_t MAX_SHOP_ITEMS = 200;

} // namespace net
} // namespace hb

// Legacy macro definitions for compatibility
#define MSGID_REQUEST_SHOP_CONTENTS    hb::net::CYCLIC_MSGID_REQUEST_SHOP_CONTENTS
#define MSGID_RESPONSE_SHOP_CONTENTS   hb::net::CYCLIC_MSGID_RESPONSE_SHOP_CONTENTS
