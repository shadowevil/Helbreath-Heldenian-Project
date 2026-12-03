#pragma once
#include "panel_kit.h"
#include <string_view>

namespace hb::client::crusade_map
{
	/// <summary>The status map's size on screen, in px, and the size of the map it shows, in tiles; 0 is not known.</summary>
	/// <tags>crusade, status map</tags>
	struct map_view
	{
		short size_x;
		short size_y;
		short map_x;
		short map_y;
	};

	/// <summary>Returns the view of the named map in the crusade dialogs; all 0 for a map they do not show.</summary>
	/// <tags>crusade, status map</tags>
	inline map_view status_map_view(std::string_view map_name)
	{
		map_view view;
		view.size_x = 0;
		view.size_y = 0;
		view.map_x = 0;
		view.map_y = 0;
		if (map_name == "aresden")
		{
			view.size_x = 250;
			view.size_y = 250;
		}
		else if (map_name == "elvine")
		{
			view.size_x = 250;
			view.size_y = 250;
		}
		else if (map_name == "middleland")
		{
			view.size_x = 279;
			view.size_y = 280;
			view.map_x = 524;
			view.map_y = 524;
		}
		return view;
	}

	/// <summary>Returns the place on the status map of a tile, in px from the map's corner.</summary>
	/// <tags>crusade, status map</tags>
	inline hb::client::kit_point to_map(const map_view& view, int x, int y)
	{
		double v1, v2, v3;
		int tX, tY;
		v1 = static_cast<double>(view.map_x);
		v2 = static_cast<double>(x);
		v3 = (v2 * static_cast<double>(view.size_x)) / v1;
		tX = static_cast<int>(v3);
		v1 = static_cast<double>(view.map_y);
		v2 = static_cast<double>(y);
		v3 = (v2 * static_cast<double>(view.size_y)) / v1;
		tY = static_cast<int>(v3);
		return {tX, tY};
	}
}
