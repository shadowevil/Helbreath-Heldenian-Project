// hud_kit.cpp: The HUD action bar drawn from the staged HUD kit (presentation only)

#include "hud_kit.h"
#include "asset_library.h"
#include "kit_art.h"
#include "kit_atlas.h"
#include "renderer.h"
#include "json.hpp"
#include "log.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

using json = nlohmann::json;

namespace hb::client
{
	namespace hud_kit_geometry
	{
		struct point
		{
			int x = 0;
			int y = 0;
		};
	}

	static hud_kit_geometry::point point_of(const json& value)
	{
		return {value.at(0).get<int>(), value.at(1).get<int>()};
	}

	// The fill's share of length for value / max, clamped to 0..length (hard cut)
	static int clipped(int length, uint64_t value, uint64_t max)
	{
		if (max == 0)
			return 0;
		return static_cast<int>(std::min<uint64_t>(value, max) * static_cast<uint64_t>(length) / max);
	}

	constexpr int menu_count = 6;

	struct hud_kit::kit_data
	{
		// An atlas rect (HD pixels, about 2.4 to a game pixel) and the game-pixel size it is drawn at
		struct part
		{
			kit_art::source art;
			int w = 0, h = 0;   // game pixels

			art_rect at(int x, int y) const
			{
				return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h)};
			}
		};

		// Nearest on whole window pixels at every scale (d-105). Mutable: drawing fills its bakes
		mutable kit_art art;

		part bar, exp_fill, msg_frame, tube_trough, tube_fill_hp, tube_fill_mp, sp_trough, sp_fill, hunger_trough,
			hunger_fill, socket, ring_hover, orb_peace, orb_peace_hover, orb_attack, orb_safe, orb_super, mode_eye,
			mode_eye_lit, mode_cross, mode_cross_lit;
		std::array<part, menu_count> menu_normal{}, menu_hover{};

		hud_kit_geometry::point at_msg_frame, at_tube_hp, at_tube_mp, at_sp, at_hunger, at_socket, at_crusade, at_menu;
		int menu_step = 0;
		hud_kit_geometry::point tube_fill, sp_fill_at, hunger_fill_at;
		int tube_cap_left = 0, tube_cap_right = 0, hunger_cap = 0;

		// The part of a part at (sx, sy, w, h in game pixels), drawn at (x, y): clipped from the whole, so its art lines
		// up with the whole's
		void region(const part& p, int sx, int sy, int w, int h, int x, int y) const
		{
			art.draw_clipped(p.art, p.at(x - sx, y - sy), {static_cast<float>(x), static_cast<float>(y),
				static_cast<float>(w), static_cast<float>(h)});
		}

		void draw(const part& p, int x, int y) const
		{
			art.draw(p.art, p.at(x, y));
		}

		// A part centred on the socket (the right group at origin x)
		void centred(const part& p, int origin_x, int top, float alpha = 1.0f, bool additive = false) const
		{
			const int x = origin_x + at_socket.x + (socket.w - p.w) / 2;
			const int y = top + at_socket.y + (socket.h - p.h) / 2;
			namespace render = hb::shared::render;
			art.draw(p.art, p.at(x, y), {alpha,
				{render::Color::White(), additive ? render::BlendMode::Additive : render::BlendMode::Alpha}});
		}
	};

	hud_kit::hud_kit() = default;
	hud_kit::~hud_kit() = default;

	/// <summary>Loads the HUD from the asset archives: user_interface.json's hud/gauges sheet, hud_layout and the
	/// user_interface/hud pictures, packed into one CPU sheet. Returns false, leaving the kit empty, when any is missing or
	/// invalid.</summary>
	/// <tags>atlas, hd art, scaling, asset archive</tags>
	bool hud_kit::load(hb::shared::render::IRenderer& renderer)
	{
		m_data.reset();
		constexpr std::string_view config_path = "general/config/user_interface.json";
		constexpr std::string_view gauges_entry = "user_interface/hud/gauges.png";

		auto data = std::make_unique<kit_data>();
		try
		{
			const json config = json::parse(asset_library::get().read_text(config_path));
			const json& gauge_sheet = config.at("sheets").at("hud/gauges");
			const json& gauge_frames = gauge_sheet.at("frames");
			const std::optional<sheet_info> gauges = asset_library::get().sheet(gauges_entry);
			if (!gauges)
				throw std::runtime_error(std::string("missing ") + std::string(gauges_entry));

			// A gauge part is a frame of the gauges sheet sized by the config; any other part is a whole picture
			// user_interface/hud/<name>.png at its logical size
			const auto picture_of = [](const std::string& name) { return "user_interface/hud/" + name + ".png"; };
			kit_atlas atlas;
			atlas.add(gauges_entry);
			for (const auto& [name, f] : config.at("frames").items())
			{
				if (name.starts_with("hud/"))
					atlas.add(picture_of(name.substr(4)));
			}
			atlas.pack();
			const hb::shared::geometry::GameRectangle gauges_at = atlas.where(gauges_entry);

			const auto part_of = [&](const std::string& name)
			{
				kit_data::part p;
				if (gauge_frames.contains(name))
				{
					const json& f = gauge_frames.at(name);
					const std::size_t index = f.at("frame").get<std::size_t>();
					if (index >= gauges->frames.size())
						throw std::runtime_error("gauge frame " + name + " is past the sheet");
					const hb::shared::sprite::SpriteRect& r = gauges->frames[index];
					if (r.width == 0 || r.height == 0 || r.x + r.width > gauges_at.width || r.y + r.height > gauges_at.height)
						throw std::runtime_error("gauge frame " + name + " lies outside the gauges sheet");
					const hud_kit_geometry::point size = point_of(f.at("size"));
					p = {{gauges_at.x + r.x, gauges_at.y + r.y, r.width, r.height}, size.x, size.y};
				}
				else
				{
					const std::string entry = picture_of(name);
					const std::optional<sheet_info> sheet = asset_library::get().sheet(entry);
					if (!sheet)
						throw std::runtime_error("missing " + entry);
					p = {atlas.where(entry), sheet->logical_width, sheet->logical_height};
				}
				if (p.w <= 0 || p.h <= 0)
					throw std::runtime_error("frame " + name + " has an empty size");
				return p;
			};
			data->bar = part_of("bar");
			data->exp_fill = part_of("exp_fill");
			data->msg_frame = part_of("msg_frame");
			data->tube_trough = part_of("tube_trough");
			data->tube_fill_hp = part_of("tube_fill_hp");
			data->tube_fill_mp = part_of("tube_fill_mp");
			data->sp_trough = part_of("sp_trough");
			data->sp_fill = part_of("sp_fill");
			data->hunger_trough = part_of("hunger_trough");
			data->hunger_fill = part_of("hunger_fill");
			data->socket = part_of("socket");
			data->ring_hover = part_of("ring_hover");
			data->orb_peace = part_of("orb_peace");
			data->orb_peace_hover = part_of("orb_peace_hover");
			data->orb_attack = part_of("orb_attack");
			data->orb_safe = part_of("orb_safe");
			data->orb_super = part_of("orb_super");
			data->mode_eye = part_of("mode_eye");
			data->mode_eye_lit = part_of("mode_eye_lit");
			data->mode_cross = part_of("mode_cross");
			data->mode_cross_lit = part_of("mode_cross_lit");

			const json& layout = config.at("hud_layout");
			const json& order = layout.at("menu_order");
			if (order.size() != menu_count)
				throw std::runtime_error("menu_order needs 6 buttons");
			for (int i = 0; i < menu_count; i++)
			{
				const std::string name = order.at(i).get<std::string>();
				data->menu_normal[i] = part_of("menu_" + name + "_normal");
				data->menu_hover[i] = part_of("menu_" + name + "_hover");
			}
			data->at_msg_frame = point_of(layout.at("msg_frame"));
			data->at_tube_hp = point_of(layout.at("tube_hp"));
			data->at_tube_mp = point_of(layout.at("tube_mp"));
			data->at_sp = point_of(layout.at("sp_trough"));
			data->at_hunger = point_of(layout.at("hunger_trough"));
			data->at_socket = point_of(layout.at("socket"));
			data->at_crusade = point_of(layout.at("crusade"));
			data->at_menu = point_of(layout.at("menu"));
			data->menu_step = layout.at("menu_step").get<int>();

			const json& rules = gauge_sheet.at("gauges");
			data->tube_fill = point_of(rules.at("tube").at("fill_offset"));
			data->tube_cap_left = rules.at("tube").at("cap_left").get<int>();
			data->tube_cap_right = rules.at("tube").at("cap_right").get<int>();
			data->sp_fill_at = point_of(rules.at("sp").at("fill_offset"));
			data->hunger_fill_at = point_of(rules.at("hunger").at("fill_offset"));
			data->hunger_cap = rules.at("hunger").at("cap").get<int>();

			data->art.load(renderer, std::move(atlas.pixels()));
		}
		catch (const std::exception& e)
		{
			hb::logger::warn("hud_kit: invalid kit ({})", e.what());
			return false;
		}

		m_data = std::move(data);
		return true;
	}

	void hud_kit::bar(float left, float top, float width, float height) const
	{
		if (!m_data)
			return;
		m_data->art.draw(m_data->bar.art, {left, top, width, height});
	}

	void hud_kit::exp(float left, int top, float width, uint64_t value, uint64_t max) const
	{
		if (!m_data)
			return;
		// The bar's top rows are its trough, so the fill stretches with the bar: the share of the art clipped to
		// the value, drawn over the same share of the stretched width
		const auto& f = m_data->exp_fill;
		const int shown = clipped(f.w, value, max);
		const float y = static_cast<float>(top);
		const float h = static_cast<float>(f.h);
		m_data->art.draw_clipped(f.art, {left, y, width, h}, {left, y, width * static_cast<float>(shown) / static_cast<float>(f.w), h});
	}

	void hud_kit::message_frame(int x, int top) const
	{
		if (m_data)
			m_data->draw(m_data->msg_frame, x + m_data->at_msg_frame.x, top + m_data->at_msg_frame.y);
	}

	void hud_kit::tube(hud_tube::type which, int origin_x, int top, int value, int max) const
	{
		if (!m_data)
			return;
		const kit_data& k = *m_data;
		const hud_kit_geometry::point at = which == hud_tube::hp ? k.at_tube_hp : k.at_tube_mp;
		const auto& fill = which == hud_tube::hp ? k.tube_fill_hp : k.tube_fill_mp;
		const auto& trough = k.tube_trough;
		const int x = origin_x + at.x;
		const int y = top + at.y;
		k.draw(trough, x, y);
		k.region(fill, 0, 0, clipped(fill.w, static_cast<uint64_t>(std::max(value, 0)), static_cast<uint64_t>(std::max(max, 0))),
			fill.h, x + k.tube_fill.x, y + k.tube_fill.y);
		k.region(trough, 0, 0, k.tube_cap_left, trough.h, x, y);
		k.region(trough, trough.w - k.tube_cap_right, 0, k.tube_cap_right, trough.h, x + trough.w - k.tube_cap_right, y);
	}

	void hud_kit::stamina(int origin_x, int top, int value, int max) const
	{
		if (!m_data)
			return;
		const kit_data& k = *m_data;
		const int x = origin_x + k.at_sp.x;
		const int y = top + k.at_sp.y;
		k.draw(k.sp_trough, x, y);
		k.region(k.sp_fill, 0, 0,
			clipped(k.sp_fill.w, static_cast<uint64_t>(std::max(value, 0)), static_cast<uint64_t>(std::max(max, 0))),
			k.sp_fill.h, x + k.sp_fill_at.x, y + k.sp_fill_at.y);
	}

	hud_rect hud_kit::tube_fill_rect(hud_tube::type which, int origin_x, int top) const
	{
		if (!m_data)
			return {};
		const kit_data& k = *m_data;
		const hud_kit_geometry::point at = which == hud_tube::hp ? k.at_tube_hp : k.at_tube_mp;
		const auto& fill = which == hud_tube::hp ? k.tube_fill_hp : k.tube_fill_mp;
		return {origin_x + at.x + k.tube_fill.x, top + at.y + k.tube_fill.y, fill.w, fill.h};
	}

	hud_rect hud_kit::stamina_fill_rect(int origin_x, int top) const
	{
		if (!m_data)
			return {};
		const kit_data& k = *m_data;
		return {origin_x + k.at_sp.x + k.sp_fill_at.x, top + k.at_sp.y + k.sp_fill_at.y, k.sp_fill.w, k.sp_fill.h};
	}

	void hud_kit::hunger(int origin_x, int top, int value, int max) const
	{
		if (!m_data)
			return;
		const kit_data& k = *m_data;
		const auto& trough = k.hunger_trough;
		const auto& fill = k.hunger_fill;
		const int x = origin_x + k.at_hunger.x;
		const int y = top + k.at_hunger.y;
		// Anchored at the bottom: the fill's lowest h rows, at the bottom of the fill rect
		const int h = clipped(fill.h, static_cast<uint64_t>(std::max(value, 0)), static_cast<uint64_t>(std::max(max, 0)));
		k.draw(trough, x, y);
		k.region(fill, 0, fill.h - h, fill.w, h, x + k.hunger_fill_at.x, y + k.hunger_fill_at.y + fill.h - h);
		k.region(trough, 0, 0, trough.w, k.hunger_cap, x, y);
		k.region(trough, 0, trough.h - k.hunger_cap, trough.w, k.hunger_cap, x, y + trough.h - k.hunger_cap);
	}

	void hud_kit::combat(int x, int top, hud_combat::type mode, bool hover) const
	{
		if (!m_data)
			return;
		const kit_data& k = *m_data;
		k.draw(k.socket, x + k.at_socket.x, top + k.at_socket.y);
		switch (mode)
		{
		case hud_combat::attack:      k.centred(k.orb_attack, x, top); break;
		case hud_combat::safe_attack: k.centred(k.orb_safe, x, top); break;
		default:                      k.centred(hover ? k.orb_peace_hover : k.orb_peace, x, top); break;
		}
		if (hover)
			k.centred(k.ring_hover, x, top);
	}

	void hud_kit::super_orb(int x, int top) const
	{
		if (m_data)
			m_data->centred(m_data->orb_super, x, top, 0.7f, true);
	}

	void hud_kit::crusade(int x, int top, bool aresden, bool hover) const
	{
		if (!m_data)
			return;
		const kit_data& k = *m_data;
		const auto& icon = aresden ? (hover ? k.mode_cross_lit : k.mode_cross) : (hover ? k.mode_eye_lit : k.mode_eye);
		k.draw(icon, x + k.at_crusade.x, top + k.at_crusade.y);
	}

	void hud_kit::menu(int x, int top, int hovered) const
	{
		if (!m_data)
			return;
		const kit_data& k = *m_data;
		for (int i = 0; i < menu_count; i++)
			k.draw(i == hovered ? k.menu_hover[i] : k.menu_normal[i], x + k.at_menu.x + i * k.menu_step, top + k.at_menu.y);
	}
}
