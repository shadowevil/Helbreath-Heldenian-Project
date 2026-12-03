// config_sync.h: Keeps the client's configs in step with the server: local cache replay, server requests, readiness

#pragma once

#include "local_cache_manager.h"
#include "game/localization_language.h"
#include "packet/packet_notify.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

class CGame;

namespace hb::client
{
	/// <summary>One page of a config set: its place in the send, its entries and the entries of the whole set.</summary>
	/// <tags>config, page, protocol</tags>
	struct config_page
	{
		uint32_t index = 0;
		uint32_t count = 0;
		uint32_t total = 0;
	};

	/// <summary>How much of each config set has arrived since the login, and when the wait for them was last checked.</summary>
	/// <tags>config, login, page, readiness</tags>
	struct config_progress
	{
		struct set_progress
		{
			uint32_t next_page = 0;
			uint32_t received = 0;
			bool complete = false;   // every page has come at least once; a set sent again does not undo it
		};

		std::array<set_progress, static_cast<std::size_t>(ConfigCacheType::COUNT)> sets{};
		uint32_t last_wait_check_ms = 0;
		hb::shared::localization_language localization_language = hb::shared::localization_language::english;

		set_progress& of(ConfigCacheType type) { return sets[static_cast<std::size_t>(type)]; }
	};

	/// <summary>Stages a bounded list of named configs until every page has been validated.</summary>
	template<class Config, std::size_t capacity>
	class named_config_download
	{
	public:
		/// <summary>Discards an incomplete send and waits for a new first page.</summary>
		bool reject_page(config_progress::set_progress& progress)
		{
			m_pending = {};
			m_total = 0;
			progress.next_page = 0;
			progress.received = 0;
			return false;
		}

		/// <summary>Replaces the active list after its download or cache replay has completed.</summary>
		void publish(std::array<std::unique_ptr<Config>, capacity>& active)
		{
			active = std::move(m_pending);
			m_total = 0;
		}

		/// <summary>Validates an in-order page and replaces the active list on the final page.</summary>
		template<class WireEntry, class ReadId, class ReadConfig>
		bool read_page(config_progress::set_progress& progress, const config_page& page,
			std::span<const char> payload, std::string_view key_prefix, ReadId read_id, ReadConfig read_config,
			std::array<std::unique_ptr<Config>, capacity>& active, bool defer_publish = false)
		{
			if (page.total > capacity || page.count > page.total || payload.size() != page.count * sizeof(WireEntry)
				|| (page.count == 0 && (page.index != 0 || page.total != 0)))
				return reject_page(progress);

			if (page.index == 0)
			{
				m_pending = {};
				m_total = page.total;
			}
			else if (page.index != progress.next_page || page.total != m_total || page.count > page.total - progress.received)
			{
				return reject_page(progress);
			}

			for (uint32_t i = 0; i < page.count; ++i)
			{
				WireEntry entry{};
				std::memcpy(&entry, payload.data() + i * sizeof(WireEntry), sizeof(WireEntry));
				const int id = read_id(entry);
				if (id < 0 || static_cast<std::size_t>(id) >= capacity || m_pending[id]
					|| entry.name_key_size > sizeof(entry.name_key))
					return reject_page(progress);

				const std::string_view key(entry.name_key, entry.name_key_size);
				if (!key.starts_with(key_prefix) || !hb::net::notice_wire::valid_localized_name_key(key))
					return reject_page(progress);

				auto config = std::make_unique<Config>();
				config->m_name_key = key;
				read_config(entry, *config);
				m_pending[id] = std::move(config);
			}

			const uint32_t previous_count = page.index == 0 ? 0 : progress.received;
			if (!defer_publish && previous_count + page.count == page.total) publish(active);
			return true;
		}

	private:
		std::array<std::unique_ptr<Config>, capacity> m_pending;
		uint32_t m_total = 0;
	};

	/// <summary>Counts one applied page of a config set and adds it to the set's local cache, which is saved with the last page. A page out of order drops what came before it; the set then needs a new send from its first page.</summary>
	/// <tags>config, page, cache, readiness</tags>
	void record_config_page(CGame* game, ConfigCacheType type, const config_page& page, const char* data, uint32_t msg_size);

	/// <summary>Starts the wait for the configs of a login: nothing has arrived yet and the clock runs from now, so a lost cache status reply times out too.</summary>
	/// <tags>config, login, timeout</tags>
	void begin_config_wait(CGame* game, hb::shared::localization_language language);

	/// <summary>Reads the balance-config packet into the formula engine, caches it locally, and returns whether it could be read.</summary>
	/// <tags>balance config, formula engine, cache, protocol</tags>
	bool cache_process_balance_config(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Reads one colour-palette packet into the palette, caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>color palette, config, cache, protocol</tags>
	bool cache_process_color_palette(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Reads one attribute-type packet (prefix or secondary multipliers), caches it locally, and returns whether the packet was well formed.</summary>
	/// <tags>attribute types, prefix, secondary, config, cache, protocol</tags>
	bool cache_process_attribute_types(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Returns whether a config type (items, magic, skills or NPCs) has come, with entries or without; if not, steps its recovery: replay the local cache, then ask the server, then give up to the connection-lost screen after a timeout.</summary>
	/// <tags>config, cache replay, retry, server request, timeout</tags>
	/// <remarks>Each call advances one retry level and returns false until the entries are present.</remarks>
	bool ensure_config_loaded(CGame* game, ConfigCacheType config);

	/// <summary>Replays the local cache of a config type (0 items, 1 magic, 2 skills, 3 NPCs); returns whether it succeeded.</summary>
	/// <tags>config, cache replay</tags>
	bool try_replay_cache_for_config(CGame* game, int type);

	/// <summary>Asks the server for the configs marked true.</summary>
	/// <tags>config, server request, protocol</tags>
	void request_configs_from_server(CGame* game, bool items, bool magic, bool skills, bool npcs = false, bool balance = false, bool color_palette = false, bool attribute_types = false, bool recipes = false, bool localization = false);

	/// <summary>Restarts the config wait, marks the configs ready once every page of every set has arrived, an empty page included, and clears the waiting overlay if the init data is in too.</summary>
	/// <tags>config, login, loading, waiting overlay</tags>
	void check_configs_ready_and_enter_game(CGame* game);

	/// <summary>Ends the connection and shows Connection Lost when nothing of a login's configs or init data has come for CONFIG_REQUEST_TIMEOUT_MS. Any byte the server sends restarts the wait, a part of a message included, and so do messages still queued and a stall of the main thread; no login started, nothing times out.</summary>
	/// <tags>config, login, timeout, connection lost</tags>
	/// <remarks>A server that keeps sending without finishing is waited for, as in 2.20, which has no limit: Escape leaves after 7 s.</remarks>
	void check_config_wait(CGame* game);

	/// <summary>Handles the config cache status reply: drops the entries of a previous login, replays each local cache the server calls valid, and asks the server for the rest.</summary>
	/// <tags>config, cache replay, login, protocol</tags>
	void config_cache_status_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Handles the server's notice that configs changed: resets what it is about to send again and says so in the top message.</summary>
	/// <tags>config, reload, protocol</tags>
	void config_reload_handler(CGame* game, char* data, uint32_t msg_size);

	/// <summary>Handles a page of a config set: applies and caches it, then enters the game if that was the last one missing.</summary>
	/// <tags>config, protocol, login</tags>
	void config_page_handler(CGame* game, ConfigCacheType type, char* data, uint32_t msg_size);
}
