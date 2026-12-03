#pragma once

#include <cstdint>
#include <string>
#include <string_view>

class CGame;

namespace hb::client::map_names
{
	/// <summary>Returns the client picture index for this exact map ID, or -1 if it has no picture.</summary>
	std::int8_t get_picture_index(std::string_view map_name);

	/// <summary>Returns the full map title from the server localization cache.</summary>
	std::string get_full_display_title(std::string_view map_name);

	/// <summary>Returns the map title with localized text capped at 20 bytes. A missing key is shown in full.</summary>
	std::string get_display_title(std::string_view map_name);

	/// <summary>Updates the map title and shows the entry notice once the current map and configs are ready.</summary>
	void show_current_map(CGame& game);
}
