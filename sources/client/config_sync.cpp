#include "config_sync.h"
#include "client_log_channels.h"
#include "client_skills.h"
#include "game.h"
#include "client_items.h"
#include "client_magic.h"
#include "map_names.h"
#include "client_npc_config.h"
#include "game_mode_manager.h"
#include "game_timer.h"
#include "local_cache_manager.h"
#include "log.h"
#include "net_constants.h"
#include "packet/shared_packets.h"

#include <cstddef>
#include <cstdint>

using namespace hb::shared::net;

namespace hb::client
{
	bool cache_process_balance_config(CGame* game, char* data, uint32_t msg_size)
	{
		if (msg_size <= sizeof(hb::net::PacketHeader)) return false;

		const char* payload = data + sizeof(hb::net::PacketHeader);
		uint32_t payload_size = msg_size - sizeof(hb::net::PacketHeader);

		LocalCacheManager::get().accumulate_packet(ConfigCacheType::BalanceConfig, data, msg_size);
		if (!LocalCacheManager::get().is_replaying())
			LocalCacheManager::get().finalize_and_save(ConfigCacheType::BalanceConfig);

		game->m_formula_engine.clear();
		if (!game->m_formula_engine.deserialize(reinterpret_cast<const uint8_t*>(payload), payload_size))
		{
			hb::logger::warn<hb::log_channel::network>("Failed to deserialize balance config");
			return false;
		}

		hb::logger::log<hb::log_channel::network>("Balance config loaded ({} bytes, {} formulas)",
			payload_size, game->m_formula_engine.formula_count());

		return true;
	}

	bool cache_process_color_palette(CGame* game, char* data, uint32_t msg_size)
	{
		LocalCacheManager::get().accumulate_packet(ConfigCacheType::ColorPalette, data, msg_size);

		constexpr size_t headerSize = sizeof(hb::net::PacketColorPaletteConfigHeader);
		constexpr size_t entrySize = sizeof(hb::net::PacketColorPaletteConfigEntry);

		if (msg_size < headerSize) return false;

		const auto* pktHeader = reinterpret_cast<const hb::net::PacketColorPaletteConfigHeader*>(data);
		uint16_t colorCount = pktHeader->colorCount;
		uint16_t totalColors = pktHeader->totalColors;

		if (msg_size < headerSize + colorCount * entrySize) return false;

		const auto* entries = reinterpret_cast<const hb::net::PacketColorPaletteConfigEntry*>(data + headerSize);

		for (uint16_t i = 0; i < colorCount; i++)
		{
			uint8_t id = entries[i].colorId;
			game->m_color_palette[id] = hb::shared::render::Color(entries[i].r, entries[i].g, entries[i].b);
		}

		// The server fills each packet but the last to its config page (hb::shared::limits::ConfigPageSize)
		constexpr size_t config_page_size = hb::shared::limits::ConfigPageSize;
		size_t entriesProcessed = pktHeader->packetIndex * ((config_page_size - headerSize) / entrySize) + colorCount;

		if (entriesProcessed >= totalColors && !LocalCacheManager::get().is_replaying())
		{
			LocalCacheManager::get().finalize_and_save(ConfigCacheType::ColorPalette);
		}

		game->m_color_palette_loaded = true;
		hb::logger::log<hb::log_channel::network>("Color palette loaded ({} entries in packet, {} total)", colorCount, totalColors);

		return true;
	}

	bool cache_process_attribute_types(CGame* game, char* data, uint32_t msg_size)
	{
		LocalCacheManager::get().accumulate_packet(ConfigCacheType::AttributeTypes, data, msg_size);

		constexpr size_t headerSize = sizeof(hb::net::PacketAttributeTypeConfigHeader);

		if (msg_size < headerSize) return false;

		const auto* pktHeader = reinterpret_cast<const hb::net::PacketAttributeTypeConfigHeader*>(data);
		uint16_t entryCount = pktHeader->entryCount;
		uint8_t entryType = pktHeader->entryType;

		if (entryType == 0)
		{
			constexpr size_t entrySize = sizeof(hb::net::PacketAttributePrefixTypeEntry);
			if (msg_size < headerSize + entryCount * entrySize) return false;

			const auto* entries = reinterpret_cast<const hb::net::PacketAttributePrefixTypeEntry*>(data + headerSize);
			for (uint16_t i = 0; i < entryCount; i++)
			{
				if (entries[i].prefix_id < 16)
					game->m_prefix_multiplier[entries[i].prefix_id] = entries[i].multiplier;
			}
		}
		else if (entryType == 1)
		{
			constexpr size_t entrySize = sizeof(hb::net::PacketAttributeSecondaryTypeEntry);
			if (msg_size < headerSize + entryCount * entrySize) return false;

			const auto* entries = reinterpret_cast<const hb::net::PacketAttributeSecondaryTypeEntry*>(data + headerSize);
			for (uint16_t i = 0; i < entryCount; i++)
			{
				if (entries[i].secondary_id < 16)
					game->m_secondary_multiplier[entries[i].secondary_id] = entries[i].multiplier;
			}
		}

		if (!LocalCacheManager::get().is_replaying())
		{
			// The prefix and secondary types arrive as separate packets; the cache is finalized after the secondary one
			if (entryType == 1)
				LocalCacheManager::get().finalize_and_save(ConfigCacheType::AttributeTypes);
		}

		game->m_attribute_types_loaded = true;
		hb::logger::log<hb::log_channel::network>("Attribute types loaded (type={}, {} entries)", entryType, entryCount);

		return true;
	}

	bool ensure_config_loaded(CGame* game, ConfigCacheType config)
	{
		const int type = static_cast<int>(config);
		bool loaded = false;
		switch (type) {
		case 0: // Items
			for (int i = 1; i < 5000; i++) { if (game->m_item_config_list[i]) { loaded = true; break; } }
			break;
		case 1: // Magic
			for (int i = 0; i < hb::shared::limits::MaxMagicType; i++) { if (game->m_magic_cfg_list[i]) { loaded = true; break; } }
			break;
		case 2: // Skills
			for (int i = 0; i < hb::shared::limits::MaxSkillType; i++) { if (game->m_skill_cfg_list[i]) { loaded = true; break; } }
			break;
		case 3: // Npcs
			for (int i = 0; i < hb::shared::limits::MaxNpcConfigs; i++) { if (game->m_npc_config_list[i].valid) { loaded = true; break; } }
			break;
		case 4: // Maps
			loaded = !game->m_map_display_names.empty();
			break;
		}

		if (loaded) {
			game->m_config_retry[type] = CGame::ConfigRetryLevel::None;
			return true;
		}

		switch (game->m_config_retry[type]) {
		case CGame::ConfigRetryLevel::None:
			if (try_replay_cache_for_config(game, type)) {
				return true;
			}
			game->m_config_retry[type] = CGame::ConfigRetryLevel::CacheTried;
			return false;

		case CGame::ConfigRetryLevel::CacheTried:
			request_configs_from_server(game, type == 0, type == 1, type == 2, type == 3, type == 4);
			game->m_config_retry[type] = CGame::ConfigRetryLevel::ServerRequested;
			game->m_config_request_time = GameClock::get_time_ms();
			return false;

		case CGame::ConfigRetryLevel::ServerRequested:
			if (GameClock::get_time_ms() - game->m_config_request_time > CGame::CONFIG_REQUEST_TIMEOUT_MS) {
				game->m_config_retry[type] = CGame::ConfigRetryLevel::Failed;
				game->change_game_mode(GameMode::ConnectionLost);
			}
			return false;

		case CGame::ConfigRetryLevel::Failed:
			return false;
		}
		return false;
	}

	bool try_replay_cache_for_config(CGame* game, int type)
	{
		struct ReplayCtx { CGame* game; };
		ReplayCtx ctx{ game };

		ConfigCacheType cacheType = static_cast<ConfigCacheType>(type);

		switch (type) {
		case 0:
			return LocalCacheManager::get().replay_from_cache(cacheType,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_item_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
		case 1:
			return LocalCacheManager::get().replay_from_cache(cacheType,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_magic_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
		case 2:
			return LocalCacheManager::get().replay_from_cache(cacheType,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_skill_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
		case 3:
			return LocalCacheManager::get().replay_from_cache(cacheType,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::cache_process_npc_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
		case 4:
			return LocalCacheManager::get().replay_from_cache(cacheType,
				[](char* p, uint32_t s, void* c) -> bool {
					return hb::client::map_names::cache_process_map_config(static_cast<ReplayCtx*>(c)->game, p, s);
				}, &ctx);
		}
		return false;
	}

	void request_configs_from_server(CGame* game, bool items, bool magic, bool skills, bool npcs, bool maps, bool balance, bool color_palette, bool attribute_types)
	{
		hb::net::PacketRequestConfigData pkt{};
		pkt.header.msg_id = MsgId::RequestConfigData;
		pkt.header.msg_type = 0;
		pkt.requestItems = items ? 1 : 0;
		pkt.requestMagic = magic ? 1 : 0;
		pkt.requestSkills = skills ? 1 : 0;
		pkt.requestNpcs = npcs ? 1 : 0;
		pkt.requestMaps = maps ? 1 : 0;
		pkt.requestBalance = balance ? 1 : 0;
		pkt.requestColorPalette = color_palette ? 1 : 0;
		pkt.requestAttributeTypes = attribute_types ? 1 : 0;
		game->send_game_packet_raw(reinterpret_cast<const char*>(&pkt), sizeof(pkt), false);
	}

	void check_configs_ready_and_enter_game(CGame* game)
	{
		if (game->m_configs_ready) return;

		bool has_items = false, has_magic = false, has_skills = false, has_npcs = false;
		for (int i = 1; i < 5000; i++) { if (game->m_item_config_list[i]) { has_items = true; break; } }
		for (int i = 0; i < hb::shared::limits::MaxMagicType; i++) { if (game->m_magic_cfg_list[i]) { has_magic = true; break; } }
		for (int i = 0; i < hb::shared::limits::MaxSkillType; i++) { if (game->m_skill_cfg_list[i]) { has_skills = true; break; } }
		for (int i = 0; i < hb::shared::limits::MaxNpcConfigs; i++) { if (game->m_npc_config_list[i].valid) { has_npcs = true; break; } }
		bool has_maps = !game->m_map_display_names.empty();

		if (has_items && has_magic && has_skills && has_npcs && has_maps) {
			game->m_configs_ready = true;
			if (game->m_init_data_ready) {
				GameModeManager::clear_overlay();
			}
		}
	}
}
