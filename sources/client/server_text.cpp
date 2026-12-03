#include "server_text.h"
#include "client_log_channels.h"
#include "config_sync.h"
#include "game.h"
#include "local_cache_manager.h"
#include "log.h"
#include "net_constants.h"
#include "net_messages.h"
#include "packet/packet_config_cache.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace hb::client::server_text
{
	using text_map = std::map<std::string, std::string, std::less<>>;

	struct catalog_download
	{
		text_map entries;
		std::uint32_t total = 0;
	};

	/// <summary>The server texts by key.</summary>
	/// <tags>localization, server text</tags>
	static std::optional<text_map>& texts()
	{
		static std::optional<text_map> by_key;
		return by_key;
	}

	bool has_published_catalog()
	{
		return texts().has_value();
	}

	/// <summary>The next complete catalog being read from the server or the local cache.</summary>
	static catalog_download& pending_catalog()
	{
		static catalog_download pending;
		return pending;
	}

	/// <summary>The keys already logged as missing, so each is logged once.</summary>
	/// <tags>localization, server text, missing key</tags>
	static std::set<std::string, std::less<>>& missing_keys()
	{
		static std::set<std::string, std::less<>> logged;
		return logged;
	}

	std::string text(std::string_view key)
	{
		if (const auto& entries = texts(); entries)
		{
			if (const auto found = entries->find(key); found != entries->end()) return found->second;
		}
		if (missing_keys().emplace(key).second) hb::logger::warn("server localization key missing: {}", key);
		return std::string(key);
	}

	std::string format(std::string_view key, std::initializer_list<localization::value_pair> values)
	{
		return expand_placeholders(text(key), std::span(values.begin(), values.size()));
	}

	std::string format_count(std::string_view key, std::int64_t count, std::initializer_list<localization::value_pair> values)
	{
		return expand_count(text(count_key(key, count)), count, std::span(values.begin(), values.size()));
	}

	void clear()
	{
		texts().reset();
		pending_catalog() = {};
		missing_keys().clear();
	}

	/// <summary>Publishes the replacement catalog and releases the previous one.</summary>
	static void publish_catalog()
	{
		texts().emplace(std::move(pending_catalog().entries));
		pending_catalog() = {};
	}

	void finish_cache_replay(bool complete)
	{
		if (complete) publish_catalog();
		else pending_catalog() = {};
	}

	bool cache_process_localization_config(CGame* game, char* data, uint32_t msg_size)
	{
		constexpr std::size_t header_size = sizeof(hb::net::PacketLocalizationConfigHeader);
		constexpr std::size_t entry_header_size = sizeof(hb::net::PacketLocalizationEntryHeader);
		constexpr auto type = ConfigCacheType::Localization;
		auto& pending = pending_catalog();
		auto& progress = game->m_config_progress.of(type);
		auto& cache = LocalCacheManager::get();
		const bool replaying = cache.is_replaying();
		const auto reject_page = [&]
		{
			pending = {};
			progress.next_page = 0;
			progress.received = 0;
			cache.reset_accumulator(type);
			return false;
		};
		if (msg_size < header_size || msg_size > hb::shared::limits::ConfigPageSize || (replaying && progress.complete))
			return reject_page();

		hb::net::PacketLocalizationConfigHeader header{};
		std::memcpy(&header, data, header_size);
		if (header.localization_language != game->m_config_progress.localization_language)
		{
			hb::logger::warn<hb::log_channel::network>("Localization page refused: language ID {} does not match the session",
				static_cast<unsigned>(header.localization_language));
			return reject_page();
		}
		const config_page page{header.packet_index, header.entry_count, header.total_entries};
		if (header.header.msg_id != hb::shared::net::MsgId::LocalizationConfigContents
			|| header.header.msg_type != hb::shared::net::MsgType::Confirm || page.count > page.total
			|| (page.count == 0 && (page.index != 0 || page.total != 0)))
			return reject_page();

		if (page.index == 0)
		{
			if (replaying && progress.next_page != 0) return reject_page();
			pending.entries.clear();
			pending.total = page.total;
		}
		else if (page.index != progress.next_page || page.total != pending.total
			|| progress.received + page.count > page.total)
		{
			return reject_page();
		}

		std::string_view payload(data + header_size, msg_size - header_size);
		for (std::uint32_t i = 0; i < page.count; ++i)
		{
			if (payload.size() < entry_header_size) return reject_page();
			hb::net::PacketLocalizationEntryHeader sizes{};
			std::memcpy(&sizes, payload.data(), entry_header_size);
			payload.remove_prefix(entry_header_size);
			const std::size_t size = static_cast<std::size_t>(sizes.key_size) + sizes.text_size;
			if (sizes.key_size == 0 || payload.size() < size) return reject_page();
			const std::string_view key = payload.substr(0, sizes.key_size);
			const std::string_view words = payload.substr(sizes.key_size, sizes.text_size);
			if (key.find('\0') != std::string_view::npos || words.find('\0') != std::string_view::npos
				|| !pending.entries.emplace(key, words).second)
				return reject_page();
			payload.remove_prefix(size);
		}
		if (!payload.empty()) return reject_page();

		if (!replaying && pending.entries.size() == page.total) publish_catalog();
		record_config_page(game, type, page, data, msg_size);
		hb::logger::log<hb::log_channel::network>("Localization {} loaded from {} ({} entries in packet, {} total)",
			hb::shared::localization_locale_code(header.localization_language), replaying ? "cache" : "server", page.count, page.total);
		return true;
	}
}
