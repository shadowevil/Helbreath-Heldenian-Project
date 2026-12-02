// client_npc_config.h: The npc configs the server sends: their cache, names and owner types

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

class CGame;

namespace hb::client
{
	/// <summary>A dialog target is either an opaque player name or an NPC config ID.</summary>
	using npc_action_target_name = std::variant<std::string, short>;

	/// <summary>Reads one npc-config packet into the npc config list, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>npc config, cache, protocol</tags>
	bool cache_process_npc_config(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Resolves a configured NPC key with the historical 20-byte name limit and a full key fallback.</summary>
	std::string get_npc_display_name(std::string_view name_key);

	/// <summary>Returns the configured NPC's display name, or the unknown name label for a missing ID.</summary>
	/// <tags>npc config, name</tags>
	std::string get_npc_config_name_by_id(const CGame* game, short npc_config_id);

	/// <summary>Returns the configured npc's owner type, or 0 when the id has no config.</summary>
	/// <tags>npc config, owner type</tags>
	short resolve_npc_type(const CGame* game, short npc_config_id);
}
