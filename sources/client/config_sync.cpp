#include "config_sync.h"
#include "build_item_manager.h"
#include "client_log_channels.h"
#include "client_skills.h"
#include "game.h"
#include "net_link.h"
#include "client_items.h"
#include "client_magic.h"
#include "map_names.h"
#include "client_npc_config.h"
#include "game_mode_manager.h"
#include "game_timer.h"
#include "local_cache_manager.h"
#include "log.h"
#include "localization.h"
#include "net_constants.h"
#include "network_message_manager.h"
#include "packet/shared_packets.h"
#include "overlay_connection_lost.h"
#include "screen_on_game.h"
#include "server_text.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>

using namespace hb::shared::net;

namespace hb::client
{
	bool cache_process_balance_config(CGame* game, char* data, uint32_t msg_size)
	{
		if (msg_size <= sizeof(hb::net::PacketHeader)) return false;

		const char* payload = data + sizeof(hb::net::PacketHeader);
		uint32_t payload_size = msg_size - sizeof(hb::net::PacketHeader);

		if (!game->m_formula_engine.deserialize(reinterpret_cast<const uint8_t*>(payload), payload_size))
		{
			hb::logger::warn<hb::log_channel::network>("Failed to deserialize balance config");
			return false;
		}

		record_config_page(game, ConfigCacheType::BalanceConfig, { 0, 1, 1 }, data, msg_size);
		hb::logger::log<hb::log_channel::network>("Balance config loaded ({} bytes, {} formulas)",
			payload_size, game->m_formula_engine.formula_count());

		return true;
	}

	bool cache_process_color_palette(CGame* game, char* data, uint32_t msg_size)
	{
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
			game->m_color_palette.set(id, hb::shared::render::Color(entries[i].r, entries[i].g, entries[i].b));
		}

		record_config_page(game, ConfigCacheType::ColorPalette, { pktHeader->packetIndex, colorCount, totalColors }, data, msg_size);
		hb::logger::log<hb::log_channel::network>("Color palette loaded ({} entries in packet, {} total)", colorCount, totalColors);

		return true;
	}

	/// <summary>Discards incomplete affix data without touching the published multipliers.</summary>
	static void discard_affix_download(CGame& game)
	{
		constexpr auto type = ConfigCacheType::AttributeTypes;
		auto& progress = game.m_config_progress.of(type);
		progress.next_page = 0;
		progress.received = 0;
		game.m_affix_multiplier_download = {};
		LocalCacheManager::get().reset_accumulator(type);
	}

	/// <summary>Replaces both affix arrays after a complete network delivery or cache replay.</summary>
	static void publish_affix_download(CGame& game)
	{
		namespace half = hb::net::attribute_type_half;
		std::ranges::copy(game.m_affix_multiplier_download[half::prefix], game.m_prefix_multiplier);
		std::ranges::copy(game.m_affix_multiplier_download[half::secondary], game.m_secondary_multiplier);
	}

	/// <summary>Stages one exact affix multiplier half in prefix-then-secondary cache order.</summary>
	bool cache_process_attribute_types(CGame* game, char* data, uint32_t msg_size)
	{
		using hb::net::PacketAttributeTypeConfigHeader;
		using hb::net::PacketAttributeTypeEntry;
		namespace half = hb::net::attribute_type_half;
		constexpr auto type = ConfigCacheType::AttributeTypes;
		const auto& progress = game->m_config_progress.of(type);
		const bool replaying = LocalCacheManager::get().is_replaying();
		const auto* header = hb::net::PacketCast<PacketAttributeTypeConfigHeader>(data, msg_size);
		if (!header || header->header.msg_id != hb::shared::net::MsgId::AttributeTypeConfigContents
			|| header->header.msg_type != hb::shared::net::MsgType::Confirm
			|| header->entry_count != header->total_entries || header->packet_index != 0
			|| header->entry_type > half::secondary
			|| msg_size != sizeof(*header) + header->entry_count * sizeof(PacketAttributeTypeEntry)
			|| (header->entry_type == half::secondary && progress.next_page != half::secondary)
			|| (replaying && (progress.complete || header->entry_type != progress.next_page)))
		{
			discard_affix_download(*game);
			return false;
		}

		if (header->entry_type == half::prefix)
			game->m_affix_multiplier_download = {};
		auto& multipliers = game->m_affix_multiplier_download[header->entry_type];
		const auto* entries = reinterpret_cast<const PacketAttributeTypeEntry*>(data + sizeof(*header));
		for (std::uint16_t i = 0; i < header->entry_count; ++i)
		{
			if (entries[i].type_id < std::size(multipliers))
				multipliers[entries[i].type_id] = entries[i].multiplier;
		}

		// Each half has packet_index 0 on the wire; the cache counts the two halves as pages.
		record_config_page(game, type, { header->entry_type, 1, 2 }, data, msg_size);
		if (!replaying && header->entry_type == half::secondary)
			publish_affix_download(*game);
		hb::logger::log<hb::log_channel::network>("Attribute types loaded (type={}, {} entries)",
			header->entry_type, header->entry_count);
		return true;
	}

	void record_config_page(CGame* game, ConfigCacheType type, const config_page& page, const char* data, uint32_t msg_size)
	{
		auto& cache = LocalCacheManager::get();
		auto& set = game->m_config_progress.of(type);
		if (page.index == 0)
		{
			cache.reset_accumulator(type);
			set.next_page = 0;
			set.received = 0;
		}
		else if (page.index != set.next_page)
		{
			set.next_page = 0;   // only a new send, from its first page, can complete the set
			return;
		}

		cache.accumulate_packet(type, data, msg_size);
		set.next_page++;
		set.received += page.count;
		if (set.received < page.total) return;

		set.complete = true;
		set.next_page = 0;
		cache.finalize_and_save(type);
	}

	void begin_config_wait(CGame* game, hb::shared::localization_language language)
	{
		NetworkMessageHandlers::clear_pending_notices();
		server_text::clear();
		game->m_init_data_ready = false;
		game->m_configs_ready = false;
		game->m_config_progress = {};
		game->m_config_progress.localization_language = language;
		game->m_config_progress.last_wait_check_ms = GameClock::get_time_ms();
		game->m_config_request_time = game->m_config_progress.last_wait_check_ms;
	}

	bool ensure_config_loaded(CGame* game, ConfigCacheType config)
	{
		const int type = static_cast<int>(config);
		if (game->m_config_progress.of(config).complete) {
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
			request_configs_from_server(game, config == ConfigCacheType::Items, config == ConfigCacheType::Magic,
				config == ConfigCacheType::Skills, config == ConfigCacheType::Npcs);
			game->m_config_retry[type] = CGame::ConfigRetryLevel::ServerRequested;
			game->m_config_request_time = GameClock::get_time_ms();
			return false;

		case CGame::ConfigRetryLevel::ServerRequested:
			if (GameClock::get_time_ms() - game->m_config_request_time > CGame::CONFIG_REQUEST_TIMEOUT_MS) {
				game->m_config_retry[type] = CGame::ConfigRetryLevel::Failed;
				hb::client::change_game_mode(game, GameMode::ConnectionLost);
			}
			return false;

		case CGame::ConfigRetryLevel::Failed:
			return false;
		}
		return false;
	}

	using config_processor = bool (*)(CGame* game, char* data, uint32_t msg_size);

	/// <summary>The function that reads a page of each config set, indexed by ConfigCacheType.</summary>
	/// <tags>config, cache replay</tags>
	static constexpr std::array<config_processor, static_cast<std::size_t>(ConfigCacheType::COUNT)> config_processors
	{
		cache_process_item_config, cache_process_magic_config, cache_process_skill_config, cache_process_npc_config,
		cache_process_balance_config, cache_process_color_palette, cache_process_attribute_types,
		cache_process_recipe_config, server_text::cache_process_localization_config
	};

	/// <summary>Reads a config set back from its local cache; returns whether every page of it was there.</summary>
	/// <tags>config, cache replay</tags>
	static bool replay_config_set(CGame* game, ConfigCacheType type)
	{
		struct replay_context { CGame* game; config_processor process; };
		replay_context context{ game, config_processors[static_cast<std::size_t>(type)] };
		auto& progress = game->m_config_progress.of(type);
		progress = {};
		const bool replayed = LocalCacheManager::get().replay_from_cache(type, [](char* data, uint32_t size, void* ctx)
		{
			auto* replay = static_cast<replay_context*>(ctx);
			return replay->process(replay->game, data, size);
		}, &context);
		if (!replayed) progress = {};
		if (type == ConfigCacheType::Localization)
		{
			server_text::finish_cache_replay(progress.complete);
			if (!progress.complete) progress = {};
		}
		else if (type == ConfigCacheType::Npcs)
		{
			if (progress.complete) game->m_npc_config_download.publish(game->m_npc_config_list);
			else game->m_npc_config_download.reject_page(progress);
		}
		else if (type == ConfigCacheType::Items)
		{
			if (progress.complete) game->m_item_config_download.publish(game->m_item_config_list);
			else game->m_item_config_download.reject_page(progress);
		}
		else if (type == ConfigCacheType::AttributeTypes)
		{
			if (progress.complete) publish_affix_download(*game);
			else discard_affix_download(*game);
		}
		return progress.complete;
	}

	bool try_replay_cache_for_config(CGame* game, int type)
	{
		return replay_config_set(game, static_cast<ConfigCacheType>(type));
	}

	void request_configs_from_server(CGame* game, bool items, bool magic, bool skills, bool npcs, bool balance, bool color_palette, bool attribute_types, bool recipes, bool localization)
	{
		hb::net::PacketRequestConfigData pkt{};
		pkt.header.msg_id = MsgId::RequestConfigData;
		pkt.header.msg_type = 0;
		pkt.request_items = items ? 1 : 0;
		pkt.request_magic = magic ? 1 : 0;
		pkt.request_skills = skills ? 1 : 0;
		pkt.request_npcs = npcs ? 1 : 0;
		pkt.request_balance = balance ? 1 : 0;
		pkt.request_color_palette = color_palette ? 1 : 0;
		pkt.request_attribute_types = attribute_types ? 1 : 0;
		pkt.request_recipes = recipes ? 1 : 0;
		pkt.request_localization = localization ? 1 : 0;
		pkt.localization_language = game->m_config_progress.localization_language;
		hb::client::send_game_packet_raw(game, reinterpret_cast<const char*>(&pkt), sizeof(pkt), false);
	}

	void check_configs_ready_and_enter_game(CGame* game)
	{
		NetworkMessageHandlers::flush_pending_notices(game);
		if (game->m_configs_ready) return;

		game->m_config_request_time = GameClock::get_time_ms(); // configs still arrive: the wait starts over

		if (std::ranges::all_of(game->m_config_progress.sets, &config_progress::set_progress::complete)) {
			game->m_configs_ready = true;
			if (game->m_init_data_ready)
			{
				map_names::show_current_map(*game);
				GameModeManager::clear_overlay();
			}
		}
	}

	void check_config_wait(CGame* game)
	{
		if ((game->m_configs_ready && game->m_init_data_ready) || game->m_config_request_time == 0) return;

		// A main thread that did not run could not dispatch what the server sent, so that time is no wait for the server
		constexpr uint32_t stall_ms = 1000;
		const std::optional<uint32_t> last_read = game->game_link().last_read_ms();   // before now: a later stamp would wrap the difference
		const uint32_t now = GameClock::get_time_ms();
		const bool stalled = now - game->m_config_progress.last_wait_check_ms > stall_ms;
		game->m_config_progress.last_wait_check_ms = now;
		if (stalled || game->game_link().has_queued_events()) {
			game->m_config_request_time = now;
			return;
		}

		if (last_read && now - *last_read < now - game->m_config_request_time) game->m_config_request_time = *last_read;

		if (GameModeManager::is_transitioning()) return; // an overlay opened now would outlive the screen being left
		if (now - game->m_config_request_time <= CGame::CONFIG_REQUEST_TIMEOUT_MS) return;

		game->m_config_request_time = 0;
		if (GameModeManager::overlay_is<Overlay_ConnectionLost>()) return;
		game->game_link().close();
		hb::client::change_game_mode(game, GameMode::ConnectionLost);
	}

	/// <summary>Replays a config set the server calls valid; returns whether it must be asked of the server.</summary>
	/// <tags>config, cache replay, login</tags>
	static bool replay_or_need(CGame* game, ConfigCacheType type, bool cache_valid)
	{
		const bool loaded = cache_valid && replay_config_set(game, type);

		const auto index = static_cast<std::size_t>(type);
		if (index < std::size(game->m_config_retry)) {
			game->m_config_retry[index] = loaded ? CGame::ConfigRetryLevel::None : CGame::ConfigRetryLevel::ServerRequested;
		}
		return !loaded;
	}

	/// <summary>Drops every config set left from a previous login.</summary>
	/// <tags>config, login, relogin</tags>
	static void clear_config_sets(CGame* game)
	{
		game->m_item_config_list = {};
		game->m_item_config_download = {};
		for (auto& magic : game->m_magic_cfg_list) magic.reset();
		for (auto& skill : game->m_skill_cfg_list) skill.reset();
		game->m_npc_config_list = {};
		game->m_npc_config_download = {};
		game->m_formula_engine.clear();
		game->m_color_palette.clear();
		std::ranges::fill(game->m_prefix_multiplier, uint8_t{ 0 });
		std::ranges::fill(game->m_secondary_multiplier, uint8_t{ 0 });
		discard_affix_download(*game);
		build_item_manager::get().clear_recipes();
		server_text::clear();
		game->m_config_progress.sets = {};
	}

	void config_cache_status_handler(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* cachePkt = hb::net::PacketCast<hb::net::PacketResponseConfigCacheStatus>(data, msg_size);
		if (!cachePkt) return;

		clear_config_sets(game);

		const bool need_items = replay_or_need(game, ConfigCacheType::Items, cachePkt->item_cache_valid != 0);
		const bool need_magic = replay_or_need(game, ConfigCacheType::Magic, cachePkt->magic_cache_valid != 0);
		const bool need_skills = replay_or_need(game, ConfigCacheType::Skills, cachePkt->skill_cache_valid != 0);
		const bool need_npcs = replay_or_need(game, ConfigCacheType::Npcs, cachePkt->npc_cache_valid != 0);
		const bool need_balance = replay_or_need(game, ConfigCacheType::BalanceConfig, cachePkt->balance_cache_valid != 0);
		const bool need_color_palette = replay_or_need(game, ConfigCacheType::ColorPalette, cachePkt->color_palette_cache_valid != 0);
		const bool need_attribute_types = replay_or_need(game, ConfigCacheType::AttributeTypes, cachePkt->attribute_type_cache_valid != 0);
		const bool need_recipes = replay_or_need(game, ConfigCacheType::Recipes, cachePkt->recipe_cache_valid != 0);
		const bool need_localization = cachePkt->localization_cache_valid != 0
			&& !replay_config_set(game, ConfigCacheType::Localization);

		if (need_items || need_magic || need_skills || need_npcs || need_balance || need_color_palette || need_attribute_types
			|| need_recipes || need_localization) {
			hb::client::request_configs_from_server(game, need_items, need_magic, need_skills, need_npcs, need_balance,
				need_color_palette, need_attribute_types, need_recipes, need_localization);
		}
		check_configs_ready_and_enter_game(game);
	}

	/// <summary>Forgets what has arrived of a config set the server is about to send again.</summary>
	/// <tags>config, reload</tags>
	static void begin_config_resend(CGame* game, ConfigCacheType type)
	{
		game->m_config_progress.of(type) = {};
		game->m_config_progress.of(type).complete = game->m_configs_ready;   // during play the old configs serve while replacements arrive
	}

	void config_reload_handler(CGame* game, char* data, uint32_t msg_size)
	{
		const auto* reloadPkt = hb::net::PacketCast<hb::net::PacketNotifyConfigReload>(data, msg_size);
		if (!reloadPkt) return;

		if (reloadPkt->reload_items)
			begin_config_resend(game, ConfigCacheType::Items);
		if (reloadPkt->reload_magic)
			begin_config_resend(game, ConfigCacheType::Magic);
		if (reloadPkt->reload_skills)
			begin_config_resend(game, ConfigCacheType::Skills);
		if (reloadPkt->reload_npcs)
			begin_config_resend(game, ConfigCacheType::Npcs);
		if (reloadPkt->reload_balance) {
			begin_config_resend(game, ConfigCacheType::BalanceConfig);
			game->m_formula_engine.clear();
		}
		if (reloadPkt->reload_color_palette)
			begin_config_resend(game, ConfigCacheType::ColorPalette);
		if (reloadPkt->reload_attribute_types)
		{
			begin_config_resend(game, ConfigCacheType::AttributeTypes);
			discard_affix_download(*game);
		}
		if (reloadPkt->reload_recipes)
			begin_config_resend(game, ConfigCacheType::Recipes);
		if (reloadPkt->reload_localization)
		{
			game->m_config_progress.of(ConfigCacheType::Localization) = {};
		}

		hb::client::set_top_msg(game, hb::client::tr("notice.config.reload_started"), 5);
	}

	void config_page_handler(CGame* game, ConfigCacheType type, char* data, uint32_t msg_size)
	{
		const auto index = static_cast<std::size_t>(type);
		const bool accepted = config_processors[index](game, data, msg_size);
		if (accepted && type == ConfigCacheType::Localization && game->m_configs_ready && game->m_init_data_ready)
		{
			const auto& progress = game->m_config_progress.of(type);
			if (progress.complete && progress.next_page == 0)
				game->m_map_message = map_names::get_display_title(game->m_map_name);
		}
		if (index < std::size(game->m_config_retry)) game->m_config_retry[index] = CGame::ConfigRetryLevel::None;
		check_configs_ready_and_enter_game(game);
	}
}
