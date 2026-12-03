// creature_icons.h: Creature icons from the map kit (map_kit.json "creatures", user_interface/map_kit/creatures/<name>.png)
//
// Each creature is one picture, keyed here by the npc ids it lists (the id the server sends in a spawn event). Used by
// the guide map's monster-event marker, at the picture's own pixel size (the parchment draws the same pictures at their
// larger logical size).

#pragma once

#include <map>
#include <memory>
#include <string>

namespace hb::shared::render
{
	class IRenderer;
	class ITexture;
}

namespace hb::client
{
	class creature_icons
	{
	public:
		creature_icons();
		~creature_icons();

		/// <summary>Loads the creatures of map_kit.json and their pictures from the asset archives; returns false, leaving
		/// the set empty, when the config cannot be read or no picture loads.</summary>
		/// <tags>map kit, guide map</tags>
		bool load(hb::shared::render::IRenderer& renderer);

		/// <summary>Frees the pictures and forgets every icon.</summary>
		void unload();
		bool is_loaded() const { return !m_pictures.empty(); }

		/// <summary>Draws the icon for npc_id fitted into a box_size square centred on (centre_x, centre_y),
		/// never enlarged. Draws nothing for an unknown id.</summary>
		/// <tags>map kit, guide map, monster event</tags>
		void draw(hb::shared::render::IRenderer& renderer, int npc_id, float centre_x, float centre_y, float box_size) const;

	private:
		struct icon
		{
			hb::shared::render::ITexture* picture = nullptr;   // owned by m_pictures
			float w = 0.0f, h = 0.0f;                           // picture pixels
		};

		std::map<std::string, std::unique_ptr<hb::shared::render::ITexture>> m_pictures;   // by creature name
		std::map<int, icon> m_icons;   // npc id -> picture
	};
}
