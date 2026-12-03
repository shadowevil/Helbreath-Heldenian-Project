#include "map_names.h"
#include "event_list_manager.h"
#include "game.h"
#include "localization.h"
#include "server_text.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace hb::client::map_names
{
	constexpr std::size_t max_title_length = 20;

	struct map_picture
	{
		std::string_view map_name;
		std::int8_t index;
	};

	std::int8_t get_picture_index(std::string_view map_name)
	{
		static constexpr std::array<map_picture, 34> pictures = {{
			{ "middleland", 4 },
			{ "huntzone3", 0 },
			{ "huntzone1", 1 },
			{ "elvuni", 2 },
			{ "elvine", 3 },
			{ "elvfarm", 5 },
			{ "arefarm", 6 },
			{ "default", 7 },
			{ "huntzone4", 8 },
			{ "huntzone2", 9 },
			{ "areuni", 10 },
			{ "aresden", 11 },
			{ "dglv2", 12 },
			{ "dglv3", 13 },
			{ "dglv4", 14 },
			{ "elvined1", 15 },
			{ "aresdend1", 16 },
			{ "bisle", 17 },
			{ "toh1", 18 },
			{ "toh2", 19 },
			{ "toh3", 20 },
			{ "middled1x", 21 },
			{ "middled1n", 22 },
			{ "2ndmiddle", 23 },
			{ "icebound", 24 },
			{ "druncncity", 25 },
			{ "inferniaA", 26 },
			{ "inferniaB", 27 },
			{ "maze", 28 },
			{ "procella", 29 },
			{ "abaddon", 30 },
			{ "BtField", 35 },
			{ "GodH", 36 },
			{ "HRampart", 37 },
		}};

		const auto picture = std::ranges::find(pictures, map_name, &map_picture::map_name);
		return picture != pictures.end() ? picture->index : -1;
	}

	/// <summary>Builds the canonical title key from the map ID the server sends.</summary>
	static std::string title_key(std::string_view map_name)
	{
		constexpr std::string_view suffix = ".name";
		std::string key = "map.";
		key.reserve(key.size() + map_name.size() + suffix.size());
		for (const char character : map_name)
		{
			key += character >= 'A' && character <= 'Z' ? static_cast<char>(character + ('a' - 'A')) : character;
		}
		key += suffix;
		return key;
	}

	/// <summary>Looks up a map title and preserves the complete key when the server has no text for it.</summary>
	static std::string load_display_title(std::string_view map_name, std::size_t limit)
	{
		if (map_name.empty()) return {};

		const std::string key = title_key(map_name);
		std::string title = server_text::text(key);
		if (title.size() > limit && title != key)
		{
			title.resize(limit);
		}
		return title;
	}

	std::string get_full_display_title(std::string_view map_name)
	{
		return load_display_title(map_name, std::string_view::npos);
	}

	std::string get_display_title(std::string_view map_name)
	{
		return load_display_title(map_name, max_title_length);
	}

	void show_current_map(CGame& game)
	{
		game.m_map_message = get_display_title(game.m_map_name);
		event_list_manager::get().add_event(tr("notice.map.arrival", { { "map_name", game.m_map_message } }), 10);
	}
}
