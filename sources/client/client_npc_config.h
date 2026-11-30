// client_npc_config.h: The npc configs the server sends: their cache, names and owner types

#pragma once

#include <cstdint>
#include <string_view>

class CGame;

namespace hb::client
{
	/// <summary>Reads one npc-config packet into the npc config list, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>npc config, cache, protocol</tags>
	bool cache_process_npc_config(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Returns the configured npc's name, or "Unknown" when the id has no config.</summary>
	/// <tags>npc config, name</tags>
	std::string_view get_npc_config_name_by_id(const CGame* game, short npcConfigId);

	/// <summary>Returns the configured npc's owner type, or 0 when the id has no config.</summary>
	/// <tags>npc config, owner type</tags>
	short resolve_npc_type(const CGame* game, short npcConfigId);
}
