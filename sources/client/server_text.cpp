#include "server_text.h"
#include "client_log_channels.h"
#include "config_sync.h"
#include "log.h"
#include "packet/shared_packets.h"

#include <cstddef>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <span>

namespace hb::client::server_text
{
	/// <summary>The server texts by key.</summary>
	/// <tags>localization, server text</tags>
	static std::map<std::string, std::string, std::less<>>& texts()
	{
		static std::map<std::string, std::string, std::less<>> by_key;
		return by_key;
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
		if (const auto found = texts().find(key); found != texts().end()) return found->second;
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
		texts().clear();
		missing_keys().clear();
	}

	bool cache_process_localization_config(CGame* game, char* data, uint32_t msg_size)
	{
		constexpr std::size_t header_size = sizeof(hb::net::PacketLocalizationConfigHeader);
		constexpr std::size_t entry_header_size = sizeof(hb::net::PacketLocalizationEntryHeader);
		if (msg_size < header_size) return false;

		hb::net::PacketLocalizationConfigHeader header{};
		std::memcpy(&header, data, header_size);
		if (header.packet_index == 0) texts().clear();   // a send from its first page replaces the set

		std::size_t at = header_size;
		for (uint16_t i = 0; i < header.entry_count; i++)
		{
			if (msg_size - at < entry_header_size) return false;
			hb::net::PacketLocalizationEntryHeader sizes{};
			std::memcpy(&sizes, data + at, entry_header_size);
			at += entry_header_size;
			if (msg_size - at < static_cast<std::size_t>(sizes.key_size) + sizes.text_size) return false;
			std::string key(data + at, sizes.key_size);
			at += sizes.key_size;
			texts().insert_or_assign(std::move(key), std::string(data + at, sizes.text_size));
			at += sizes.text_size;
		}

		record_config_page(game, ConfigCacheType::Localization, { header.packet_index, header.entry_count, header.total_entries }, data, msg_size);
		hb::logger::log<hb::log_channel::network>("Localization loaded ({} entries in packet, {} total)", int{ header.entry_count }, int{ header.total_entries });
		return true;
	}
}
