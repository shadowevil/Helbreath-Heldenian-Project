// parchment_kit.h: The Map item's parchment map, composed at runtime from the map kit
//
// From the asset archives: general/config/map_kit.json holds the kit square's size (1200), the paper picture and per map
// tile_to_px (origin + (tile + 0.5) * px_per_tile), the framed box and the icons' kit-pixel top-left corners in draw
// order. Pictures: user_interface/map_kit/paper.png, maps/<map or its "file">.png, icons/<name>.png and, for an icon
// named creature_<name>, creatures/<name>.png; an icon is drawn at its picture's logical size in kit pixels.
// Draw order: paper, ink, icons; the caller draws the player marker on top.

#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace hb::shared::render
{
	class IRenderer;
	class ITexture;
}

namespace hb::client
{
	class parchment_kit
	{
	public:
		parchment_kit();
		~parchment_kit();

		/// <summary>Returns true when map_kit.json has map_name (lowercased); the config is read once.</summary>
		static bool has_map(const std::string& map_name);

		/// <summary>Drops what was loaded, then loads map_name's kit; false (and empty) on a missing map or picture.</summary>
		bool load(hb::shared::render::IRenderer& renderer, const std::string& map_name);
		void unload();
		bool is_loaded() const { return m_ink != nullptr; }
		const std::string& map_name() const { return m_map_name; }

		/// <summary>Draws paper, ink and icons into the square at (x, y), size units wide; alpha is opacity (1 = opaque).</summary>
		/// <tags>parchment map, map item</tags>
		void draw(hb::shared::render::IRenderer& renderer, int x, int y, int size, float alpha = 1.0f) const;

		/// <summary>Returns the centre of a tile in the square at (x, y), size units wide, kept inside the framed area; false when nothing is loaded.</summary>
		/// <remarks>A zoomed-in interior frames only part of its map.</remarks>
		bool tile_to_square(int x, int y, int size, int tile_x, int tile_y, float& out_x, float& out_y) const;

	private:
		struct icon
		{
			hb::shared::render::ITexture* picture = nullptr;   // owned by m_pictures, drawn whole
			float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;       // kit pixels
		};

		std::string m_map_name;
		std::unique_ptr<hb::shared::render::ITexture> m_paper;
		std::unique_ptr<hb::shared::render::ITexture> m_ink;
		std::map<std::string, std::unique_ptr<hb::shared::render::ITexture>> m_pictures;   // icon pictures by entry
		std::vector<icon> m_icons;
		float m_size = 0.0f;          // kit square in kit pixels
		float m_px_per_tile = 0.0f;
		float m_origin_x = 0.0f;
		float m_origin_y = 0.0f;
		float m_box_lo = 0.0f;        // the framed area (kit pixels), both axes
		float m_box_hi = 0.0f;
	};
}
