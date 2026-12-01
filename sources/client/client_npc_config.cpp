#include "client_npc_config.h"
#include "config_sync.h"
#include "game.h"
#include "packet/shared_packets.h"

#include <cstddef>
#include <cstdint>

namespace hb::client
{
	bool cache_process_npc_config(CGame* game, char* data, uint32_t msg_size)
	{
		constexpr size_t headerSize = sizeof(hb::net::PacketNpcConfigHeader);
		constexpr size_t entrySize = sizeof(hb::net::PacketNpcConfigEntry);

		if (msg_size < headerSize) {
			return false;
		}

		const auto* pktHeader = reinterpret_cast<const hb::net::PacketNpcConfigHeader*>(data);
		uint16_t npcCount = pktHeader->npcCount;
		uint16_t totalNpcs = pktHeader->totalNpcs;

		if (msg_size < headerSize + (npcCount * entrySize)) {
			return false;
		}

		const auto* entries = reinterpret_cast<const hb::net::PacketNpcConfigEntry*>(data + headerSize);

		for (uint16_t i = 0; i < npcCount; i++) {
			const auto& entry = entries[i];
			int npcId = entry.npcId;
			int npcType = entry.npcType;

			if (npcId >= 0 && npcId < hb::shared::limits::MaxNpcConfigs) {
				game->m_npc_config_list[npcId].npcType = static_cast<short>(npcType);
				game->m_npc_config_list[npcId].name = entry.name;
				game->m_npc_config_list[npcId].valid = true;
			}

		}

		hb::client::record_config_page(game, ConfigCacheType::Npcs, { pktHeader->packetIndex, npcCount, totalNpcs }, data, msg_size);

		return true;
	}

	std::string_view get_npc_config_name_by_id(const CGame* game, short npcConfigId)
	{
		if (npcConfigId >= 0 && npcConfigId < hb::shared::limits::MaxNpcConfigs && game->m_npc_config_list[npcConfigId].valid) {
			return game->m_npc_config_list[npcConfigId].name;
		}
		return "Unknown";
	}

	short resolve_npc_type(const CGame* game, short npcConfigId)
	{
		if (npcConfigId >= 0 && npcConfigId < hb::shared::limits::MaxNpcConfigs && game->m_npc_config_list[npcConfigId].valid)
			return game->m_npc_config_list[npcConfigId].npcType;
		return 0;
	}
}
