// minimap.cpp: Two-tier minimap for the corner guide map

#include "minimap.h"
#include "asset_library.h"
#include "json.hpp"
#include "log.h"
#include "renderer.h"
#include "sprite_builder.h"
#include "texture.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <exception>
#include <string_view>

namespace hb::client
{
	constexpr float window_pixels = 170.0f;   // level pixels shown along the long side: the native size of level 03
	constexpr float tile_centre = 0.5f;

	namespace minimap_geometry
	{
		struct span
		{
			int first;
			int count;
			float lead_in;  // source pixels between the first whole pixel and the true start
		};
	}

	/// <summary>Returns the whole source pixels covering [start, start + length), kept inside the level.</summary>
	/// <remarks>The destination is pulled back by the lead-in and clipped, so the view slides by sub-pixel steps.</remarks>
	static minimap_geometry::span cover_span(float start, float length, int level_extent)
	{
		const int first = std::clamp(static_cast<int>(std::floor(start)), 0, level_extent);
		const int last = std::clamp(static_cast<int>(std::ceil(start + length)), first, level_extent);
		return minimap_geometry::span{first, last - first, start - static_cast<float>(first)};
	}

	minimap::minimap() = default;
	minimap::~minimap() = default;

	void minimap::unload()
	{
		for (auto& level : m_levels)
			level.reset();
	}

	void minimap::load(hb::shared::render::IRenderer& renderer, const std::string& map_name)
	{
		unload();

		std::string name = map_name;
		std::transform(name.begin(), name.end(), name.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (name.empty())
			return;

		// minimaps.json: maps[name] is {} for its own pictures or {near, whole} for another map's; a map it does not list
		// (an interior, say) has none
		nlohmann::json entry;
		try
		{
			const nlohmann::json root = nlohmann::json::parse(asset_library::get().read_text("general/config/minimaps.json"), nullptr, false);
			if (!root.is_object() || !root.contains("maps") || !root["maps"].is_object())
				hb::logger::error("Minimap: general/config/minimaps.json needs a maps object");
			else if (root["maps"].contains(name))
				entry = root["maps"][name];
		}
		catch (const std::exception& ex)
		{
			hb::logger::error("Minimap: cannot read general/config/minimaps.json: {}", ex.what());
		}
		if (!entry.is_object())
			return;

		// Level 0 is the near view (SDL's 02.jpg), level 1 the whole map (03.jpg); 01 is not shipped (d-033)
		constexpr std::array<std::string_view, tier_count> level_keys = {"near", "whole"};
		for (int i = 0; i < tier_count; i++)
		{
			const std::string key(level_keys[i]);
			const std::string path = entry.contains(key) && entry[key].is_string()
				? entry[key].get<std::string>()
				: "world/minimaps/" + name + "_" + key + ".jpg";
			m_levels[i] = load_picture(renderer, path);
			if (!m_levels[i] || m_levels[i]->get_width() == 0 || m_levels[i]->get_height() == 0)
			{
				// no art for this map (an interior, say) or a damaged set: stay empty
				unload();
				return;
			}
		}
	}

	void minimap::set_zoom_level(int level)
	{
		m_zoom_level = std::clamp(level, 0, tier_count - 1);
	}

	int minimap::level_index() const
	{
		return tier_count - 1 - m_zoom_level;
	}

	minimap::view minimap::make_view(int widget_x, int widget_y, int widget_size, int map_tiles_x, int map_tiles_y,
		int player_tile_x, int player_tile_y) const
	{
		view v;
		if (is_empty() || map_tiles_x <= 0 || map_tiles_y <= 0 || widget_size <= 0)
			return v;

		v.level = level_index();
		const float level_w = static_cast<float>(m_levels[v.level]->get_width());
		const float level_h = static_cast<float>(m_levels[v.level]->get_height());
		v.px_per_tile_x = level_w / static_cast<float>(map_tiles_x);
		v.px_per_tile_y = level_h / static_cast<float>(map_tiles_y);
		v.scale = static_cast<float>(widget_size) / window_pixels;
		v.window_w = std::min(window_pixels, level_w);
		v.window_h = std::min(window_pixels, level_h);

		const float player_px = (static_cast<float>(player_tile_x) + tile_centre) * v.px_per_tile_x;
		const float player_py = (static_cast<float>(player_tile_y) + tile_centre) * v.px_per_tile_y;
		v.source_x = std::clamp(player_px - v.window_w / 2.0f, 0.0f, level_w - v.window_w);
		v.source_y = std::clamp(player_py - v.window_h / 2.0f, 0.0f, level_h - v.window_h);

		v.dest_x = static_cast<float>(widget_x) + (static_cast<float>(widget_size) - v.window_w * v.scale) / 2.0f;
		v.dest_y = static_cast<float>(widget_y) + (static_cast<float>(widget_size) - v.window_h * v.scale) / 2.0f;
		v.valid = true;
		return v;
	}

	void minimap::draw(hb::shared::render::IRenderer& renderer, int widget_x, int widget_y, int widget_size,
		int map_tiles_x, int map_tiles_y, int player_tile_x, int player_tile_y, float alpha) const
	{
		const view v = make_view(widget_x, widget_y, widget_size, map_tiles_x, map_tiles_y, player_tile_x, player_tile_y);
		if (!v.valid)
			return;

		const auto& texture = m_levels[v.level];
		const minimap_geometry::span span_x = cover_span(v.source_x, v.window_w, texture->get_width());
		const minimap_geometry::span span_y = cover_span(v.source_y, v.window_h, texture->get_height());
		if (span_x.count <= 0 || span_y.count <= 0)
			return;

		// The covering pixels overhang the window by the lead-in, so clip to the window
		// and to the clip in force (a dialog's content area, d-082)
		const auto old_clip = renderer.get_clip_area();
		const int clip_left = (std::max)(old_clip.Left(), static_cast<int>(std::floor(v.dest_x)));
		const int clip_top = (std::max)(old_clip.Top(), static_cast<int>(std::floor(v.dest_y)));
		const int clip_right = (std::min)(old_clip.Right(), static_cast<int>(std::ceil(v.dest_x + v.window_w * v.scale)));
		const int clip_bottom = (std::min)(old_clip.Bottom(), static_cast<int>(std::ceil(v.dest_y + v.window_h * v.scale)));
		if (clip_right <= clip_left || clip_bottom <= clip_top)
			return;
		renderer.set_clip_area(clip_left, clip_top, clip_right - clip_left, clip_bottom - clip_top);
		renderer.draw_texture_region(texture.get(),
			static_cast<float>(span_x.first), static_cast<float>(span_y.first),
			static_cast<float>(span_x.count), static_cast<float>(span_y.count),
			v.dest_x - span_x.lead_in * v.scale, v.dest_y - span_y.lead_in * v.scale,
			static_cast<float>(span_x.count) * v.scale, static_cast<float>(span_y.count) * v.scale, alpha);
		renderer.set_clip_area(old_clip.x, old_clip.y, old_clip.width, old_clip.height);
	}

	bool minimap::tile_to_widget(int widget_x, int widget_y, int widget_size, int map_tiles_x, int map_tiles_y,
		int player_tile_x, int player_tile_y, int tile_x, int tile_y, float& out_x, float& out_y) const
	{
		const view v = make_view(widget_x, widget_y, widget_size, map_tiles_x, map_tiles_y, player_tile_x, player_tile_y);
		if (!v.valid)
			return false;

		const float px = (static_cast<float>(tile_x) + tile_centre) * v.px_per_tile_x;
		const float py = (static_cast<float>(tile_y) + tile_centre) * v.px_per_tile_y;
		if (px < v.source_x || px >= v.source_x + v.window_w || py < v.source_y || py >= v.source_y + v.window_h)
			return false;

		out_x = v.dest_x + (px - v.source_x) * v.scale;
		out_y = v.dest_y + (py - v.source_y) * v.scale;
		return true;
	}

	bool minimap::widget_to_tile(int widget_x, int widget_y, int widget_size, int map_tiles_x, int map_tiles_y,
		int player_tile_x, int player_tile_y, float point_x, float point_y, int& out_tile_x, int& out_tile_y) const
	{
		const view v = make_view(widget_x, widget_y, widget_size, map_tiles_x, map_tiles_y, player_tile_x, player_tile_y);
		if (!v.valid)
			return false;

		const float rel_x = (point_x - v.dest_x) / v.scale;
		const float rel_y = (point_y - v.dest_y) / v.scale;
		if (rel_x < 0.0f || rel_x >= v.window_w || rel_y < 0.0f || rel_y >= v.window_h)
			return false;

		out_tile_x = std::clamp(static_cast<int>(std::floor((v.source_x + rel_x) / v.px_per_tile_x)), 0, map_tiles_x - 1);
		out_tile_y = std::clamp(static_cast<int>(std::floor((v.source_y + rel_y) / v.px_per_tile_y)), 0, map_tiles_y - 1);
		return true;
	}
}
