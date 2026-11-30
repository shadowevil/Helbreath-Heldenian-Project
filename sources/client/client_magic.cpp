#include "client_magic.h"
#include "game.h"
#include "local_cache_manager.h"
#include "magic.h"
#include "packet/shared_packets.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace hb::client
{
	bool cache_process_magic_config(CGame* game, char* data, uint32_t msg_size)
	{
		LocalCacheManager::get().accumulate_packet(ConfigCacheType::Magic, data, msg_size);

		constexpr size_t headerSize = sizeof(hb::net::PacketMagicConfigHeader);
		constexpr size_t entrySize = sizeof(hb::net::PacketMagicConfigEntry);

		if (msg_size < headerSize) {
			return false;
		}

		const auto* pktHeader = reinterpret_cast<const hb::net::PacketMagicConfigHeader*>(data);
		uint16_t magicCount = pktHeader->magicCount;
		uint16_t totalMagics = pktHeader->totalMagics;

		if (msg_size < headerSize + (magicCount * entrySize)) {
			return false;
		}

		const auto* entries = reinterpret_cast<const hb::net::PacketMagicConfigEntry*>(data + headerSize);

		for (uint16_t i = 0; i < magicCount; i++) {
			const auto& entry = entries[i];
			int magicId = entry.magicId;

			if (magicId < 0 || magicId >= hb::shared::limits::MaxMagicType) {
				continue;
			}

			if (game->m_magic_cfg_list[magicId] != 0) {
				game->m_magic_cfg_list[magicId].reset();
			}

			game->m_magic_cfg_list[magicId] = std::make_unique<CMagic>();
			CMagic* magic = game->m_magic_cfg_list[magicId].get();
			magic->m_name = entry.name;
			magic->m_value_1 = entry.manaCost;
			magic->m_value_2 = entry.intLimit;
			magic->m_value_3 = (entry.goldCost >= 0) ? entry.goldCost : -entry.goldCost;
			magic->m_is_visible = (entry.visible != 0);
			magic->m_type = entry.magicType;
			magic->m_aoe_radius_x = entry.aoeRadiusX;
			magic->m_aoe_radius_y = entry.aoeRadiusY;
			magic->m_dynamic_pattern = entry.dynamicPattern;
			magic->m_dynamic_radius = entry.dynamicRadius;
		}

		int totalLoaded = 0;
		for (int j = 0; j < hb::shared::limits::MaxMagicType; j++) {
			if (game->m_magic_cfg_list[j] != 0) totalLoaded++;
		}
		if (totalLoaded >= totalMagics && !LocalCacheManager::get().is_replaying()) {
			if (LocalCacheManager::get().finalize_and_save(ConfigCacheType::Magic)) {
			}
			else {
			}
		}

		return true;
	}

	const CMagic* magic_config(const CGame* game, int index)
	{
		if ((index < 0) || (index >= static_cast<int>(game->m_magic_cfg_list.size()))) return nullptr;
		return game->m_magic_cfg_list[index].get();
	}
}
