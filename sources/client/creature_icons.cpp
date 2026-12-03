// creature_icons.cpp: Creature icons from the map kit

#include "creature_icons.h"
#include "asset_library.h"
#include "renderer.h"
#include "sprite_builder.h"
#include "texture.h"
#include "json.hpp"
#include "log.h"

#include <algorithm>
#include <exception>

using json = nlohmann::json;

namespace hb::client
{
	creature_icons::creature_icons() = default;
	creature_icons::~creature_icons() = default;

	void creature_icons::unload()
	{
		m_pictures.clear();
		m_icons.clear();
	}

	bool creature_icons::load(hb::shared::render::IRenderer& renderer)
	{
		unload();
		try
		{
			const json doc = json::parse(asset_library::get().read_text("general/config/map_kit.json"));
			for (const auto& [name, entry] : doc.at("creatures").items())
			{
				std::unique_ptr<hb::shared::render::ITexture> picture =
					load_picture(renderer, "user_interface/map_kit/creatures/" + name + ".png");
				if (!picture || picture->get_width() == 0 || picture->get_height() == 0)
					continue;   // load_picture warned; that creature has no marker
				const icon placed{picture.get(), static_cast<float>(picture->get_width()), static_cast<float>(picture->get_height())};
				for (const auto& id : entry.at("npc_ids"))
					m_icons[id.get<int>()] = placed;
				m_pictures[name] = std::move(picture);
			}
		}
		catch (const std::exception& e)
		{
			hb::logger::warn("creature_icons: general/config/map_kit.json not read ({})", e.what());
			unload();
			return false;
		}
		return is_loaded();
	}

	void creature_icons::draw(hb::shared::render::IRenderer& renderer, int npc_id, float centre_x, float centre_y, float box_size) const
	{
		const auto it = m_icons.find(npc_id);
		if (it == m_icons.end())
			return;
		const icon& placed = it->second;
		if (placed.w <= 0.0f || placed.h <= 0.0f)
			return;
		const float scale = std::min(1.0f, box_size / std::max(placed.w, placed.h));
		const float dest_w = placed.w * scale;
		const float dest_h = placed.h * scale;
		renderer.draw_texture_region(placed.picture, 0.0f, 0.0f, placed.w, placed.h,
			centre_x - dest_w * 0.5f, centre_y - dest_h * 0.5f, dest_w, dest_h, 1.0f);
	}
}
