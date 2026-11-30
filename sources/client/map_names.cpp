#include "map_names.h"
#include "fixed_text.h"
#include "game.h"
#include "lan_eng.h"
#include "local_cache_manager.h"
#include "packet/shared_packets.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace hb::client::map_names
{
	/// <summary>The most bytes of a map name the client shows.</summary>
	constexpr size_t max_name_length = 20;

	/// <summary>A map the client knows by name: the key the server sends, its display name and its index in the map picture sheet.</summary>
	/// <tags>map name, map index, hardcoded maps</tags>
	struct hardcoded_map
	{
		std::string_view key;
		std::string_view name;
		int8_t index;     // -1 when the map has no picture of its own
	};

	/// <summary>Finds a map in the client's hardcoded list.</summary>
	/// <tags>map name, map index, hardcoded maps</tags>
	/// <returns>The entry, or nullptr when the map is not in the list.</returns>
	static const hardcoded_map* find_hardcoded_map(std::string_view map_name)
	{
		static constexpr std::array<hardcoded_map, 79> maps = {{
			{ "middleland", GET_OFFICIAL_MAP_NAME28, 4 },	// Middleland
			{ "huntzone3", GET_OFFICIAL_MAP_NAME31, 0 },	// Death Valley
			{ "huntzone1", GET_OFFICIAL_MAP_NAME29, 1 },	// Rocky Highland
			{ "elvuni", GET_OFFICIAL_MAP_NAME57, 2 },	// Eldiniel Garden
			{ "elvine", GET_OFFICIAL_MAP_NAME24, 3 },	// Elvine City
			{ "elvfarm", GET_OFFICIAL_MAP_NAME2, 5 },	// Elvine Farm
			{ "arefarm", GET_OFFICIAL_MAP_NAME1, 6 },	// Aresden Farm
			{ "default", GET_OFFICIAL_MAP_NAME3, 7 },	// Beginner Zone
			{ "huntzone4", GET_OFFICIAL_MAP_NAME32, 8 },	// Silent Wood
			{ "huntzone2", GET_OFFICIAL_MAP_NAME30, 9 },	// Eternal Field
			{ "areuni", GET_OFFICIAL_MAP_NAME56, 10 },	// Aresien Garden
			{ "aresden", GET_OFFICIAL_MAP_NAME22, 11 },	// Aresden City
			{ "dglv2", GET_OFFICIAL_MAP_NAME25, 12 },	// Dungeon L2
			{ "dglv3", GET_OFFICIAL_MAP_NAME26, 13 },	// Dungeon L3
			{ "dglv4", GET_OFFICIAL_MAP_NAME53, 14 },	// Dungeon L4
			{ "elvined1", GET_OFFICIAL_MAP_NAME23, 15 },	// Elvine Dungeon
			{ "aresdend1", GET_OFFICIAL_MAP_NAME21, 16 },	// Aresden Dungeon
			{ "bisle", GET_OFFICIAL_MAP_NAME27, 17 },	// Bleeding Island
			{ "toh1", GET_OFFICIAL_MAP_NAME60, 18 },	// Tower of Hell 1
			{ "toh2", GET_OFFICIAL_MAP_NAME61, 19 },	// Tower of Hell 2
			{ "toh3", GET_OFFICIAL_MAP_NAME62, 20 },	// Tower of Hell 3
			{ "middled1x", GET_OFFICIAL_MAP_NAME58, 21 },	// Middleland Mine
			{ "middled1n", GET_OFFICIAL_MAP_NAME59, 22 },	// Middleland Dungeon
			{ "2ndmiddle", GET_OFFICIAL_MAP_NAME65, 23 },	// Promiseland
			{ "icebound", GET_OFFICIAL_MAP_NAME66, 24 },	// Ice Map
			{ "druncncity", GET_OFFICIAL_MAP_NAME70, 25 },	// Snoopy: Apocalypse maps
			{ "inferniaA", GET_OFFICIAL_MAP_NAME71, 26 },
			{ "inferniaB", GET_OFFICIAL_MAP_NAME72, 27 },
			{ "maze", GET_OFFICIAL_MAP_NAME73, 28 },
			{ "procella", GET_OFFICIAL_MAP_NAME74, 29 },
			{ "abaddon", GET_OFFICIAL_MAP_NAME75, 30 },
			{ "BtField", GET_OFFICIAL_MAP_NAME76, 35 },
			{ "GodH", GET_OFFICIAL_MAP_NAME77, 36 },
			{ "HRampart", GET_OFFICIAL_MAP_NAME78, 37 },
			{ "cityhall_1", GET_OFFICIAL_MAP_NAME35, -1 },	// Aresden Cityhall
			{ "cityhall_2", GET_OFFICIAL_MAP_NAME36, -1 },	// Elvine Cityhall
			{ "gldhall_1", GET_OFFICIAL_MAP_NAME37, -1 },	// Aresden Guildhall
			{ "gldhall_2", GET_OFFICIAL_MAP_NAME38, -1 },	// Elvine Guildhall
			{ "bsmith_1", GET_OFFICIAL_MAP_NAME33, -1 },	// Aresden Blacksmith
			{ "bsmith_1f", GET_OFFICIAL_MAP_NAME33, -1 },	// Aresden Blacksmith
			{ "bsmith_2", GET_OFFICIAL_MAP_NAME34, -1 },	// Elvine Blacksmith
			{ "bsmith_2f", GET_OFFICIAL_MAP_NAME34, -1 },	// Elvine Blacksmith
			{ "gshop_1", GET_OFFICIAL_MAP_NAME39, -1 },	// Aresden Shop
			{ "gshop_1f", GET_OFFICIAL_MAP_NAME39, -1 },	// Aresden Shop
			{ "gshop_2", GET_OFFICIAL_MAP_NAME40, -1 },	// Elvine Shop
			{ "gshop_2f", GET_OFFICIAL_MAP_NAME40, -1 },	// Elvine Shop
			{ "wrhus_1", GET_OFFICIAL_MAP_NAME43, -1 },	// Aresden Warehouse
			{ "wrhus_1f", GET_OFFICIAL_MAP_NAME43, -1 },	// Aresden Warehouse
			{ "wrhus_2", GET_OFFICIAL_MAP_NAME44, -1 },	// Elvine Warehouse
			{ "wrhus_2f", GET_OFFICIAL_MAP_NAME44, -1 },	// Elvine Warehouse
			{ "arewrhus", GET_OFFICIAL_MAP_NAME45, -1 },	// Aresden Warehouse
			{ "elvwrhus", GET_OFFICIAL_MAP_NAME46, -1 },	// Elvine Warehouse
			{ "wzdtwr_1", GET_OFFICIAL_MAP_NAME41, -1 },	// Magic Tower
			{ "wzdtwr_2", GET_OFFICIAL_MAP_NAME42, -1 },	// Magic Tower
			{ "cath_1", GET_OFFICIAL_MAP_NAME47, -1 },	// Aresien Church
			{ "cath_2", GET_OFFICIAL_MAP_NAME48, -1 },	// Eldiniel Church
			{ "resurr1", GET_OFFICIAL_MAP_NAME54, -1 },	// Revival Zone
			{ "resurr2", GET_OFFICIAL_MAP_NAME55, -1 },	// Revival Zone
			{ "arebrk11", GET_OFFICIAL_MAP_NAME4, -1 },	// Aresden Barrack 1
			{ "arebrk12", GET_OFFICIAL_MAP_NAME5, -1 },	// Aresden Barrack 1
			{ "arebrk21", GET_OFFICIAL_MAP_NAME6, -1 },	// Aresden Barrack 2
			{ "arebrk22", GET_OFFICIAL_MAP_NAME7, -1 },	// Aresden Barrack 2
			{ "elvbrk11", GET_OFFICIAL_MAP_NAME8, -1 },	// Elvine Barrack 1
			{ "elvbrk12", GET_OFFICIAL_MAP_NAME9, -1 },	// Elvine Barrack 1
			{ "elvbrk21", GET_OFFICIAL_MAP_NAME10, -1 },	// Elvine Barrack 2
			{ "elvbrk22", GET_OFFICIAL_MAP_NAME11, -1 },	// Elvine Barrack 2
			{ "fightzone1", GET_OFFICIAL_MAP_NAME12, -1 },	// Arena 1
			{ "fightzone2", GET_OFFICIAL_MAP_NAME13, -1 },	// Arena 2
			{ "fightzone3", GET_OFFICIAL_MAP_NAME14, -1 },	// Arena 3
			{ "fightzone4", GET_OFFICIAL_MAP_NAME15, -1 },	// Arena 4
			{ "fightzone5", GET_OFFICIAL_MAP_NAME16, -1 },	// Arena 5
			{ "fightzone6", GET_OFFICIAL_MAP_NAME17, -1 },	// Arena 6
			{ "fightzone7", GET_OFFICIAL_MAP_NAME18, -1 },	// Arena 7
			{ "fightzone8", GET_OFFICIAL_MAP_NAME19, -1 },	// Arena 8
			{ "fightzone9", GET_OFFICIAL_MAP_NAME20, -1 },	// Arena 9
			{ "arejail", GET_OFFICIAL_MAP_NAME63, -1 },	// Aresden Jail
			{ "elvjail", GET_OFFICIAL_MAP_NAME64, -1 },	// Elvine Jail
			{ "CmdHall_1", GET_OFFICIAL_MAP_NAME79, -1 },	// Snoopy: Commander Halls
			{ "CmdHall_2", GET_OFFICIAL_MAP_NAME79, -1 },
		}};

		const auto it = std::ranges::find_if(maps, [map_name](const hardcoded_map& map) { return map_name == map.key; });
		return it != maps.end() ? &*it : nullptr;
	}

	official_map get_official_map(const CGame* game, std::string_view map_name)
	{
		official_map result{ -1, std::string(map_name.substr(0, max_name_length)) };
		if (const hardcoded_map* map = find_hardcoded_map(map_name))
		{
			result.index = map->index;
			result.name = map->name.substr(0, max_name_length);
		}

		auto it = game->m_map_display_names.find(std::string(map_name));
		if (it != game->m_map_display_names.end() && !it->second.empty())
		{
			result.name = std::string_view(it->second).substr(0, max_name_length);
		}
		return result;
	}

	bool cache_process_map_config(CGame* game, char* data, uint32_t msg_size)
	{
		LocalCacheManager::get().accumulate_packet(ConfigCacheType::Maps, data, msg_size);

		constexpr size_t headerSize = sizeof(hb::net::PacketMapConfigHeader);
		constexpr size_t entrySize = sizeof(hb::net::PacketMapConfigEntry);

		if (msg_size < headerSize) {
			return false;
		}

		const auto* pktHeader = reinterpret_cast<const hb::net::PacketMapConfigHeader*>(data);
		uint16_t mapCount = pktHeader->mapCount;
		uint16_t totalMaps = pktHeader->totalMaps;

		if (msg_size < headerSize + (mapCount * entrySize)) {
			return false;
		}

		const auto* entries = reinterpret_cast<const hb::net::PacketMapConfigEntry*>(data + headerSize);

		for (uint16_t i = 0; i < mapCount; i++) {
			const auto& entry = entries[i];
			std::string map_name(hb::client::read_fixed_text(entry.map_name));
			std::string display_name(hb::client::read_fixed_text(entry.display_name));
			if (!map_name.empty() && !display_name.empty()) {
				game->m_map_display_names[map_name] = display_name;
			}
		}

		if (pktHeader->packetIndex == 0) game->m_map_configs_received = 0;
		game->m_map_configs_received += mapCount;

		if (game->m_map_configs_received >= totalMaps && !LocalCacheManager::get().is_replaying()) {
			LocalCacheManager::get().finalize_and_save(ConfigCacheType::Maps);
		}

		return true;
	}
}
