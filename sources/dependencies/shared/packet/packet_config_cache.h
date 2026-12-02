#pragma once

#include "packet_common.h"
#include "packet_headers.h"
#include "net_constants.h"

#include <cstdint>

#define MSGID_RESPONSE_CONFIGCACHESTATUS	0x0FA314E2

namespace hb {
namespace net {
	HB_PACK_BEGIN
	/// <summary>MsgId::RequestInitData: the client's config cache hashes, on a connection RequestInitPlayer already bound.</summary>
	/// <tags>init data, config cache, hash</tags>
	struct HB_PACKED PacketRequestInitDataHashes : packet_base {
		PacketHeader header;
		char item_config_hash[65];
		char magic_config_hash[65];
		char skill_config_hash[65];
		char npc_config_hash[65];
		char map_config_hash[65];
		char balance_config_hash[65];
		char color_palette_config_hash[65];
		char attribute_type_config_hash[65];
		char recipe_config_hash[65];
		char localization_config_hash[65];
	};

	/// <summary>The server's answer to RequestInitData: per config set, whether the client's cached copy is current (1) or is sent now (0).</summary>
	/// <tags>init data, config cache, hash</tags>
	struct HB_PACKED PacketResponseConfigCacheStatus {
		PacketHeader header;
		uint8_t item_cache_valid;
		uint8_t magic_cache_valid;
		uint8_t skill_cache_valid;
		uint8_t npc_cache_valid;
		uint8_t map_cache_valid;
		uint8_t balance_cache_valid;
		uint8_t color_palette_cache_valid;
		uint8_t attribute_type_cache_valid;
		uint8_t recipe_cache_valid;
		uint8_t localization_cache_valid;
	};

	struct HB_PACKED PacketNotifyConfigReload {
		PacketHeader header;
		uint8_t reload_items;
		uint8_t reload_magic;
		uint8_t reload_skills;
		uint8_t reload_npcs;
		uint8_t reload_maps;
		uint8_t reload_balance;
		uint8_t reload_color_palette;
		uint8_t reload_attribute_types;
		uint8_t reload_recipes;
		uint8_t reload_localization;
	};

	struct HB_PACKED PacketServerConfigUpdate {
		PacketHeader header;
		int16_t max_stats;
		int32_t max_level;
		int16_t max_bank_items;
		int16_t base_stat_value;
		int16_t max_creation_stat_value;
		int16_t creation_stat_points;
	};

	struct HB_PACKED PacketRequestConfigData {
		PacketHeader header;
		uint8_t request_items;
		uint8_t request_magic;
		uint8_t request_skills;
		uint8_t request_npcs;
		uint8_t request_maps;
		uint8_t request_balance;
		uint8_t request_color_palette;
		uint8_t request_attribute_types;
		uint8_t request_recipes;
		uint8_t request_localization;
	};

	/// <summary>MsgId::RecipeConfigContents: one page of the manufacture recipes (builditem_configs as the server loaded them), followed by recipe_count PacketRecipeConfigEntry.</summary>
	/// <tags>config cache, recipe, manufacture</tags>
	struct HB_PACKED PacketRecipeConfigHeader {
		PacketHeader header;
		uint16_t recipe_count;
		uint16_t total_recipes;
		uint16_t packet_index;
	};

	/// <summary>One manufacture recipe. The name is the key the build request names the recipe by; the product and ingredients are item ids, and an ingredient with count 0 is an empty slot.</summary>
	/// <tags>config cache, recipe, manufacture</tags>
	struct HB_PACKED PacketRecipeConfigEntry {
		uint16_t build_id;
		char name[hb::shared::limits::ItemNameLen];
		int16_t item_id;
		uint8_t made_plus;
		int16_t skill_limit;
		int16_t max_skill;
		int16_t material_id[6];
		int32_t material_count[6];
	};

	/// <summary>MsgId::LocalizationConfigContents: one page of the server's localization table, followed by entry_count entries, each a PacketLocalizationEntryHeader then key_size bytes of key and text_size bytes of UTF-8 text (no terminators).</summary>
	/// <tags>config cache, localization, server text</tags>
	struct HB_PACKED PacketLocalizationConfigHeader {
		PacketHeader header;
		uint16_t entry_count;
		uint16_t total_entries;
		uint16_t packet_index;
	};

	/// <summary>The sizes of one localization entry's key and text, which follow it.</summary>
	/// <tags>config cache, localization, server text</tags>
	struct HB_PACKED PacketLocalizationEntryHeader {
		uint16_t key_size;
		uint16_t text_size;
	};

	struct HB_PACKED PacketMapConfigHeader {
		PacketHeader header;
		uint16_t mapCount;
		uint16_t totalMaps;
		uint16_t packetIndex;
	};

	struct HB_PACKED PacketMapConfigEntry {
		char map_name[hb::shared::limits::MapNameLen];
		char display_name[hb::shared::limits::MapDisplayNameLen];
	};
	HB_PACK_END

	static_assert(sizeof(PacketRequestInitDataHashes) == 656, "PacketRequestInitDataHashes wire size changed");
	static_assert(sizeof(PacketResponseConfigCacheStatus) == sizeof(PacketHeader) + 10, "PacketResponseConfigCacheStatus wire size changed");
	static_assert(sizeof(PacketNotifyConfigReload) == sizeof(PacketHeader) + 10, "PacketNotifyConfigReload wire size changed");
	static_assert(sizeof(PacketRequestConfigData) == sizeof(PacketHeader) + 10, "PacketRequestConfigData wire size changed");
	static_assert(sizeof(PacketRecipeConfigHeader) == sizeof(PacketHeader) + 6, "PacketRecipeConfigHeader wire size changed");
	static_assert(sizeof(PacketRecipeConfigEntry) == 87, "PacketRecipeConfigEntry wire size changed");
	static_assert(sizeof(PacketLocalizationConfigHeader) == sizeof(PacketHeader) + 6, "PacketLocalizationConfigHeader wire size changed");
	static_assert(sizeof(PacketLocalizationEntryHeader) == 4, "PacketLocalizationEntryHeader wire size changed");
}
}
