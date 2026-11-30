#pragma once

#include <cstdint>
#include <string>
#include <string_view>

class CGame;

namespace hb::client::map_names
{
	/// <summary>A map's display name and picture index, as the client shows them.</summary>
	/// <tags>map name, map index</tags>
	struct official_map
	{
		int8_t index;     // -1 for a map without a picture of its own, and for an unknown map
		std::string name;
	};

	/// <summary>Returns the map's index and display name: the hardcoded name, overridden by the server's map config when it sent one. An unknown map shows under its own name. Names are cut to 20 bytes.</summary>
	/// <tags>map name, map index, config cache</tags>
	official_map get_official_map(const CGame* game, std::string_view map_name);

	/// <summary>Reads one map-config packet into the map display names, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>map config, display name, cache, protocol</tags>
	bool cache_process_map_config(CGame* game, char* data, uint32_t msg_size);
}
