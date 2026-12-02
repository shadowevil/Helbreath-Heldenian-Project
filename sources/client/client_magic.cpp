#include "client_magic.h"
#include "config_sync.h"
#include "game.h"
#include "magic.h"
#include "net_constants.h"
#include "packet/packet_magic_config.h"

#include <cstdint>
#include <cstring>
#include <span>

namespace hb::client
{
	bool cache_process_magic_config(CGame* game, char* data, uint32_t msg_size)
	{
		auto& progress = game->m_config_progress.of(ConfigCacheType::Magic);
		auto& download = game->m_magic_config_download;
		hb::net::PacketMagicConfigHeader header{};
		if (msg_size < sizeof(header) || msg_size > hb::shared::limits::ConfigPageSize)
			return download.reject_page(progress);
		std::memcpy(&header, data, sizeof(header));

		const config_page page{header.packetIndex, header.magicCount, header.totalMagics};
		const std::span<const char> payload(data + sizeof(header), msg_size - sizeof(header));
		if (!download.read_page<hb::net::PacketMagicConfigEntry>(progress, page, payload, "magic.",
			[](const hb::net::PacketMagicConfigEntry& entry) { return entry.magicId; },
			[](const hb::net::PacketMagicConfigEntry& entry, CMagic& magic)
			{
				magic.m_value_1 = entry.manaCost;
				magic.m_value_2 = entry.intLimit;
				magic.m_value_3 = (entry.goldCost >= 0) ? entry.goldCost : -entry.goldCost;
				magic.m_is_visible = (entry.visible != 0);
				magic.m_type = entry.magicType;
				magic.m_aoe_radius_x = entry.aoeRadiusX;
				magic.m_aoe_radius_y = entry.aoeRadiusY;
				magic.m_dynamic_pattern = entry.dynamicPattern;
				magic.m_dynamic_radius = entry.dynamicRadius;
			}, game->m_magic_cfg_list))
			return false;

		record_config_page(game, ConfigCacheType::Magic, page, data, msg_size);
		return true;
	}

	const CMagic* magic_config(const CGame* game, int index)
	{
		if ((index < 0) || (index >= static_cast<int>(game->m_magic_cfg_list.size()))) return nullptr;
		return game->m_magic_cfg_list[index].get();
	}
}
