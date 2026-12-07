// panel_kit.cpp: Dialog panels and text buttons composed at runtime from the staged panel kit

#include "panel_kit.h"
#include "asset_library.h"
#include "button_frames.h"
#include "game.h"
#include "kit_art.h"
#include "kit_atlas.h"
#include "localization.h"
#include "renderer.h"
#include "text_renderer.h"
#include "text_lib.h"
#include "button.h"
#include "config_manager.h"
#include "check_box.h"
#include "dropdown.h"
#include "json.hpp"
#include "log.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using json = nlohmann::json;
using hb::shared::render::Color;

namespace hb::client
{
	/// <summary>Floor division matching Python's // for negative numerators too.</summary>
	/// <remarks>The kit's reference composer, compose.py, uses these semantics.</remarks>
	static int floor_div(int a, int b)
	{
		int q = a / b;
		if ((a % b != 0) && ((a < 0) != (b < 0)))
			q--;
		return q;
	}

	/// <summary>Reads an [r, g, b] colour, each channel 0..255; a value outside the range is a bad kit and throws rather than wrapping.</summary>
	static Color color_of(const json& value)
	{
		uint8_t c[3] = {};
		for (std::size_t i = 0; i < 3; i++)
		{
			const int v = value.at(i).get<int>();
			if (v < 0 || v > 255)
				throw std::runtime_error("colour channel out of range: " + std::to_string(v));
			c[i] = static_cast<uint8_t>(v);
		}
		return Color(c[0], c[1], c[2]);
	}

	static Color scaled(const Color& c, float k)
	{
		return Color(static_cast<uint8_t>(c.r * k), static_cast<uint8_t>(c.g * k), static_cast<uint8_t>(c.b * k));
	}

	/// <summary>Reads a recipe's "weight"; one the client does not know is a bad kit and throws.</summary>
	static hb::shared::text::font_weight::type weight_of(std::string_view name)
	{
		namespace font_weight = hb::shared::text::font_weight;
		if (name == "regular")
			return font_weight::regular;
		if (name == "semi_bold")
			return font_weight::semi_bold;
		if (name == "bold")
			return font_weight::bold;
		throw std::runtime_error("unknown text weight: " + std::string(name));
	}

	constexpr kit_point dialog_sizes[] = {{297, 376}, {364, 162}, {331, 303}};

	/// <summary>Returns a button's rect at position: the style's size, or from the text where the style leaves it 0.</summary>
	static kit_rect button_rect(const panel_kit& kit, const button_style& s, std::string_view text, kit_point position)
	{
		const int w = s.w > 0 ? s.w : kit.text_width(s.recipe, text) + 2 * s.auto_pad;
		return {position.x, position.y, w, s.h > 0 ? s.h : 20};
	}

	struct panel_kit::kit_data
	{
		struct piece
		{
			kit_art::source art;   // atlas pixels
			int w = 0, h = 0;      // game pixels
			bool flat = false;     // one colour: drawn as a fill

			/// <summary>Art larger than its game pixels (the small buttons, the rings, the skill arrows).</summary>
			bool is_hd() const { return art.width > w; }
		};

		struct text_draw
		{
			int dx = 0, dy = 0;
			Color color;
			bool is_fill = false;       // the caller's fill, not color
			float alpha = 1.0f;
			bool additive = false;
		};

		/// <summary>Ink box [left, right) x [top, bottom) of a run relative to its origin.</summary>
		struct ink_rect
		{
			int left = 0, top = 0, right = 0, bottom = 0;
		};

		/// <summary>The room a text must fit: in UI units, which decide its weight and size, and in window pixels.</summary>
		struct fit_room
		{
			int units = 0;   // 0: any width, the recipe's own run
			int pixels = 0;
			auto operator<=>(const fit_room&) const = default;
		};

		/// <summary>A text as it is drawn: whole, or shortened to its room, with the run that makes it fit and its ink (UI units).</summary>
		struct fitted_text
		{
			std::string text;
			hb::shared::text::text_run run;
			float left = 0.0f;
			float right = 0.0f;
			float solid_left = 0.0f;   // its solid sides, for a column's edge
			float solid_right = 0.0f;
		};

		struct text_recipe
		{
			// Ink boxes of the texts drawn so far, by text (string_view lookup: nothing is built per frame).
			// A std::map, so an entry's key stays put and its c_str() can be handed to draw_run.
			mutable std::map<std::string, ink_rect, std::less<>> inks;
			int face = -1;
			int px = 0;
			float tracking = 0.0f;
			hb::shared::text::font_weight::type weight = hb::shared::text::font_weight::regular;
			int cap_mid = 0;            // the row of the cap height's ("H") centre below the run origin
			float cap_middle = 0.0f;    // that centre itself, at 1:1
			Color fill{255, 255, 255};
			Color fill_hover{255, 255, 255};
			std::vector<text_draw> draws;

			bool strong = false;          // "antialias": "strong"
			bool smooth = false;          // "antialias": "smooth"
			bool pixel_offsets = false;   // "offsets": "screen_px"

			hb::shared::text::text_run run() const
			{
				hb::shared::text::text_run r{face, px, tracking, weight};
				r.strong = strong;
				r.smooth = smooth;
				r.pixel_offsets = pixel_offsets;
				return r;
			}

			// Button labels, and the texts of a weight, as they are drawn at the scale in force: by text, then room
			mutable std::map<std::string, std::map<fit_room, fitted_text>, std::less<>> fits;
		};

		struct border_style
		{
			std::string top, bottom, left, right, shadow;
			int thickness = 0;
			std::vector<float> alpha_top_left, alpha_bottom_right;
		};

		struct corner_style
		{
			std::string tl, tr, bl, br;
		};

		struct flourish_spec
		{
			const piece* mask = nullptr;   // <name>_white, resolved at load (the pieces map is fixed by then)
			float scale = 1.0f;
			Color tint;
			bool additive = false;
			float opacity = 1.0f;
			bool emboss = false;
			Color emboss_color;
		};

		// The sheet: nearest on whole window pixels at every scale (d-105). Mutable: drawing fills its bakes
		mutable kit_art art;
		// The scale and the units to a window pixel the recipes' fits are for
		mutable float fit_scale = 0.0f;
		mutable float fit_unit = 0.0f;
		mutable bool fit_settled = true;   // false while the scale is changing
		mutable std::chrono::steady_clock::time_point fit_changed;
		std::map<std::string, piece, std::less<>> pieces;
		std::map<std::string, std::string, std::less<>> backgrounds;
		std::map<std::string, border_style, std::less<>> borders;
		std::map<std::string, corner_style, std::less<>> corners;
		std::map<std::string, flourish_spec, std::less<>> flourishes;
		std::map<std::string, text_recipe, std::less<>> recipes;

		std::string inset_bevel, raised_bevel;
		int inset_margin = 3, raised_margin = 3;
		std::string rule_dark, rule_light, vrule_dark, vrule_light;
		int rule_height = 2, vrule_width = 2;
		std::string ring;
		std::string scroll_thumb;
		int scroll_track_w = 6;
		float scroll_darken = 0.8f;
		int label_gap = 4;
		button_style small, wide;

		// A button frame's 8 pieces, resolved once per frame prefix
		struct frame_set
		{
			const piece* tl = nullptr;
			const piece* t = nullptr;
			const piece* tr = nullptr;
			const piece* l = nullptr;
			const piece* r = nullptr;
			const piece* bl = nullptr;
			const piece* b = nullptr;
			const piece* br = nullptr;
		};

		// Memos (draw-path lookups and text measurement, filled on first use; never input state)
		mutable std::map<std::string, frame_set, std::less<>> frame_sets;

		const frame_set& frames_of(const std::string& prefix) const
		{
			auto it = frame_sets.find(prefix);
			if (it == frame_sets.end())
			{
				frame_set f{find(prefix + "_tl"), find(prefix + "_t"), find(prefix + "_tr"), find(prefix + "_l"),
					find(prefix + "_r"), find(prefix + "_bl"), find(prefix + "_b"), find(prefix + "_br")};
				it = frame_sets.emplace(prefix, f).first;
			}
			return it->second;
		}

		const piece* find(std::string_view name) const
		{
			auto it = pieces.find(name);
			return it == pieces.end() ? nullptr : &it->second;
		}

		const piece& need(const std::string& name) const
		{
			const piece* p = find(name);
			if (!p)
				throw std::runtime_error("missing frame " + name);
			return *p;
		}

		const text_recipe* recipe(std::string_view name) const
		{
			auto it = recipes.find(name);
			return it == recipes.end() ? nullptr : &it->second;
		}

		// ---------------------------------------------------------- the reference composer's primitives

		hb::shared::render::IRenderer* renderer = nullptr;      // not owned
		hb::shared::text::ITextRenderer* text = nullptr;        // not owned

		static art_rect rect_of(int x, int y, int w, int h)
		{
			return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h)};
		}

		/// <summary>Draws part of a piece (sx, sy, sw, sh in its art pixels) into a destination rect.</summary>
		void region(const piece& p, int sx, int sy, int sw, int sh, int x, int y, int w, int h, float alpha) const
		{
			art.draw({p.art.x + sx, p.art.y + sy, sw, sh}, rect_of(x, y, w, h), {alpha, {}});
		}

		/// <summary>Draws a whole piece at its game size; an HD one always the same number of pixels, so a state never jumps.</summary>
		void draw(const piece* p, int x, int y, float alpha, const hb::shared::render::draw_tint& tint = {}) const
		{
			if (!p)
				return;
			if (p->is_hd())
				art.draw_sized(p->art, rect_of(x, y, p->w, p->h), {alpha, tint});
			else
				art.draw(p->art, rect_of(x, y, p->w, p->h), {alpha, tint});
		}

		void draw(std::string_view name, int x, int y, float alpha) const
		{
			draw(find(name), x, y, alpha);
		}

		void stretch(std::string_view name, int x, int y, int w, int h, float alpha) const
		{
			const piece* p = find(name);
			if (p && w > 0 && h > 0)
				stretch(*p, x, y, w, h, {alpha, {}});
		}

		void stretch(const piece& p, int x, int y, int w, int h, const art_look& look) const
		{
			if (p.flat)
				art.fill(p.art, rect_of(x, y, w, h), look);
			else
				art.draw(p.art, rect_of(x, y, w, h), look);
		}

		/// <summary>Repeats the piece over the rect, the tile grid starting at the origin, clipped to the rect.</summary>
		void tile(std::string_view name, int x, int y, int w, int h, int origin_x, int origin_y, float alpha) const
		{
			tile(find(name), x, y, w, h, origin_x, origin_y, alpha);
		}

		void tile(const piece* p, int x, int y, int w, int h, int origin_x, int origin_y, float alpha) const
		{
			if (!p || w <= 0 || h <= 0 || p->w <= 0 || p->h <= 0)
				return;
			art.tile(p->art, p->w, p->h, rect_of(x, y, w, h), static_cast<float>(origin_x), static_cast<float>(origin_y), {alpha, {}});
		}

		void nine_slice(std::string_view name, int x, int y, int w, int h, int m, float alpha) const
		{
			const piece* p = find(name);
			if (!p)
				return;
			const int xs[3][4] = {{0, m, 0, m}, {m, p->w - m, m, w - m}, {p->w - m, p->w, w - m, w}};
			const int ys[3][4] = {{0, m, 0, m}, {m, p->h - m, m, h - m}, {p->h - m, p->h, h - m, h}};
			for (const auto& yr : ys)
			{
				for (const auto& xr : xs)
				{
					if (xr[3] > xr[2] && yr[3] > yr[2])
						region(*p, xr[0], yr[0], xr[1] - xr[0], yr[1] - yr[0],
							x + xr[2], y + yr[2], xr[3] - xr[2], yr[3] - yr[2], alpha);
				}
			}
		}

		std::string_view tile_of(std::string_view background) const
		{
			auto it = backgrounds.find(background);
			return it == backgrounds.end() ? std::string_view() : std::string_view(it->second);
		}

		/// <summary>Draws an inset: the field tiled from origin, an optional darkening, then the bevel.</summary>
		/// <remarks>The origin is the panel's (1, 1) so the field lines up with its cloth (kit_dialog passes it), else the inset's own (x + 1, y + 1).</remarks>
		void inset(const kit_rect& r, std::string_view field, float darken, float alpha, std::optional<kit_point> origin = {}) const
		{
			const kit_point o = origin.value_or(kit_point{r.x + 1, r.y + 1});
			if (!field.empty())
				tile(tile_of(field), r.x + 1, r.y + 1, r.w - 2, r.h - 2, o.x, o.y, alpha);
			if (darken > 0.0f)
				stretch("px_black", r.x + 1, r.y + 1, r.w - 2, r.h - 2, (1.0f - darken) * alpha);
			nine_slice(inset_bevel, r.x, r.y, r.w, r.h, inset_margin, alpha);
		}

		/// <summary>Returns a flourish's size at a scale (the mask resized and rounded, as the reference composer does).</summary>
		kit_point flourish_size(std::string_view name, float scale) const
		{
			auto it = flourishes.find(name);
			if (it == flourishes.end())
				return {};
			const piece* p = it->second.mask;
			const float sc = scale > 0.0f ? scale : it->second.scale;
			return {static_cast<int>(std::lround(p->w * sc)), static_cast<int>(std::lround(p->h * sc))};
		}

		/// <summary>Draws a flourish in the JSON's look (tint, blend, opacity, emboss) unless the caller's style overrides it; an override has no emboss.</summary>
		void flourish(std::string_view name, int cx, int cy, bool mirror, float scale, float alpha,
			const flourish_style* style) const
		{
			auto it = flourishes.find(name);
			if (it == flourishes.end())
				return;
			const flourish_spec& spec = it->second;
			const bool additive = style ? style->additive : spec.additive;
			const piece* p = spec.mask;
			const kit_point size = flourish_size(name, scale);
			const int x = cx - size.x / 2;
			const int y = cy - size.y / 2;
			auto put = [&](int dx, int dy, const Color& tint, bool additive, float opacity)
			{
				art.draw(p->art, rect_of(x + dx, y + dy, size.x, size.y),
					{opacity * alpha, {tint, additive ? hb::shared::render::BlendMode::Additive : hb::shared::render::BlendMode::Alpha}}, mirror);
			};
			if (!style && spec.emboss && !additive)
				put(1, 1, spec.emboss_color, false, 1.0f);
			if (style)
				put(0, 0, style->tint, additive, style->opacity);
			else
				put(0, 0, spec.tint, additive, spec.opacity);
		}

		// ---------------------------------------------------------- text recipes

		using ink_entry = std::pair<const std::string, ink_rect>;

		/// <summary>Returns the run's ink box in recipe r (its weight included) at 1:1, measured once per text.</summary>
		/// <remarks>The entry's key is the text, kept alive for draw_run.</remarks>
		const ink_entry& ink(const text_recipe& r, std::string_view s) const
		{
			auto it = r.inks.find(s);
			if (it != r.inks.end())
				return *it;
			std::string key(s);
			const hb::shared::text::ink_box box = text->measure_run(key, r.run());
			const ink_rect rect{static_cast<int>(std::floor(box.left)), static_cast<int>(std::floor(box.top)),
				static_cast<int>(std::ceil(box.right)), static_cast<int>(std::ceil(box.bottom))};
			return *r.inks.emplace(std::move(key), rect).first;
		}

		/// <summary>Draws each of a recipe's text draws, at dx, dy plus shift as an offset from the origin.</summary>
		/// <remarks>recolor draws every pass in fill, ignoring its own colour (panel_kit::text_recolored).
		/// shift (a caller's copy, such as a drop shadow) goes to draw_run as an offset, so it stays whole output
		/// pixels from the text at any UI scale (HH-0162).</remarks>
		/// <tags>text recipe, drop shadow, ui scale</tags>
		void passes(const text_recipe& r, const hb::shared::text::text_run& run, const std::string& s, float ox, float oy,
			const Color& fill, float alpha, bool recolor, kit_point shift) const
		{
			for (const text_draw& d : r.draws)
			{
				Color c = recolor || d.is_fill ? fill : d.color;
				const float a = std::clamp(d.alpha * alpha, 0.0f, 1.0f);
				c.a = static_cast<uint8_t>(a * 255.0f);
				const auto blend = d.additive ? hb::shared::render::BlendMode::Additive : hb::shared::render::BlendMode::Alpha;
				text->draw_run(ox, oy, d.dx + shift.x, d.dy + shift.y, s, run, c, blend);
			}
		}

		int width(const text_recipe& r, std::string_view s) const
		{
			if (!text)
				return 0;
			const ink_rect& i = ink(r, s).second;
			return i.right - i.left;
		}

		/// <summary>Returns the run origin's y for ink box i: the cap height ("H") centred on y, or the ink box itself for the middle anchor.</summary>
		static int origin_y(const text_recipe& r, const ink_rect& i, int y, text_anchor::type anchor)
		{
			if (anchor != text_anchor::middle)
				return y - r.cap_mid;
			return y - floor_div(i.top + i.bottom, 2);
		}

		/// <summary>Returns the run origin's y, on a window pixel, that draws the capitals' centre at middle (UI units) at the size drawn.</summary>
		/// <tags>cap height, vertical centring, ui scale</tags>
		/// <remarks>The half pixel an odd difference leaves goes above the capitals, as the 1:1 placement has it.</remarks>
		float drawn_origin_y(const hb::shared::text::text_run& run, float middle) const
		{
			const hb::shared::render::pixel_grid grid = renderer->ui_pixel_grid();
			const float top = (middle - text->drawn_cap_middle(run) - grid.y) / grid.unit_y;
			constexpr float tie = 1.0f / 64.0f;   // a half is never just under by rounding
			return grid.y + std::floor(top + 0.5f + tie) * grid.unit_y;
		}

		// A label that fits at no size this share of its own or larger is cut, marked with "..."
		static constexpr float smallest_label = 0.7f;
		// Smooth glyphs are made once the scale has held this long
		static constexpr std::chrono::milliseconds settle_time{150};

		/// <summary>Returns the run a button label is drawn with at every scale: the recipe's weight (a bold one then semi-bold), then
		/// a size smaller, down to smallest_label; the first that fits room (UI units) at 1:1, or the last.</summary>
		hb::shared::text::text_run decide(const text_recipe& r, const std::string& s, int room) const
		{
			namespace font_weight = hb::shared::text::font_weight;
			hb::shared::text::text_run run = r.run();
			run.match_caps = true;
			std::vector<font_weight::type> weights{r.weight};
			if (r.weight == font_weight::bold)
				weights.push_back(font_weight::semi_bold);
			const int smallest = static_cast<int>(std::ceil(static_cast<float>(r.px) * smallest_label));
			for (; run.pixel_size >= smallest; run.pixel_size--)
			{
				for (const font_weight::type weight : weights)
				{
					run.weight = weight;
					const hb::shared::text::ink_box box = text->measure_run(s, run);
					if (box.right - box.left <= static_cast<float>(room))
						return run;
				}
			}
			run.pixel_size = smallest;
			return run;
		}

		/// <summary>Returns the text as it fits its room, decided once per text, room and scale.</summary>
		/// <tags>text fit, font weight, button label, ui scale</tags>
		/// <remarks>Its weight and size come from 1:1 (decide), so a label is the same at every scale. The drawn size is a window pixel
		/// smaller, as often as needed, where hinting makes it wider than the room's pixels there. While the window is resized a smooth
		/// text is drawn hinted: its glyphs take tens of ms to rasterise at a new scale.</remarks>
		const fitted_text& fit(const text_recipe& r, std::string_view s, fit_room room) const
		{
			const hb::shared::render::pixel_grid grid = renderer->ui_pixel_grid();
			constexpr std::size_t max_texts = 1024;
			const bool changed = grid.scale != fit_scale || grid.unit_x != fit_unit;
			const bool settles = !changed && !fit_settled && std::chrono::steady_clock::now() - fit_changed >= settle_time;
			if (changed || settles)
			{
				for (const auto& [name, recipe] : recipes)
					recipe.fits.clear();
				fit_settled = settles || fit_scale == 0.0f;
				if (changed)
					fit_changed = std::chrono::steady_clock::now();
				fit_scale = grid.scale;
				fit_unit = grid.unit_x;
			}
			auto it = r.fits.find(s);
			if (it == r.fits.end())
			{
				if (r.fits.size() >= max_texts)
					r.fits.clear();
				it = r.fits.try_emplace(std::string(s)).first;
			}
			const auto [found, is_new] = it->second.try_emplace(room);
			fitted_text& f = found->second;
			if (!is_new)
				return f;

			const auto fits = [&](std::string_view shown, const hb::shared::text::text_run& run)
			{
				const hb::shared::text::ink_box box = text->measure_drawn_run(shown, run);
				const hb::shared::text::ink_box solid = text->measure_solid_run(shown, run);
				f = {std::string(shown), run, box.left, box.right, solid.left, solid.right};
				return room.units <= 0 || static_cast<int>(std::lround((box.right - box.left) / grid.unit_x)) <= room.pixels;
			};
			hb::shared::text::text_run run = room.units > 0 ? decide(r, it->first, room.units) : r.run();
			run.smooth = run.smooth && fit_settled;
			const int size = text->drawn_size(run);
			const int smallest = static_cast<int>(std::ceil(static_cast<float>(size) * smallest_label));
			if (fits(s, run))
				return f;
			while (size - run.shrink > smallest)
			{
				run.shrink++;
				if (fits(s, run))
					return f;
			}
			// Nothing fits: the last size, cut to the room (d-082)
			for (std::size_t n = s.size(); n > 0 && !fits(std::string(s.substr(0, n - 1)) + "...", run); n--)
				;
			return f;
		}

		/// <summary>Where a button's label goes, in window pixels, and the room between its caps.</summary>
		struct label_room
		{
			int units = 0;         // the room in UI units
			kit_art::span across;  // between the caps
			float centre = 0.0f;   // window pixels; the button's middle
		};

		/// <summary>The middle, in UI units, of the window pixels a row of the UI is drawn on.</summary>
		/// <tags>row centre, window pixels</tags>
		float row_middle(int y, int h) const
		{
			const hb::shared::render::pixel_grid grid = renderer->ui_pixel_grid();
			const kit_art::span rows = art.pixels_y(static_cast<float>(y), static_cast<float>(h));
			return grid.y + static_cast<float>(rows.from + rows.to) / 2.0f * grid.unit_y;
		}

		struct fitted_origin
		{
			float x = 0.0f;
			float y = 0.0f;
		};

		/// <summary>The run origin, on a window pixel, that places a fitted text by its drawn size.</summary>
		fitted_origin origin_of(const fitted_text& f, int x, float cap_y, text_anchor::type anchor, const label_room* button = nullptr) const
		{
			const hb::shared::render::pixel_grid grid = renderer->ui_pixel_grid();
			const float left = f.left / grid.unit_x, right = f.right / grid.unit_x;
			float px = (static_cast<float>(x) - grid.x) / grid.unit_x;
			if (button)
				px = button->centre;
			px -= anchor == text_anchor::lcap ? f.solid_left / grid.unit_x : anchor == text_anchor::rcap ? f.solid_right / grid.unit_x
				: (left + right) / 2.0f;
			// A smooth text stands on a fraction of a pixel, every other one on a whole one
			if (!f.run.smooth)
				px = std::floor(px + 0.5f);
			if (button)
				px = (std::max)((std::min)(px, static_cast<float>(button->across.to) - right), static_cast<float>(button->across.from) - left);
			return {grid.x + px * grid.unit_x, drawn_origin_y(f.run, cap_y)};
		}

		/// <summary>The middle of the capitals, in UI units, of text at y by anchor (draw_text without a row).</summary>
		float cap_centre(const text_recipe& r, const ink_rect& i, int y, text_anchor::type anchor) const
		{
			return static_cast<float>(origin_y(r, i, y, anchor)) + r.cap_middle;
		}

		/// <summary>Draws a button label, a text of a weight or one at a column's edge, placed by its drawn size.</summary>
		void draw_fitted(const text_recipe& r, const fitted_text& f, int x, float cap_y, text_anchor::type anchor, const Color& fill,
			float alpha, bool recolor, kit_point shift, const label_room* button = nullptr) const
		{
			const fitted_origin at = origin_of(f, x, cap_y, anchor, button);
			passes(r, f.run, f.text, at.x, at.y, fill, alpha, recolor, shift);
		}

		/// <summary>Draws text in recipe r at (x, y) by anchor.</summary>
		/// <remarks>The capitals are centred where the 1:1 text at y has them, or, with row_h, in the middle of the row of that
		/// height, whose own middle y is (at 1:1 they keep that y).</remarks>
		void draw_text(const text_recipe& r, std::string_view s, int x, int y, text_anchor::type anchor,
			const Color& fill, float alpha, bool recolor = false, kit_point shift = {}, int row_h = 0,
			const label_room* button = nullptr) const
		{
			if (!text || s.empty())
				return;
			const auto& [whole, i] = ink(r, s);
			const bool in_row = row_h > 0 && renderer->ui_pixel_grid().scale != 1.0f;
			const float middle = in_row ? row_middle(y - row_h / 2, row_h) : cap_centre(r, i, y, anchor);
			const bool column = anchor == text_anchor::lcap || anchor == text_anchor::rcap;
			if (button || column || r.strong || r.weight != hb::shared::text::font_weight::regular)
			{
				const fit_room room = button ? fit_room{(std::max)(button->units, 1), (std::max)(button->across.size(), 1)} : fit_room{};
				draw_fitted(r, fit(r, s, room), x, middle, anchor, fill, alpha, recolor, shift, button);
				return;
			}
			const int ox = x - floor_div(i.left + i.right, 2);
			passes(r, r.run(), whole, static_cast<float>(ox), drawn_origin_y(r.run(), middle), fill, alpha, recolor, shift);
		}
	};

	panel_kit::panel_kit() = default;
	panel_kit::~panel_kit() = default;

	void panel_kit::unload()
	{
		m_data.reset();
	}

	bool panel_kit::load(hb::shared::render::IRenderer& renderer)
	{
		unload();
		constexpr std::string_view config_path = "general/config/panel_kit.json";
		auto data = std::make_unique<kit_data>();
		try
		{
			const json doc = json::parse(hb::client::asset_library::get().read_text(config_path));
			// Every frame names its picture; a frame without a rect is the whole picture, one without a size is drawn at
			// the picture's logical size
			hb::client::kit_atlas atlas;
			const json& frames = doc.at("frames");
			if (frames.empty())
				throw std::runtime_error("no frames");
			for (const auto& [name, f] : frames.items())
				atlas.add(f.at("image").get<std::string>());
			atlas.pack();
			for (const auto& [name, f] : frames.items())
			{
				const std::string image = f.at("image").get<std::string>();
				const hb::shared::geometry::GameRectangle whole = atlas.where(image);
				const std::optional<hb::client::sheet_info> sheet = hb::client::asset_library::get().sheet(image);
				kit_data::piece p;
				p.art = f.contains("x") ? kit_art::source{whole.x + f.at("x").get<int>(), whole.y + f.at("y").get<int>(),
					f.at("w").get<int>(), f.at("h").get<int>()} : whole;
				p.w = f.contains("size") ? f.at("size").at(0).get<int>() : (sheet ? sheet->logical_width : 0);
				p.h = f.contains("size") ? f.at("size").at(1).get<int>() : (sheet ? sheet->logical_height : 0);
				if (p.w <= 0 || p.h <= 0)
					throw std::runtime_error("frame " + name + " has an empty size");
				if ((p.art.width > p.w) != (p.art.height > p.h))
					throw std::runtime_error("frame " + name + " has art larger than its size on one axis only");
				if (p.art.x < whole.x || p.art.y < whole.y || p.art.Right() > whole.Right() || p.art.Bottom() > whole.Bottom())
					throw std::runtime_error("frame " + name + " lies outside its picture " + image);
				data->pieces[name] = p;
			}

			data->art.load(renderer, std::move(atlas.pixels()));
			for (auto& [name, p] : data->pieces)
			{
				data->art.check(p.art, name);
				p.flat = data->art.is_flat(p.art);
			}

			for (const auto& [name, b] : doc.at("backgrounds").items())
			{
				const std::string tile = b.at("tile").get<std::string>();
				const kit_data::piece& t = data->need(tile);
				data->art.bake_ahead(t.art, t.w, t.h);
				data->backgrounds[name] = tile;
			}

			for (const auto& [name, b] : doc.at("border_styles").items())
			{
				kit_data::border_style s;
				s.top = b.at("top").get<std::string>();
				s.bottom = b.at("bottom").get<std::string>();
				s.left = b.at("left").get<std::string>();
				s.right = b.at("right").get<std::string>();
				s.thickness = b.at("thickness").get<int>();
				const json& sh = b.at("inner_shadow");
				s.shadow = sh.at("piece").get<std::string>();
				s.alpha_top_left = sh.at("alpha_top_left").get<std::vector<float>>();
				s.alpha_bottom_right = sh.at("alpha_bottom_right").get<std::vector<float>>();
				const std::size_t rows = sh.at("rows").get<std::size_t>();
				if (s.alpha_top_left.size() < rows || s.alpha_bottom_right.size() < rows)
					throw std::runtime_error("border " + name + ": fewer shadow alphas than rows");
				s.alpha_top_left.resize(rows);
				s.alpha_bottom_right.resize(rows);
				for (const std::string* n : {&s.top, &s.bottom, &s.left, &s.right, &s.shadow})
					data->need(*n);
				data->borders[name] = std::move(s);
			}

			for (const auto& [name, c] : doc.at("corner_styles").items())
			{
				kit_data::corner_style s{c.at("tl").get<std::string>(), c.at("tr").get<std::string>(),
					c.at("bl").get<std::string>(), c.at("br").get<std::string>()};
				for (const std::string* n : {&s.tl, &s.tr, &s.bl, &s.br})
					data->need(*n);
				data->corners[name] = std::move(s);
			}

			const json& inner = doc.at("inner");
			data->inset_bevel = inner.at("inset").at("bevel").get<std::string>();
			data->inset_margin = inner.at("inset").at("margin").get<int>();
			data->raised_bevel = inner.at("raised").at("bevel").get<std::string>();
			data->raised_margin = inner.at("raised").at("margin").get<int>();
			data->rule_dark = inner.at("rule").at("dark").get<std::string>();
			data->rule_light = inner.at("rule").at("light").get<std::string>();
			data->rule_height = inner.at("rule").at("height").get<int>();
			data->vrule_dark = inner.at("vrule").at("dark").get<std::string>();
			data->vrule_light = inner.at("vrule").at("light").get<std::string>();
			data->vrule_width = inner.at("vrule").at("width").get<int>();
			data->ring = inner.at("slot_ring").at("piece").get<std::string>();
			data->scroll_thumb = inner.at("scrollbar").at("thumb").get<std::string>();
			data->scroll_track_w = inner.at("scrollbar").at("track_w").get<int>();
			data->scroll_darken = inner.at("scrollbar").at("groove_darken").get<float>();
			for (const std::string* n : {&data->inset_bevel, &data->raised_bevel, &data->rule_dark, &data->rule_light,
				&data->vrule_dark, &data->vrule_light, &data->ring, &data->scroll_thumb})
				data->need(*n);
			data->need("px_black");

			for (const auto& [name, f] : doc.at("flourishes").items())
			{
				if (!f.is_object())
					continue;   // notes
				kit_data::flourish_spec s;
				s.scale = f.at("scale").get<float>();
				s.tint = color_of(f.at("tint"));
				s.additive = f.at("blend").get<std::string>() == "additive";
				s.opacity = f.at("opacity").get<float>();
				if (f.contains("emboss") && f.at("emboss").is_array())
				{
					s.emboss = true;
					s.emboss_color = color_of(f.at("emboss"));
				}
				s.mask = &data->need(name + "_white");
				data->flourishes[name] = s;
			}

			// Text recipes: only those with a TTF face (the "value" recipe is the client's default text)
			hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer();
			if (!text)
				throw std::runtime_error("no text renderer");
			for (const auto& [name, r] : doc.at("text_recipes").items())
			{
				if (!r.is_object() || !r.contains("font"))
					continue;
				const std::string font = r.at("font").get<std::string>();
				if (font.size() < 4 || font.substr(font.size() - 4) != ".ttf" || font.find_first_of("/\\") != std::string::npos)
					continue;
				kit_data::text_recipe rec;
				// "smooth": linear glyph sampling (else nearest)
				rec.face = text->load_face(("general/fonts/" + font).c_str(), r.value("smooth", true));
				if (rec.face < 0)
					throw std::runtime_error("cannot load general/fonts/" + font);
				rec.px = r.at("px").get<int>();
				rec.tracking = r.value("tracking", 0.0f);
				rec.weight = weight_of(r.value("weight", std::string("regular")));
				// A look several recipes share: the draws, the edges and the offsets
				const json& look = r.contains("effect") ? doc.at("text_effects").at(r.at("effect").get<std::string>()) : r;
				const std::string antialias = look.value("antialias", std::string("normal"));
				rec.strong = antialias == "strong";
				rec.smooth = antialias == "smooth";
				rec.pixel_offsets = look.value("offsets", std::string("ui")) == "screen_px";
				const hb::shared::text::ink_box cap = text->measure_run("H", rec.run());
				rec.cap_mid = floor_div(static_cast<int>(std::floor(cap.top)) + static_cast<int>(std::ceil(cap.bottom)), 2);
				rec.cap_middle = (cap.top + cap.bottom) / 2.0f;
				if (const json& own = r.contains("fill") ? r : look; own.contains("fill"))
					rec.fill = color_of(own.at("fill"));
				rec.fill_hover = r.contains("fill_hover") ? color_of(r.at("fill_hover")) : rec.fill;
				for (const json& d : look.at("draws"))
				{
					kit_data::text_draw draw;
					draw.dx = d.value("dx", 0);
					draw.dy = d.value("dy", 0);
					draw.alpha = d.value("alpha", 1.0f);
					draw.additive = d.value("blend", std::string("normal")) == "additive";
					const json& col = d.at("color");
					if (col.is_string())
					{
						if (col.get<std::string>() != "fill")
							throw std::runtime_error("text draw colour is neither fill nor a colour");
						draw.is_fill = true;
					}
					else
					{
						draw.color = color_of(col);
					}
					rec.draws.push_back(draw);
				}
				if (name == "field_label")
					data->label_gap = r.value("gap_to_value_box", 4);
				data->recipes[name] = std::move(rec);
			}

			const json& b = doc.at("buttons");
			const std::string tl = b.at("frame").at("tl").get<std::string>();
			if (tl.size() < 3 || tl.substr(tl.size() - 3) != "_tl")
				throw std::runtime_error("button frame tl is not <prefix>_tl");
			button_style base;
			base.face_normal = b.at("states").at("normal").at("face").get<std::string>();
			base.face_hover = b.at("states").at("hover").at("face").get<std::string>();
			base.frame = tl.substr(0, tl.size() - 3);
			base.cap_left = b.at("caps").at("left").get<std::string>();
			base.cap_right = b.at("caps").at("right").get<std::string>();
			base.cap_inset = b.at("caps").at("inset").get<int>();
			for (const std::string_view edge : {"_tl", "_t", "_tr", "_l", "_r", "_bl", "_b", "_br"})
				data->need(base.frame + std::string(edge));
			for (const std::string* n : {&base.face_normal, &base.face_hover, &base.cap_left, &base.cap_right})
				data->need(*n);
			data->small = base;
			data->wide = base;
			data->small.recipe = b.at("label_styles").at("small").get<std::string>();
			data->wide.recipe = b.at("label_styles").at("wide").get<std::string>();
			data->small.w = b.at("sizes").at("small").at(0).get<int>();
			data->small.h = b.at("sizes").at("small").at(1).get<int>();
			data->wide.w = b.at("sizes").at("wide").at(0).get<int>();
			data->wide.h = b.at("sizes").at("wide").at(1).get<int>();
			if (data->small.w != regular_button.x || data->small.h != regular_button.y || data->wide.w != large_button.x || data->wide.h != large_button.y)
				throw std::runtime_error("button sizes are not the client's (panel_kit.json is from another build)");
			if (!data->recipe(data->small.recipe) || !data->recipe(data->wide.recipe))
				throw std::runtime_error("button label recipe missing");
			// The dialogs draw these by name
			for (const std::string_view name : {"title_red", "heading", "category_title", "section_title", "field_label", "row_value"})
			{
				if (!data->recipe(name))
					throw std::runtime_error("text recipe missing: " + std::string(name));
			}
		}
		catch (const std::exception& e)
		{
			hb::logger::error("panel_kit: invalid kit in {} ({})", config_path, e.what());
			return false;
		}

		data->renderer = &renderer;
		data->text = hb::shared::text::GetTextRenderer();
		m_data = std::move(data);
		return true;
	}

	const button_style& panel_kit::style_of(button_layout::type layout) const
	{
		static const button_style none;
		if (!m_data)
			return none;
		return layout == button_layout::wide ? m_data->wide : m_data->small;
	}

	kit_point panel_kit::size_of(dialog_size::type size)
	{
		return dialog_sizes[size <= dialog_size::sys_menu ? size : dialog_size::character];
	}

	void panel_kit::compose(int x, int y, int w, int h, const panel_style& style, float alpha) const
	{
		if (!m_data || w <= 0 || h <= 0)
			return;
		const kit_data& k = *m_data;
		if (!style.background.empty())
			k.tile(k.tile_of(style.background), x + 1, y + 1, w - 2, h - 2, x + 1, y + 1, alpha);

		auto border = k.borders.find(style.border);
		if (border != k.borders.end())
		{
			const kit_data::border_style& b = border->second;
			const int t = b.thickness;
			for (std::size_t i = 0; i < b.alpha_top_left.size(); i++)
			{
				const int n = static_cast<int>(i);
				const float a1 = b.alpha_top_left[i] * alpha;
				const float a2 = b.alpha_bottom_right[i] * alpha;
				k.stretch(b.shadow, x + t, y + t + n, w - 2 * t, 1, a1);
				k.stretch(b.shadow, x + t, y + h - t - n - 1, w - 2 * t, 1, a2);
				k.stretch(b.shadow, x + t + n, y + t, 1, h - 2 * t, a1);
				k.stretch(b.shadow, x + w - t - n - 1, y + t, 1, h - 2 * t, a2);
			}
			k.tile(b.left, x, y, t, h, x, y, alpha);
			k.tile(b.right, x + w - t, y, t, h, x + w - t, y, alpha);
			k.tile(b.top, x, y, w, t, x, y, alpha);
			k.tile(b.bottom, x, y + h - t, w, t, x, y + h - t, alpha);
		}

		auto corner = k.corners.find(style.corner);
		if (corner != k.corners.end())
		{
			const kit_data::corner_style& c = corner->second;
			const kit_data::piece& tr = k.need(c.tr);
			const kit_data::piece& bl = k.need(c.bl);
			const kit_data::piece& br = k.need(c.br);
			k.draw(c.tl, x, y, alpha);
			k.draw(c.tr, x + w - tr.w, y, alpha);
			k.draw(c.bl, x, y + h - bl.h, alpha);
			k.draw(c.br, x + w - br.w, y + h - br.h, alpha);
		}
	}

	void panel_kit::inset(const kit_rect& r, std::string_view field, float darken, float alpha,
		std::optional<kit_point> tile_origin) const
	{
		if (m_data)
			m_data->inset(r, field, darken, alpha, tile_origin);
	}

	void panel_kit::raised(const kit_rect& r, float alpha) const
	{
		if (m_data)
			m_data->nine_slice(m_data->raised_bevel, r.x, r.y, r.w, r.h, m_data->raised_margin, alpha);
	}

	void panel_kit::rule(int x, int y, int w, float alpha) const
	{
		if (!m_data)
			return;
		const int h = m_data->rule_height;
		for (int i = 0; i < h; i++)
			m_data->stretch(i < h / 2 ? m_data->rule_dark : m_data->rule_light, x, y + i, w, 1, alpha);
	}

	void panel_kit::vrule(int x, int y, int h, float alpha) const
	{
		if (!m_data)
			return;
		const int w = m_data->vrule_width;
		for (int i = 0; i < w; i++)
			m_data->stretch(i < w / 2 ? m_data->vrule_dark : m_data->vrule_light, x + i, y, 1, h, alpha);
	}

	void panel_kit::slot_ring(int cx, int cy, float alpha) const
	{
		if (!m_data)
			return;
		const kit_data::piece& ring = m_data->need(m_data->ring);
		m_data->draw(m_data->ring, cx - ring.w / 2, cy - ring.h / 2, alpha);
	}

	void panel_kit::scrollbar(const kit_rect& r, float pos, float alpha) const
	{
		if (!m_data)
			return;
		const int tw = m_data->scroll_track_w;
		groove({r.x + (r.w - tw) / 2, r.y, tw, r.h}, alpha);
		const kit_data::piece& thumb = m_data->need(m_data->scroll_thumb);
		const int ty = r.y + static_cast<int>(std::lround((r.h - thumb.h) * std::clamp(pos, 0.0f, 1.0f)));
		m_data->draw(m_data->scroll_thumb, r.x + (r.w - thumb.w) / 2, ty, alpha);
	}

	void panel_kit::groove(const kit_rect& r, float alpha) const
	{
		if (m_data)
			m_data->inset(r, {}, m_data->scroll_darken, alpha);
	}

	void panel_kit::thumb(int cx, int cy, float alpha) const
	{
		if (!m_data)
			return;
		const kit_data::piece& t = m_data->need(m_data->scroll_thumb);
		m_data->draw(m_data->scroll_thumb, cx - t.w / 2, cy - t.h / 2, alpha);
	}

	bool panel_kit::piece(std::string_view name, int x, int y, float alpha, const Color* tint) const
	{
		const kit_data::piece* p = m_data ? m_data->find(name) : nullptr;
		if (!p)
			return false;
		m_data->draw(p, x, y, alpha, tint ? hb::shared::render::draw_tint{*tint} : hb::shared::render::draw_tint{});
		return true;
	}

	float panel_kit::scrollbar_pos_at(const kit_rect& r, int y) const
	{
		if (!m_data)
			return 0.0f;
		const int th = m_data->need(m_data->scroll_thumb).h;
		if (r.h <= th)
			return 0.0f;
		return std::clamp(static_cast<float>(y - r.y - th / 2) / static_cast<float>(r.h - th), 0.0f, 1.0f);
	}

	void panel_kit::flourish(std::string_view name, int cx, int cy, bool mirror, float scale, float alpha,
		const flourish_style* style) const
	{
		if (m_data)
			m_data->flourish(name, cx, cy, mirror, scale, alpha, style);
	}

	kit_point panel_kit::flourish_size(std::string_view name, float scale) const
	{
		return m_data ? m_data->flourish_size(name, scale) : kit_point{};
	}

	void panel_kit::button(const button_style& style, std::string_view text, const kit_rect& r, bool hover, float alpha) const
	{
		if (!m_data)
			return;
		const kit_data& k = *m_data;
		const int x = r.x, y = r.y, w = r.w, h = r.h;
		k.tile(hover ? style.face_hover : style.face_normal, x + 1, y + 1, w - 2, h - 2, x + 1, y + 1, alpha);

		const kit_data::frame_set& f = k.frames_of(style.frame);
		if (f.t && f.b && f.l && f.r)
		{
			k.tile(f.t, x + 4, y, w - 8, f.t->h, x + 4, y, alpha);
			k.tile(f.b, x + 4, y + h - f.b->h, w - 8, f.b->h, x + 4, y + h - f.b->h, alpha);
			k.tile(f.l, x, y + 4, f.l->w, h - 8, x, y + 4, alpha);
			k.tile(f.r, x + w - f.r->w, y + 4, f.r->w, h - 8, x + w - f.r->w, y + 4, alpha);
		}
		k.draw(f.tl, x, y, alpha);
		k.draw(f.tr, x + w - 4, y, alpha);
		k.draw(f.bl, x, y + h - 4, alpha);
		k.draw(f.br, x + w - 4, y + h - 4, alpha);

		if (const kit_data::piece* cl = k.find(style.cap_left))
			k.draw(cl, x + style.cap_inset, y + (h - cl->h) / 2, alpha);
		if (const kit_data::piece* cr = k.find(style.cap_right))
			k.draw(cr, x + w - style.cap_inset - cr->w, y + (h - cr->h) / 2, alpha);

		if (const kit_data::text_recipe* recipe = k.recipe(style.recipe))
		{
			constexpr int frame_corner = 4;
			const kit_data::piece* cl = k.find(style.cap_left);
			const kit_data::piece* cr = k.find(style.cap_right);
			const int left = cl ? style.cap_inset + cl->w : frame_corner;
			const int right = cr ? style.cap_inset + cr->w : frame_corner;
			const kit_art::span sides = k.art.pixels_x(static_cast<float>(x), static_cast<float>(w));
			const kit_data::label_room room{w - left - right, k.art.pixels_x(static_cast<float>(x + left), static_cast<float>(w - left - right)),
				static_cast<float>(sides.from + sides.to) / 2.0f};
			k.draw_text(*recipe, text, x + w / 2, y + h / 2, text_anchor::cap, hover ? recipe->fill_hover : recipe->fill, 1.0f,
				false, {}, h, &room);
		}
	}

	// ------------------------------------------------------------------ form controls

	void panel_kit::fill(const kit_rect& r, const Color& color, float alpha) const
	{
		const kit_data::piece* p = m_data ? m_data->find("px_white") : nullptr;
		if (!p || r.w <= 0 || r.h <= 0)
			return;
		m_data->stretch(*p, r.x, r.y, r.w, r.h, {alpha, {color}});
	}

	void panel_kit::diamond(int cx, int cy, int radius, const Color& fill_color, const Color& outline, float alpha) const
	{
		for (int dy = -radius; dy <= radius; dy++)
		{
			const int half = radius - std::abs(dy);
			fill({cx - half, cy + dy, 2 * half + 1, 1}, outline, alpha);
			if (half > 0 && std::abs(dy) < radius)
				fill({cx - half + 1, cy + dy, 2 * half - 1, 1}, fill_color, alpha);
		}
	}

	/// <summary>Returns the name of a dropdown's square arrow piece.</summary>
	/// <tags>dropdown, kit piece</tags>
	static std::string_view dropdown_arrow(bool enabled, bool open)
	{
		return !enabled ? "btn_sq_left_dark" : (open ? "btn_sq_down" : "btn_sq_left");
	}

	void panel_kit::dropdown_field(const kit_rect& r, const std::string& value, bool enabled, bool open,
		const form_style& style, float alpha) const
	{
		if (!m_data)
			return;
		inset(r, style.field, enabled ? style.field_darken : style.field_darken_disabled, alpha);
		const Color& color = !enabled ? style.text_disabled : (open ? style.text_open : style.text);
		const kit_rect value_rect = dropdown_value_rect(r, enabled, open, style);
		// The arrow stands right of the value's rect, so it goes before the text and joins the inset's UI batch
		if (const kit_data::piece* p = m_data->find(dropdown_arrow(enabled, open)))
			m_data->draw(p, value_rect.x + value_rect.w + 1, r.y + (r.h - p->h) / 2, alpha);
		clipped_text(value_rect, value, color);
	}

	kit_rect panel_kit::dropdown_value_rect(const kit_rect& r, bool enabled, bool open, const form_style& style) const
	{
		const kit_data::piece* p = m_data ? m_data->find(dropdown_arrow(enabled, open)) : nullptr;
		const int arrow_x = p ? r.x + r.w - p->w - 2 : r.x + r.w;
		// The value stops short of the arrow ("2560 x 1440 (16:9) - Desktop" is wider than the field)
		return {r.x + style.text_x, r.y, arrow_x - 1 - r.x - style.text_x, r.h};
	}

	bool panel_kit::fits_clipped(int w, std::string_view text)
	{
		return hb::shared::text::measure_drawn_width(hb::shared::text::FONT_ID_DEFAULT, text) <= w;
	}

	void panel_kit::clipped_text(const kit_rect& r, const std::string& text, const Color& color, float alpha, hb::shared::text::Align align) const
	{
		if (!m_data || r.w <= 0 || r.h <= 0)
			return;
		hb::shared::render::IRenderer& renderer = *m_data->renderer;
		const hb::shared::geometry::GameRectangle prev = renderer.get_clip_area();
		const int left = (std::max)(prev.Left(), r.x);
		const int top = (std::max)(prev.Top(), r.y);
		const int right = (std::min)(prev.Right(), r.x + r.w);
		const int bottom = (std::min)(prev.Bottom(), r.y + r.h);
		if (right > left && bottom > top)
		{
			renderer.set_clip_area(left, top, right - left, bottom - top);
			// A text past its rect is marked with "..." (d-082)
			constexpr std::string_view cut_mark = "...";
			std::string shown = text;
			if (!fits_clipped(r.w, text))
			{
				const int mark_w = hb::shared::text::measure_drawn_width(hb::shared::text::FONT_ID_DEFAULT, cut_mark);
				while (!shown.empty() && !fits_clipped(r.w - mark_w - 1, shown))
					shown.pop_back();
				shown += cut_mark;
			}
			hb::shared::text::draw_text_aligned(hb::shared::text::FONT_ID_DEFAULT, r.x, r.y, r.w, r.h, shown,
				hb::shared::text::TextStyle(color, alpha).with_solid_edge(), align);
			renderer.set_clip_area(prev.Left(), prev.Top(), prev.Right() - prev.Left(), prev.Bottom() - prev.Top());
		}
	}

	void panel_kit::list_box(const kit_rect& r, const form_style& style, float alpha) const
	{
		if (!m_data)
			return;
		const kit_data& k = *m_data;
		if (style.shadow > 0.0f && style.shadow_blur > 0)
		{
			const double sigma = static_cast<double>(style.shadow_blur);
			const int reach = 3 * style.shadow_blur;
			for (int d = 1; d <= reach; d++)
			{
				const double once = 0.5 * std::erfc((d - 0.5) / (sigma * std::sqrt(2.0)));
				const float a = static_cast<float>(1.0 - std::pow(1.0 - once, (std::max)(style.shadow_passes, 1))) * style.shadow * alpha;
				k.stretch("px_black", r.x - d, r.y, 1, r.h + d, a);
				k.stretch("px_black", r.x + r.w - 1 + d, r.y, 1, r.h + d, a);
				k.stretch("px_black", r.x - d + 1, r.y + r.h - 1 + d, r.w + 2 * d - 2, 1, a);
			}
		}
		// The darker stone cloth framed by the inset's bevel (user, 2026-11-25: "use the inset for the border",
		// "keep the darker background though")
		k.tile(k.tile_of("stone_cloth"), r.x, r.y, r.w, r.h, r.x, r.y, alpha);
		k.stretch("px_black", r.x, r.y, r.w, r.h, (1.0f - style.list_darken) * alpha);
		k.nine_slice(k.inset_bevel, r.x, r.y, r.w, r.h, k.inset_margin, alpha);
	}

	void panel_kit::check_box(const kit_rect& r, bool checked, bool enabled, const form_style& style, float alpha) const
	{
		inset(r, style.field, enabled ? style.field_darken : style.field_darken_disabled, alpha);
		if (!checked)
			return;
		const kit_rect tick{r.x + 3, r.y + 3, r.w - 6, r.h - 6};
		raised(tick, alpha);
		fill({tick.x + 1, tick.y + 1, tick.w - 2, tick.h - 2}, enabled ? style.mark : scaled(style.mark, 0.6f), alpha);
	}

	void skin_dropdown(cc::dropdown& control, const panel_kit& kit, const form_style& style)
	{
		control.set_render_handler([&kit, style](const cc::control& c)
		{
			const auto& d = static_cast<const cc::dropdown&>(c);
			const cc::rect sb = d.screen_bounds();
			kit.dropdown_field({sb.x, sb.y, sb.w, sb.h}, d.selected_text(), d.is_effectively_enabled(), d.is_open(),
				style, d.opacity());
		});
		control.set_list_render_handler([&kit, style](const cc::control& c)
		{
			const auto& d = static_cast<const cc::dropdown&>(c);
			const float alpha = d.opacity();
			const cc::rect lb = d.list_bounds();
			kit.list_box({lb.x, lb.y, lb.w, lb.h}, style, alpha);
			const int last = d.first_visible() + d.visible_rows();
			for (int i = d.first_visible(); i < last; i++)
			{
				const cc::rect row = d.row_bounds(i);
				const bool hot = i == d.hot_row();
				const bool current = i == d.selected();
				if (hot)
					kit.fill({row.x, row.y, row.w, row.h}, style.row_hover, alpha);
				if (current)
					kit.diamond(row.x + style.mark_x, row.y + row.h / 2, 3, style.mark, style.mark_outline, alpha);
				const Color& color = hot ? style.text_open : (current ? style.text_current : style.text);
				kit.clipped_text({row.x + style.row_text_x, row.y, row.w - style.row_text_x, row.h}, d.options()[i], color);
			}
			if (d.is_scrollable())
			{
				const cc::rect bar = d.scrollbar_bounds();
				kit.scrollbar({bar.x, bar.y, bar.w, bar.h}, d.scroll_pos(), alpha);
			}
		});
	}

	std::string cut_dropdown_text(const cc::control& root, const panel_kit& kit, const form_style& style)
	{
		const cc::dropdown* shown = nullptr;
		root.walk([&shown](const cc::control& c)
		{
			const auto* d = dynamic_cast<const cc::dropdown*>(&c);
			if (d && d->is_effectively_visible() && (d->is_open() || (!shown && d->is_hovered())))
				shown = d;
		});
		if (!shown)
			return {};
		if (!shown->is_open())
		{
			const cc::rect sb = shown->screen_bounds();
			const int room = kit.dropdown_value_rect({sb.x, sb.y, sb.w, sb.h}, shown->is_effectively_enabled(), false, style).w;
			return panel_kit::fits_clipped(room, shown->selected_text()) ? std::string{} : shown->selected_text();
		}
		const int hot = shown->hot_row();
		if (hot < 0 || hot >= shown->option_count())
			return {};
		const std::string& option = shown->options()[static_cast<std::size_t>(hot)];
		return panel_kit::fits_clipped(shown->row_bounds(hot).w - style.row_text_x, option) ? std::string{} : option;
	}

	void skin_check_box(cc::check_box& control, const panel_kit& kit, const form_style& style)
	{
		control.set_render_handler([&kit, style](const cc::control& c)
		{
			const auto& box = static_cast<const cc::check_box&>(c);
			const cc::rect sb = box.screen_bounds();
			kit.check_box({sb.x, sb.y, sb.w, sb.h}, box.is_checked(), box.is_effectively_enabled(), style, box.opacity());
		});
	}

	void panel_kit::text(std::string_view recipe, std::string_view text, int x, int y, text_anchor::type anchor,
		const Color& fill, float alpha, int row_h) const
	{
		if (!m_data)
			return;
		if (const kit_data::text_recipe* r = m_data->recipe(recipe))
			m_data->draw_text(*r, text, x, y, anchor, fill, alpha, false, {}, row_h);
	}

	void panel_kit::text_recolored(std::string_view recipe, std::string_view text, int x, int y, text_anchor::type anchor,
		const Color& color, float alpha, kit_point shift, int row_h) const
	{
		if (!m_data)
			return;
		if (const kit_data::text_recipe* r = m_data->recipe(recipe))
			m_data->draw_text(*r, text, x, y, anchor, color, alpha, true, shift, row_h);
	}

	Color panel_kit::recipe_fill(std::string_view recipe, bool hover) const
	{
		const kit_data::text_recipe* r = m_data ? m_data->recipe(recipe) : nullptr;
		if (!r)
			return {};
		return hover ? r->fill_hover : r->fill;
	}

	int panel_kit::label_gap() const
	{
		return m_data ? m_data->label_gap : 4;
	}

	int panel_kit::text_width(std::string_view recipe, std::string_view text) const
	{
		const kit_data::text_recipe* r = m_data ? m_data->recipe(recipe) : nullptr;
		return r ? m_data->width(*r, text) : 0;
	}

	int panel_kit::cap_middle(std::string_view recipe, std::string_view text, int y, text_anchor::type anchor) const
	{
		const kit_data::text_recipe* r = m_data ? m_data->recipe(recipe) : nullptr;
		if (!r || !m_data->text)
			return y;
		return kit_data::origin_y(*r, m_data->ink(*r, text).second, y, anchor) + r->cap_mid;
	}

	hb::shared::text::text_run panel_kit::recipe_run(std::string_view recipe) const
	{
		const kit_data::text_recipe* r = m_data ? m_data->recipe(recipe) : nullptr;
		if (!r)
			return {};
		return r->run();
	}

	int panel_kit::drawn_width(std::string_view recipe, std::string_view text) const
	{
		const kit_data::text_recipe* r = m_data ? m_data->recipe(recipe) : nullptr;
		if (!r || !m_data->text || text.empty())
			return 0;
		const kit_data::fitted_text& f = m_data->fit(*r, text, {});
		return static_cast<int>(std::ceil(f.right - f.left));
	}

	hb::shared::text::ink_box panel_kit::drawn_ink(std::string_view recipe, std::string_view text, int x, int y, text_anchor::type anchor) const
	{
		const kit_data::text_recipe* r = m_data ? m_data->recipe(recipe) : nullptr;
		if (!r || !m_data->text || text.empty())
			return {};
		const kit_data::fitted_text& f = m_data->fit(*r, text, {});
		const kit_data::fitted_origin at = m_data->origin_of(f, x, m_data->cap_centre(*r, m_data->ink(*r, text).second, y, anchor), anchor);
		const hb::shared::text::ink_box box = m_data->text->measure_drawn_run(f.text, f.run);
		return {at.x + box.left, at.y + box.top, at.x + box.right, at.y + box.bottom};
	}

	// ------------------------------------------------------------------ kit_button

	kit_button::kit_button(button_layout::type layout, std::string text, kit_point position)
		: m_layout(layout)
		, m_text(std::move(text))
		, m_position(position)
	{
	}

	kit_button::kit_button(button_style style, std::string text, kit_point position)
		: m_style(std::move(style))
		, m_text(std::move(text))
		, m_position(position)
	{
	}

	const button_style& kit_button::style(const panel_kit& kit) const
	{
		return m_style ? *m_style : kit.style_of(m_layout);
	}

	kit_rect kit_button::rect(const panel_kit& kit) const
	{
		return button_rect(kit, style(kit), m_text, m_position);
	}

	void kit_button::draw(const panel_kit& kit, bool hover, float alpha) const
	{
		draw_at(kit, m_position, hover, alpha);
	}

	void kit_button::draw_at(const panel_kit& kit, kit_point position, bool hover, float alpha) const
	{
		kit_rect r = rect(kit);
		r.x = position.x;
		r.y = position.y;
		kit.button(style(kit), m_text, r, hover, alpha);
	}

	cc::render_handler kit_button::render_handler(const panel_kit& kit) const
	{
		return [&kit, self = *this](const cc::control& c)
		{
			const cc::rect sb = c.screen_bounds();
			self.draw_at(kit, {sb.x, sb.y}, c.is_highlighted(), c.opacity());
		};
	}

	cc::button* kit_button::add_to(cc::control& parent, int id, const panel_kit& kit) const
	{
		const kit_rect r = rect(kit);
		cc::button* control = parent.add<cc::button>(id, cc::rect{r.x, r.y, r.w, r.h});
		control->set_render_handler(render_handler(kit));
		return control;
	}

	bool dialog_transparent()
	{
		return config_manager::get().is_dialog_transparency_enabled();
	}

	float dialog_alpha()
	{
		return dialog_alpha(dialog_transparent());
	}

	// ------------------------------------------------------------------ kit_dialog

	kit_dialog::kit_dialog(const panel_kit& kit, dialog_size::type size, kit_point position, float alpha,
		const panel_style& style)
		: kit_dialog(kit, panel_kit::size_of(size), position, alpha, style)
	{
	}

	kit_dialog::kit_dialog(const panel_kit& kit, kit_point size, kit_point position, float alpha, const panel_style& style)
		: m_kit(kit)
		, m_size(size)
		, m_origin(position)
		, m_alpha(alpha)
	{
		m_kit.compose(position.x, position.y, size.x, size.y, style, alpha);
	}

	void kit_dialog::title(std::string_view text, int y, const Color& fill, std::string_view flourish, int gap,
		const flourish_style* style) const
	{
		const int cx = m_origin.x + m_size.x / 2;
		const int cy = m_origin.y + y;
		// The flourishes stand clear of the text, so they go first and join the kit art drawn before (one UI batch)
		side_flourishes("title_red", text, cx, cy, flourish, gap, style);
		m_kit.text("title_red", text, cx, cy, text_anchor::middle, fill);
	}

	void kit_dialog::side_flourishes(std::string_view recipe, std::string_view text, int cx, int cy,
		std::string_view flourish, int gap, const flourish_style* style) const
	{
		if (flourish.empty())
			return;
		const int reach = m_kit.drawn_width(recipe, text) / 2 + gap + m_kit.flourish_size(flourish).x / 2;
		const int fy = m_kit.cap_middle(recipe, text, cy, text_anchor::middle);
		m_kit.flourish(flourish, cx - reach, fy, false, 0.0f, m_alpha, style);
		m_kit.flourish(flourish, cx + reach, fy, true, 0.0f, m_alpha, style);
	}

	void kit_dialog::heading(std::string_view text, int y, std::string_view flourish, int gap,
		const flourish_style* style) const
	{
		const int cx = m_origin.x + m_size.x / 2;
		const int cy = m_origin.y + y;
		side_flourishes("heading", text, cx, cy, flourish, gap, style);
		m_kit.text("heading", text, cx, cy, text_anchor::middle, m_kit.recipe_fill("heading"));
	}

	void kit_dialog::field(std::string_view label, const kit_rect& box) const
	{
		const kit_rect b = offset(box);
		m_kit.inset(b, "stone_field", 0.0f, m_alpha, tile_origin());
		m_kit.text("field_label", label, b.x - m_kit.label_gap(), b.y + b.h / 2, text_anchor::rcap, {}, 1.0f, b.h);
	}

	void kit_dialog::inset(const kit_rect& r, std::string_view field, float darken) const
	{
		m_kit.inset(offset(r), field, darken, m_alpha, tile_origin());
	}

	void kit_dialog::raised(const kit_rect& r) const
	{
		m_kit.raised(offset(r), m_alpha);
	}

	void kit_dialog::rule(int x, int y, int w) const
	{
		m_kit.rule(m_origin.x + x, m_origin.y + y, w, m_alpha);
	}

	void kit_dialog::vrule(int x, int y, int h) const
	{
		m_kit.vrule(m_origin.x + x, m_origin.y + y, h, m_alpha);
	}

	void kit_dialog::slot_ring(int cx, int cy) const
	{
		m_kit.slot_ring(m_origin.x + cx, m_origin.y + cy, m_alpha);
	}

	void kit_dialog::scrollbar(const kit_rect& r, float pos) const
	{
		m_kit.scrollbar(offset(r), pos, m_alpha);
	}

	float kit_dialog::scrollbar_pos_at(const kit_rect& r, int screen_y) const
	{
		return m_kit.scrollbar_pos_at(offset(r), screen_y);
	}

	void kit_dialog::groove(const kit_rect& r) const
	{
		m_kit.groove(offset(r), m_alpha);
	}

	void kit_dialog::thumb(int cx, int cy) const
	{
		m_kit.thumb(m_origin.x + cx, m_origin.y + cy, m_alpha);
	}

	bool kit_dialog::piece(std::string_view name, kit_point position) const
	{
		return m_kit.piece(name, m_origin.x + position.x, m_origin.y + position.y, m_alpha);
	}

	int kit_dialog::title_cap_middle(std::string_view text, int y) const
	{
		return m_kit.cap_middle("title_red", text, m_origin.y + y, text_anchor::middle) - m_origin.y;
	}

	void kit_dialog::flourish(std::string_view name, int cx, int cy, bool mirror, float scale,
		const flourish_style* style) const
	{
		m_kit.flourish(name, m_origin.x + cx, m_origin.y + cy, mirror, scale, m_alpha, style);
	}

	kit_rect kit_dialog::text_area(const kit_rect& r, float darken) const
	{
		const kit_rect a = offset(r);
		m_kit.inset(a, {}, darken, m_alpha, tile_origin());
		return {a.x + 3, a.y + 3, a.w - 6, a.h - 6};
	}

	void kit_dialog::button(button_layout::type layout, std::string_view text, kit_point position, bool hover) const
	{
		// Drawn directly, not through a kit_button: nothing is copied per frame
		const button_style& s = m_kit.style_of(layout);
		m_kit.button(s, text, button_rect(m_kit, s, text, {m_origin.x + position.x, m_origin.y + position.y}), hover, m_alpha);
	}

	void kit_dialog::button(const kit_button& b, bool hover) const
	{
		const kit_rect r = b.rect(m_kit);
		b.draw_at(m_kit, {m_origin.x + r.x, m_origin.y + r.y}, hover, m_alpha);
	}
}

namespace hb::client::baked_text
{
	// The text buttons of the old Button sheet, by frame: their localization key and whether the frame is the hover state.
	// Size comes from button_frame::rect_of (regular_button, large_button).
	struct baked_button
	{
		std::string_view label_key;   // empty = not a text button (cards, plates, boxes)
		bool hover = false;
	};

	constexpr int baked_frame_count = 78;

	constexpr std::array<baked_button, baked_frame_count> baked_buttons = []
	{
		struct entry
		{
			int frame;
			baked_button button;
		};
		constexpr entry list[] = {
			{0, {"ui.button.ok", false}}, {1, {"ui.button.ok", true}}, {2, {"ui.button.no", false}}, {3, {"ui.button.no", true}},
			{4, {"ui.button.quest", false}}, {5, {"ui.button.quest", true}}, {6, {"ui.button.continue", false}}, {7, {"ui.button.continue", true}},
			{8, {"ui.button.log_out", false}}, {9, {"ui.button.log_out", true}}, {10, {"ui.button.level_set", false}}, {11, {"ui.button.level_set", true}},
			{12, {"ui.button.i_agree", false}}, {13, {"ui.button.i_agree", true}}, {14, {"ui.button.disagree", false}}, {15, {"ui.button.disagree", true}},
			{16, {"ui.button.cancel", false}}, {17, {"ui.button.cancel", true}}, {18, {"ui.button.yes", false}}, {19, {"ui.button.yes", true}},
			{20, {"ui.button.change", false}}, {21, {"ui.button.change", true}}, {22, {"ui.button.connect", false}}, {23, {"ui.button.connect", true}},
			{24, {"ui.button.create", false}}, {25, {"ui.button.create", true}}, {26, {"ui.button.clear", false}}, {27, {"ui.button.clear", true}},
			{28, {"ui.button.reset", false}}, {29, {"ui.button.reset", true}}, {30, {"ui.button.purchase", false}}, {31, {"ui.button.purchase", true}},
			{32, {"ui.button.accept", false}}, {33, {"ui.button.accept", true}}, {34, {"ui.button.reject", false}}, {35, {"ui.button.reject", true}},
			{36, {"ui.button.restart", false}}, {37, {"ui.button.restart", true}}, {38, {"ui.button.sell", false}}, {39, {"ui.button.sell", true}},
			{40, {"ui.button.decline", false}}, {41, {"ui.button.decline", true}}, {42, {"ui.button.repair", false}}, {43, {"ui.button.repair", true}},
			{44, {"ui.button.party", false}}, {45, {"ui.button.party", true}}, {46, {"ui.button.upgrade", false}}, {47, {"ui.button.upgrade", true}},
			{48, {"ui.button.alchemy", false}}, {49, {"ui.button.alchemy", true}},
			{51, {"ui.button.start", false}}, {52, {"ui.button.create_new_character", false}}, {53, {"ui.button.delete_character", false}},
			{54, {"ui.button.change_password", false}}, {55, {"ui.button.log_out", false}},
			{56, {"ui.button.start", true}}, {57, {"ui.button.create_new_character", true}}, {58, {"ui.button.delete_character", true}},
			{59, {"ui.button.change_password", true}}, {60, {"ui.button.log_out", true}},
			{63, {"ui.button.master", false}}, {64, {"ui.button.master", true}}, {65, {"ui.button.magician", false}}, {66, {"ui.button.magician", true}},
			{67, {"ui.button.warrior", false}}, {68, {"ui.button.warrior", true}},
			{70, {"ui.button.general", false}}, {71, {"ui.button.general", true}}, {72, {"ui.button.graphics", false}}, {73, {"ui.button.graphics", true}},
			{74, {"ui.button.audio", false}}, {75, {"ui.button.system", false}}, {76, {"ui.button.audio", true}}, {77, {"ui.button.system", true}},
		};
		std::array<baked_button, baked_frame_count> table{};
		for (const entry& e : list)
			table[e.frame] = e.button;
		return table;
	}();

	static const baked_button* baked_button_of(int frame)
	{
		if (frame < 0 || frame >= baked_frame_count || baked_buttons[frame].label_key.empty())
			return nullptr;
		return &baked_buttons[frame];
	}
}

namespace hb::client
{
	void draw_text_button(CGame* game, int sX, int sY, int frame, bool is_trans)
	{
		const hb::client::button_frame::rect r = hb::client::button_frame::rect_of(frame);
		draw_text_button_in(game, frame, {sX + r.pivotX, sY + r.pivotY, r.width, r.height}, is_trans);
	}

	void draw_text_button_in(CGame* game, int frame, const hb::client::kit_rect& r, bool is_trans)
	{
		const baked_text::baked_button* baked = baked_text::baked_button_of(frame);
		if (!baked)
			return;
		const hb::client::panel_kit& kit = game->get_panel_kit();
		const auto layout = hb::client::button_frame::rect_of(frame).width == hb::client::large_button.x ? hb::client::button_layout::wide
			: hb::client::button_layout::small;
		// Dialog transparency draws each kit layer at 0.25, so overlaps compound (accepted, HH-0062 review)
		kit.button(kit.style_of(layout), tr(baked->label_key), r, baked->hover, hb::client::dialog_alpha(is_trans));
	}

	void draw_new_dialog_box(CGame* game, char type, int sX, int sY, int frame, bool is_no_color_key, bool is_trans)
	{
		const std::size_t sprite_index = static_cast<unsigned char>(type);
		if (game->m_sprite[sprite_index] == 0) return;
		if (is_no_color_key == false)
		{
			if (is_trans == true)
				game->m_sprite[sprite_index]->draw(sX, sY, frame, hb::shared::sprite::DrawParams::alpha_blend(0.25f));
			else game->m_sprite[sprite_index]->draw(sX, sY, frame);
		}
		else game->m_sprite[sprite_index]->draw(sX, sY, frame, hb::shared::sprite::DrawParams::no_color_key());
	}
}
