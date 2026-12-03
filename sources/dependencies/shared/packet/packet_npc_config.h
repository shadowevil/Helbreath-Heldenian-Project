#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include "packet_notify.h"
#include <cstdint>

namespace hb {
namespace net {

HB_PACK_BEGIN
/// <summary>One NPC's config ID, model type, and server localization key.</summary>
/// <remarks>name_key_size counts key bytes. Zero-fill unused name_key bytes for deterministic cache hashes.</remarks>
/// <tags>config, npc config</tags>
struct HB_PACKED PacketNpcConfigEntry
{
	int16_t  npcId;                 // Config ID (0-199, primary key)
	int16_t  npcType;               // Model type ID (10-110, for rendering)
	std::uint8_t name_key_size;
	char name_key[notice_wire::max_key_size];
};
HB_PACK_END
static_assert(sizeof(PacketNpcConfigEntry) == 101);

HB_PACK_BEGIN
/// <summary>The header sent before a batch of NPC config entries.</summary>
/// <tags>config, npc config</tags>
struct HB_PACKED PacketNpcConfigHeader
{
	PacketHeader header;            // Standard packet header (msg_id = hb::shared::net::MsgId::NpcConfigContents)
	uint16_t     npcCount;          // Number of NPCs in this packet
	uint16_t     totalNpcs;         // Total NPCs across all packets
	uint16_t     packetIndex;       // Index of this packet (0-based, for multi-packet sends)
};
HB_PACK_END
static_assert(sizeof(PacketNpcConfigHeader) == sizeof(PacketHeader) + 6);

} // namespace net
} // namespace hb
