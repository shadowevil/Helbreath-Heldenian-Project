#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include <cstdint>

namespace hb {
namespace net {

HB_PACK_BEGIN
/// <summary>One colour of the unified palette the server sends, used for item tints, weapon tints and hair colours.</summary>
/// <tags>config, colour palette, tint</tags>
struct HB_PACKED PacketColorPaletteConfigEntry
{
	uint8_t colorId;
	uint8_t r;
	uint8_t g;
	uint8_t b;
};
HB_PACK_END

HB_PACK_BEGIN
/// <summary>The header sent before a batch of colour palette entries.</summary>
/// <tags>config, colour palette</tags>
struct HB_PACKED PacketColorPaletteConfigHeader
{
	PacketHeader header;            // msg_id = MsgId::ColorPaletteConfigContents
	uint16_t     colorCount;        // Number of entries in this packet
	uint16_t     totalColors;       // Total entries across all packets
	uint16_t     packetIndex;       // Index of this packet (0-based)
};
HB_PACK_END

} // namespace net
} // namespace hb
