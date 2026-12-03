#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include "packet_notify.h"
#include <cstdint>

namespace hb {
namespace net {

HB_PACK_BEGIN
/// <summary>One skill's config and its server localization key.</summary>
/// <remarks>name_key_size counts key bytes. Zero-fill unused name_key bytes for deterministic cache hashes.</remarks>
struct HB_PACKED PacketSkillConfigEntry
{
	int16_t  skillId;       // Skill ID (0-59)
	std::uint8_t name_key_size;
	char name_key[notice_wire::max_key_size];
	int8_t   useable;     // Whether skill can be actively used (1=yes, 0=no)
	int8_t   useMethod;     // Use method (0=passive, 1=click, 2=target)
};
HB_PACK_END
static_assert(sizeof(PacketSkillConfigEntry) == 101);

HB_PACK_BEGIN
struct HB_PACKED PacketSkillConfigHeader
{
	PacketHeader header;    // msg_id = hb::shared::net::MsgId::SkillConfigContents
	uint16_t skillCount;    // Entries in this packet
	uint16_t totalSkills;   // Total across all packets
	uint16_t packetIndex;   // 0-based packet index
};
HB_PACK_END
static_assert(sizeof(PacketSkillConfigHeader) == sizeof(PacketHeader) + 6);

} // namespace net
} // namespace hb
