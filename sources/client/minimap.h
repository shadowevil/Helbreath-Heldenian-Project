// minimap.h: Two-tier minimap for the corner guide map
//
// Loads world/minimaps/<map>_near.jpg (mid, the old 02.jpg) and _whole.jpg (coarsest, the whole map, the old
// 03.jpg) from the asset archives, as minimaps.json lists them (HH-0609); the finest level's role belongs to the
// parchment map view (d-033). The widget shows a fixed window of 170 level pixels
// along the long side (the native size of level 03), centred on the player and clamped to the level,
// mapped into the widget. So the coarse tier shows the whole map and the mid one about a third.
// A map without art leaves the minimap empty: nothing is drawn and the caller treats the area as world.

#pragma once

#include <array>
#include <memory>
#include <string>

namespace hb::shared::render
{
	class IRenderer;
	class ITexture;
}

namespace hb::client
{
	/// <summary>The corner guide map: a window of the map's art centred on the player, in two zoom tiers.</summary>
	/// <tags>guide map, zoom</tags>
	class minimap
	{
	public:
		static constexpr int tier_count = 2;
		static constexpr int tier_full_map = 0;    // level 03, the whole map
		static constexpr int tier_mid = 1;         // level 02

		minimap();
		~minimap();

		/// <summary>Drops the previous textures, then loads the two levels of map_name (lowercased) as minimaps.json
		/// lists it: its own pictures, or another map's. A map it does not list, or any level failing, leaves it empty.</summary>
		void load(hb::shared::render::IRenderer& renderer, const std::string& map_name);
		void unload();
		bool is_empty() const { return m_levels[0] == nullptr; }

		/// <summary>Sets the zoom tier (0 = whole map, 1 = mid), clamped to the valid range.</summary>
		void set_zoom_level(int level);
		int get_zoom_level() const { return m_zoom_level; }

		/// <summary>Draws into the square widget at (widget_x, widget_y), widget_size units wide, centred on the player.</summary>
		/// <param name="alpha">Opacity, 1 = opaque.</param>
		void draw(hb::shared::render::IRenderer& renderer, int widget_x, int widget_y, int widget_size,
			int map_tiles_x, int map_tiles_y, int player_tile_x, int player_tile_y, float alpha = 1.0f) const;

		/// <summary>Maps a tile to widget (UI) units with the same window and clamp draw() uses.</summary>
		/// <returns>True with the tile's centre in out_x/out_y, or false when the tile is outside the drawn window.</returns>
		bool tile_to_widget(int widget_x, int widget_y, int widget_size, int map_tiles_x, int map_tiles_y,
			int player_tile_x, int player_tile_y, int tile_x, int tile_y, float& out_x, float& out_y) const;
		/// <summary>Maps a widget point back to a tile, the inverse of tile_to_widget.</summary>
		/// <returns>False when the point is outside the drawn map area (the letterbox included).</returns>
		bool widget_to_tile(int widget_x, int widget_y, int widget_size, int map_tiles_x, int map_tiles_y,
			int player_tile_x, int player_tile_y, float point_x, float point_y, int& out_tile_x, int& out_tile_y) const;

	private:
		/// <summary>The window for one frame, in level pixels (source) and widget units (dest).</summary>
		struct view
		{
			bool valid = false;
			int level = 0;
			float px_per_tile_x = 0.0f;  // level pixels per tile
			float px_per_tile_y = 0.0f;
			float source_x = 0.0f;       // fractional window origin in the level
			float source_y = 0.0f;
			float window_w = 0.0f;       // window size in level pixels
			float window_h = 0.0f;
			float scale = 0.0f;          // widget units per level pixel
			float dest_x = 0.0f;         // where the window sits in the widget (letterboxed)
			float dest_y = 0.0f;
		};

		/// <summary>Builds the frame's view: a window centred on the player and clamped to the level, letterboxed in the widget when smaller.</summary>
		/// <remarks>The one clamp gives the whole map at the coarsest tier and a sliding view whose marker leaves the centre only at the map edges.</remarks>
		view make_view(int widget_x, int widget_y, int widget_size, int map_tiles_x, int map_tiles_y,
			int player_tile_x, int player_tile_y) const;
		int level_index() const;

		// index 0 = 02.jpg (mid), 1 = 03.jpg (whole map)
		std::array<std::unique_ptr<hb::shared::render::ITexture>, tier_count> m_levels;
		int m_zoom_level = tier_mid;
	};
}
