// parchment_kit.cpp: The Map item's parchment map, composed at runtime from the map kit

#include "parchment_kit.h"
#include "asset_library.h"
#include "renderer.h"
#include "sprite_builder.h"
#include "texture.h"
#include "json.hpp"
#include "log.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <optional>
#include <string>
#include <string_view>

using json = nlohmann::json;

namespace hb::client
{
	constexpr float tile_centre = 0.5f;
	constexpr std::string_view map_kit_config = "general/config/map_kit.json";
	constexpr std::string_view map_kit_pictures = "user_interface/map_kit/";
	constexpr std::string_view creature_prefix = "creature_";

	/// <summary>Returns the kit's key for a map: the name lowercased, or empty when it holds anything but [a-z0-9_].</summary>
	/// <remarks>The name comes from the server, so a path separator or ".." never reaches an entry path.</remarks>
	static std::string lowercase(std::string text)
	{
		for (char& c : text)
		{
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_')
				return {};
		}
		return text;
	}

	/// <summary>map_kit.json, read from the archives once; null when it cannot be read (logged once).</summary>
	static const json& kit_config()
	{
		static const json config = []
		{
			try
			{
				return json::parse(asset_library::get().read_text(map_kit_config));
			}
			catch (const std::exception& e)
			{
				hb::logger::warn("parchment_kit: {} not read ({}); no map has a parchment", map_kit_config, e.what());
				return json();
			}
		}();
		return config;
	}

	/// <summary>The picture entry of an icon name: creature_&lt;name&gt; from creatures/, any other from icons/; empty when the
	/// kit lists neither.</summary>
	static std::string icon_entry(const json& kit, const std::string& name)
	{
		if (name.starts_with(creature_prefix))
		{
			const std::string creature = name.substr(creature_prefix.size());
			if (kit.at("creatures").contains(creature))
				return std::string(map_kit_pictures) + "creatures/" + creature + ".png";
		}
		const json& icons = kit.at("icons");
		if (std::find(icons.begin(), icons.end(), name) != icons.end())
			return std::string(map_kit_pictures) + "icons/" + name + ".png";
		return {};
	}

	static std::unique_ptr<hb::shared::render::ITexture> load_texture(hb::shared::render::IRenderer& renderer, const std::string& entry)
	{
		std::unique_ptr<hb::shared::render::ITexture> texture = load_picture(renderer, entry);
		if (!texture || texture->get_width() == 0 || texture->get_height() == 0)
			return nullptr;   // load_picture warned
		return texture;
	}

	static void draw_full(hb::shared::render::IRenderer& renderer, hb::shared::render::ITexture* texture, int x, int y, int size, float alpha)
	{
		renderer.draw_texture_region(texture, 0.0f, 0.0f,
			static_cast<float>(texture->get_width()), static_cast<float>(texture->get_height()),
			static_cast<float>(x), static_cast<float>(y), static_cast<float>(size), static_cast<float>(size), alpha);
	}

	parchment_kit::parchment_kit() = default;
	parchment_kit::~parchment_kit() = default;

	bool parchment_kit::has_map(const std::string& map_name)
	{
		const std::string name = lowercase(map_name);
		const json& kit = kit_config();
		return !name.empty() && kit.is_object() && kit.contains("maps") && kit.at("maps").contains(name);
	}

	void parchment_kit::unload()
	{
		m_map_name.clear();
		m_paper.reset();
		m_ink.reset();
		m_icons.clear();
		m_pictures.clear();
		m_size = 0.0f;
	}

	bool parchment_kit::load(hb::shared::render::IRenderer& renderer, const std::string& map_name)
	{
		unload();
		if (!has_map(map_name))
			return false;
		const std::string name = lowercase(map_name);
		const json& kit = kit_config();
		std::string paper_entry;
		std::string ink_entry;
		try
		{
			const json& map = kit.at("maps").at(name);
			m_size = kit.at("size").get<float>();
			paper_entry = kit.at("paper").get<std::string>();
			m_px_per_tile = map.at("px_per_tile").get<float>();
			m_origin_x = map.at("origin_x").get<float>();
			m_origin_y = map.at("origin_y").get<float>();
			const json& box = map.at("box");
			m_box_lo = box.at(0).get<float>();
			m_box_hi = box.at(1).get<float>();
			// 24 maps share another map's picture
			ink_entry = std::string(map_kit_pictures) + "maps/" + map.value("file", name + ".png");
		}
		catch (const json::exception& e)
		{
			hb::logger::warn("parchment_kit: invalid {} entry for {} ({})", map_kit_config, name, e.what());
			unload();
			return false;
		}
		if (m_size <= 0.0f || m_px_per_tile <= 0.0f)
		{
			hb::logger::warn("parchment_kit: {} has no size or scale for {}", map_kit_config, name);
			unload();
			return false;
		}

		m_paper = load_texture(renderer, paper_entry);
		auto ink = load_texture(renderer, ink_entry);
		if (!m_paper || !ink)
		{
			unload();
			return false;
		}
		try
		{
			for (const json& entry : kit.at("maps").at(name).at("icons"))
			{
				const std::string picture = icon_entry(kit, entry.at("icon").get<std::string>());
				if (picture.empty())
					continue;
				const std::optional<sheet_info> sheet = asset_library::get().sheet(picture);
				auto it = m_pictures.find(picture);
				if (it == m_pictures.end())
					it = m_pictures.emplace(picture, load_texture(renderer, picture)).first;
				if (!it->second || !sheet)
					continue;   // a missing picture loses its icons, not the map

				icon placed;
				placed.picture = it->second.get();
				placed.x = entry.at("x").get<float>();
				placed.y = entry.at("y").get<float>();
				placed.w = static_cast<float>(sheet->logical_width);
				placed.h = static_cast<float>(sheet->logical_height);
				m_icons.push_back(placed);
			}
		}
		catch (const json::exception& e)
		{
			hb::logger::warn("parchment_kit: invalid icon data for {} ({})", name, e.what());
			unload();
			return false;
		}
		m_ink = std::move(ink);
		m_map_name = name;
		return true;
	}

	void parchment_kit::draw(hb::shared::render::IRenderer& renderer, int x, int y, int size, float alpha) const
	{
		if (!is_loaded() || size <= 0)
			return;
		draw_full(renderer, m_paper.get(), x, y, size, alpha);
		draw_full(renderer, m_ink.get(), x, y, size, alpha);

		const float scale = static_cast<float>(size) / m_size;
		for (const icon& placed : m_icons)
		{
			renderer.draw_texture_region(placed.picture, 0.0f, 0.0f,
				static_cast<float>(placed.picture->get_width()), static_cast<float>(placed.picture->get_height()),
				static_cast<float>(x) + placed.x * scale, static_cast<float>(y) + placed.y * scale,
				placed.w * scale, placed.h * scale, alpha);
		}
	}

	bool parchment_kit::tile_to_square(int x, int y, int size, int tile_x, int tile_y, float& out_x, float& out_y) const
	{
		if (!is_loaded() || size <= 0)
			return false;
		const float scale = static_cast<float>(size) / m_size;
		const float px = std::clamp(m_origin_x + (static_cast<float>(tile_x) + tile_centre) * m_px_per_tile, m_box_lo, m_box_hi);
		const float py = std::clamp(m_origin_y + (static_cast<float>(tile_y) + tile_centre) * m_px_per_tile, m_box_lo, m_box_hi);
		out_x = static_cast<float>(x) + px * scale;
		out_y = static_cast<float>(y) + py * scale;
		return true;
	}
}
