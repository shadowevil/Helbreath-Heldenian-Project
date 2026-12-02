#include "client_npc_config.h"
#include "config_sync.h"
#include "game.h"
#include "local_cache_manager.h"
#include "localization.h"
#include "net_constants.h"
#include "net_messages.h"
#include "packet/packet_npc_config.h"
#include "server_text.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

namespace hb::client
{
	bool cache_process_npc_config(CGame* game, char* data, uint32_t msg_size)
	{
		auto& progress = game->m_config_progress.of(ConfigCacheType::Npcs);
		auto& download = game->m_npc_config_download;
		const bool replaying = LocalCacheManager::get().is_replaying();
		hb::net::PacketNpcConfigHeader header{};
		if (msg_size < sizeof(header) || msg_size > hb::shared::limits::ConfigPageSize)
			return download.reject_page(progress);
		std::memcpy(&header, data, sizeof(header));
		if (header.header.msg_id != hb::shared::net::MsgId::NpcConfigContents
			|| header.header.msg_type != hb::shared::net::MsgType::Confirm
			|| (replaying && (progress.complete || header.packetIndex != progress.next_page)))
			return download.reject_page(progress);

		const config_page page{header.packetIndex, header.npcCount, header.totalNpcs};
		const std::span<const char> payload(data + sizeof(header), msg_size - sizeof(header));
		if (!download.read_page<hb::net::PacketNpcConfigEntry>(progress, page, payload, "npc.",
			[](const hb::net::PacketNpcConfigEntry& entry) { return entry.npcId; },
			[](const hb::net::PacketNpcConfigEntry& entry, CGame::npc_config& npc) { npc.m_type = entry.npcType; },
			game->m_npc_config_list, replaying))
			return false;

		record_config_page(game, ConfigCacheType::Npcs, page, data, msg_size);
		return true;
	}

	std::string get_npc_display_name(std::string_view name_key)
	{
		std::string name = server_text::text(name_key);
		constexpr std::size_t name_limit = hb::shared::limits::NpcNameLen - 1;
		if (name.size() > name_limit && name != name_key)
		{
			std::size_t end = name_limit;
			while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80) --end;
			name.resize(end);
		}
		return name;
	}

	/// <summary>Finds the NPC config for a wire ID when its slot exists.</summary>
	static const CGame::npc_config* get_npc_config(const CGame* game, short npc_config_id)
	{
		if (npc_config_id < 0 || npc_config_id >= hb::shared::limits::MaxNpcConfigs) return nullptr;
		return game->m_npc_config_list[npc_config_id].get();
	}

	std::string get_npc_config_name_by_id(const CGame* game, short npc_config_id)
	{
		const auto* npc = get_npc_config(game, npc_config_id);
		return npc ? get_npc_display_name(npc->m_name_key) : tr("ui.npc.unknown_name");
	}

	short resolve_npc_type(const CGame* game, short npc_config_id)
	{
		const auto* npc = get_npc_config(game, npc_config_id);
		return npc ? npc->m_type : 0;
	}
}
