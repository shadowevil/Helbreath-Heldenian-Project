#include "screen_compositor.h"

#include "asset_library.h"
#include "json.hpp"
#include "localization.h"
#include "log.h"
#include "renderer.h"
#include "text_renderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <utility>

namespace hb::client
{

constexpr int screen_w = 1920;
constexpr int screen_h = 1080;

// The trial's kit sizes (screens_trial.py), in pixels of each kit picture at its stored size; screens.json does not carry
// them (reported to the PM)
constexpr std::string_view wood_frame_entry = "user_interface/screens/kit/wood_frame.png";
constexpr std::string_view wood_grain_entry = "user_interface/screens/kit/wood_grain.png";
constexpr int wood_corner = 96;
constexpr int wood_grain_inset = 72;
constexpr std::string_view rope_entry = "user_interface/screens/kit/rope.png";
constexpr int rope_corner = 100;
constexpr std::string_view inset_bevel_entry = "user_interface/panel_kit/bevels/bevel_box_g3.png";
constexpr int inset_margin = 3;
constexpr int inset_scale = 2;
constexpr int title_min_px = 20;
constexpr int title_pad = 2;

namespace screen_compositing
{
	/// <summary>Premultiplied RGBA, 0..1, row by row.</summary>
	struct compose_layer
	{
		int w = 0, h = 0;
		std::vector<float> px;

		compose_layer() = default;
		compose_layer(int width, int height)
			: w(width), h(height), px(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, 0.0f)
		{
		}

		bool empty() const { return w <= 0 || h <= 0; }
		float* at(int x, int y) { return px.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4; }
		const float* at(int x, int y) const { return px.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4; }
	};

	/// <summary>For each output pixel of one axis, the source pixels and weights: an area average when shrinking, a linear
	/// blend when enlarging.</summary>
	struct axis_tap
	{
		int first = 0;
		std::vector<float> weights;
	};
}

using screen_compositing::axis_tap;
using screen_compositing::compose_layer;

/// <summary>Half to even, as the reference composer's Python round().</summary>
static int round_even(float value)
{
	return static_cast<int>(std::nearbyint(value));
}

/// <summary>A picture entry of the archives as a premultiplied layer; empty, warned, when it is missing.</summary>
static compose_layer picture_layer(std::string_view entry)
{
	const hb::shared::render::image_pixels pixels = asset_library::get().sheet_pixels(entry);
	if (pixels.width <= 0)
	{
		hb::logger::warn("front-end picture missing from the asset archives: {}", entry);
		return {};
	}
	compose_layer out(pixels.width, pixels.height);
	const std::uint8_t* from = pixels.rgba.data();
	float* to = out.px.data();
	const std::size_t count = static_cast<std::size_t>(pixels.width) * static_cast<std::size_t>(pixels.height);
	for (std::size_t i = 0; i < count; i++, from += 4, to += 4)
	{
		const float a = static_cast<float>(from[3]) / 255.0f;
		to[0] = static_cast<float>(from[0]) / 255.0f * a;
		to[1] = static_cast<float>(from[1]) / 255.0f * a;
		to[2] = static_cast<float>(from[2]) / 255.0f * a;
		to[3] = a;
	}
	return out;
}

/// <summary>The taps of every output pixel of an axis from `from` source pixels to `to` output pixels.</summary>
static std::vector<axis_tap> axis_taps(int from, int to)
{
	std::vector<axis_tap> taps(static_cast<std::size_t>(to));
	const double ratio = static_cast<double>(from) / static_cast<double>(to);
	for (int i = 0; i < to; i++)
	{
		axis_tap& tap = taps[static_cast<std::size_t>(i)];
		if (to <= from)
		{
			const double lo = i * ratio, hi = (i + 1) * ratio;
			tap.first = static_cast<int>(std::floor(lo));
			const int last = (std::min)(from - 1, static_cast<int>(std::ceil(hi)) - 1);
			for (int j = tap.first; j <= last; j++)
				tap.weights.push_back(static_cast<float>(((std::min)(hi, j + 1.0) - (std::max)(lo, static_cast<double>(j))) / ratio));
		}
		else
		{
			const double centre = (i + 0.5) * ratio - 0.5;
			const int j = static_cast<int>(std::floor(centre));
			const float t = static_cast<float>(centre - j);
			tap.first = std::clamp(j, 0, from - 1);
			if (j < 0 || j + 1 >= from)
				tap.weights = {1.0f};
			else
				tap.weights = {1.0f - t, t};
		}
	}
	return taps;
}

/// <summary>The layer at w x h (premultiplied, so a transparent edge keeps its colour).</summary>
static compose_layer resized(const compose_layer& src, int w, int h)
{
	if (src.empty() || w <= 0 || h <= 0)
		return {};
	if (src.w == w && src.h == h)
		return src;
	const std::vector<axis_tap> across = axis_taps(src.w, w);
	const std::vector<axis_tap> down = axis_taps(src.h, h);
	compose_layer wide(w, src.h);
	for (int y = 0; y < src.h; y++)
	{
		for (int x = 0; x < w; x++)
		{
			const axis_tap& tap = across[static_cast<std::size_t>(x)];
			float* to = wide.at(x, y);
			const float* from = src.at(tap.first, y);
			for (const float weight : tap.weights)
			{
				for (int c = 0; c < 4; c++)
					to[c] += from[c] * weight;
				from += 4;
			}
		}
	}
	compose_layer out(w, h);
	for (int y = 0; y < h; y++)
	{
		const axis_tap& tap = down[static_cast<std::size_t>(y)];
		float* const row = out.at(0, y);
		for (std::size_t k = 0; k < tap.weights.size(); k++)
		{
			const float weight = tap.weights[k];
			const float* from = wide.at(0, tap.first + static_cast<int>(k));
			for (int i = 0; i < w * 4; i++)
				row[i] += from[i] * weight;
		}
	}
	return out;
}

/// <summary>The w x h part of src at (x, y); the caller keeps it inside src.</summary>
static compose_layer cropped(const compose_layer& src, int x, int y, int w, int h)
{
	compose_layer out((std::max)(0, w), (std::max)(0, h));
	for (int row = 0; row < out.h; row++)
		std::copy_n(src.at(x, y + row), static_cast<std::size_t>(out.w) * 4, out.at(0, row));
	return out;
}

/// <summary>src flipped left to right (horizontal) or top to bottom.</summary>
static compose_layer mirrored(const compose_layer& src, bool horizontal)
{
	compose_layer out(src.w, src.h);
	for (int y = 0; y < src.h; y++)
	{
		for (int x = 0; x < src.w; x++)
		{
			const float* from = horizontal ? src.at(src.w - 1 - x, y) : src.at(x, src.h - 1 - y);
			std::copy_n(from, 4, out.at(x, y));
		}
	}
	return out;
}

/// <summary>Copies src over dst at (x, y), replacing what is there (PIL paste), clipped to dst.</summary>
static void paste(compose_layer& dst, const compose_layer& src, int x, int y)
{
	const int x0 = (std::max)(0, x), x1 = (std::min)(dst.w, x + src.w);
	for (int row = (std::max)(0, y); row < (std::min)(dst.h, y + src.h); row++)
	{
		if (x0 < x1)
			std::copy_n(src.at(x0 - x, row - y), static_cast<std::size_t>(x1 - x0) * 4, dst.at(x0, row));
	}
}

/// <summary>src drawn over dst at (x, y) (premultiplied "over"), clipped to dst.</summary>
static void over(compose_layer& dst, const compose_layer& src, int x, int y)
{
	for (int row = (std::max)(0, y); row < (std::min)(dst.h, y + src.h); row++)
	{
		for (int col = (std::max)(0, x); col < (std::min)(dst.w, x + src.w); col++)
		{
			const float* s = src.at(col - x, row - y);
			if (s[3] <= 0.0f)
				continue;
			float* d = dst.at(col, row);
			const float keep = 1.0f - s[3];
			for (int c = 0; c < 4; c++)
				d[c] = s[c] + d[c] * keep;
		}
	}
}

/// <summary>Darkens dst by src (rgb * (1 - a * (1 - colour))); dst's alpha is kept.</summary>
static void multiply(compose_layer& dst, const compose_layer& src, int x, int y)
{
	for (int row = (std::max)(0, y); row < (std::min)(dst.h, y + src.h); row++)
	{
		for (int col = (std::max)(0, x); col < (std::min)(dst.w, x + src.w); col++)
		{
			const float* s = src.at(col - x, row - y);
			float* d = dst.at(col, row);
			for (int c = 0; c < 3; c++)
				d[c] *= 1.0f - s[3] + s[c];
		}
	}
}

/// <summary>n px of an edge from whole pieces along the axis: an odd number, every second mirrored, or (mirror false) any
/// number unmirrored.</summary>
static compose_layer edge_run(const compose_layer& piece, int n, bool horizontal, bool mirror)
{
	const int length = horizontal ? piece.w : piece.h;
	if (n <= 0 || length <= 0)
		return {};
	const float pieces = static_cast<float>(n) / static_cast<float>(length);
	int k = (std::max)(1, round_even(pieces));
	if (mirror && k % 2 == 0)
		k = pieces > static_cast<float>(k) ? k + 1 : k - 1;
	compose_layer out(horizontal ? n : piece.w, horizontal ? piece.h : n);
	for (int i = 0; i < k; i++)
	{
		const int from = round_even(static_cast<float>(n) * static_cast<float>(i) / static_cast<float>(k));
		const int to = round_even(static_cast<float>(n) * static_cast<float>(i + 1) / static_cast<float>(k));
		compose_layer part = horizontal ? resized(piece, to - from, piece.h) : resized(piece, piece.w, to - from);
		if (mirror && i % 2)
			part = mirrored(part, horizontal);
		paste(out, part, horizontal ? from : 0, horizontal ? 0 : from);
	}
	return out;
}

/// <summary>A frame of w x h from the source's edges and whole corners (m px), its middle empty.</summary>
static compose_layer frame_of(const compose_layer& s, int w, int h, int m, bool mirror, bool open_below)
{
	compose_layer out(w, h);
	if (s.empty() || m <= 0 || w < 2 * m || h < 2 * m || s.w < 2 * m || s.h < 2 * m)
		return out;
	paste(out, edge_run(cropped(s, m, 0, s.w - 2 * m, m), w - 2 * m, true, mirror), m, 0);
	if (!open_below)
		paste(out, edge_run(cropped(s, m, s.h - m, s.w - 2 * m, m), w - 2 * m, true, mirror), m, h - m);
	paste(out, edge_run(cropped(s, 0, m, m, s.h - 2 * m), h - 2 * m, false, mirror), 0, m);
	paste(out, edge_run(cropped(s, s.w - m, m, m, s.h - 2 * m), h - 2 * m, false, mirror), w - m, m);
	for (const auto [x, sx] : {std::pair{0, 0}, std::pair{w - m, s.w - m}})
	{
		for (const auto [y, sy] : {std::pair{0, 0}, std::pair{h - m, s.h - m}})
			paste(out, cropped(s, sx, sy, m, m), x, y);
	}
	return out;
}

/// <summary>A kit picture resized to its stored size times scale; empty when the picture is missing.</summary>
static compose_layer kit_piece(std::string_view entry, float scale)
{
	const compose_layer stored = picture_layer(entry);
	if (stored.empty())
		return {};
	return resized(stored, round_even(static_cast<float>(stored.w) * scale), round_even(static_cast<float>(stored.h) * scale));
}

/// <summary>A "wood" layer of w x h: the grain tiled inside the inset, then the wood frame at scale over it.</summary>
static compose_layer wood_layer(int w, int h, float scale)
{
	compose_layer out(w, h);
	const int m = round_even(static_cast<float>(wood_grain_inset) * scale);
	const compose_layer grain = picture_layer(wood_grain_entry);
	if (!grain.empty())
	{
		// The grain tiles at its own size
		compose_layer tiles((std::max)(0, w - 2 * m), (std::max)(0, h - 2 * m));
		for (int y = 0; y < tiles.h; y += grain.h)
		{
			for (int x = 0; x < tiles.w; x += grain.w)
				paste(tiles, grain, x, y);
		}
		paste(out, tiles, m, m);
	}
	over(out, frame_of(kit_piece(wood_frame_entry, scale), w, h, round_even(static_cast<float>(wood_corner) * scale), true, false), 0, 0);
	return out;
}

/// <summary>A "rope" layer of w x h: the rope frame at scale, its bottom edge left out when open_below.</summary>
static compose_layer rope_layer(int w, int h, float scale, bool open_below)
{
	return frame_of(kit_piece(rope_entry, scale), w, h, round_even(static_cast<float>(rope_corner) * scale), false, open_below);
}

/// <summary>An "inset" layer of w x h: black at 1 - darken inside a 1 px rim, then the bevel as a nearest nine-slice.</summary>
static compose_layer inset_layer(int w, int h, float darken)
{
	compose_layer out(w, h);
	const float shade = static_cast<float>(round_even(255.0f * (1.0f - darken))) / 255.0f;
	for (int y = 1; y < h - 1; y++)
	{
		for (int x = 1; x < w - 1; x++)
			out.at(x, y)[3] = shade;
	}
	const compose_layer bevel = picture_layer(inset_bevel_entry);
	if (bevel.empty())
		return out;
	// Nine-slice, nearest at 2x: the corners m px of the bevel drawn at m * 2
	const int m = inset_margin, ms = inset_margin * inset_scale;
	const int xs[4] = {0, m, bevel.w - m, bevel.w};
	const int ys[4] = {0, m, bevel.h - m, bevel.h};
	const int dx[4] = {0, ms, w - ms, w};
	const int dy[4] = {0, ms, h - ms, h};
	compose_layer slices(w, h);
	for (int i = 0; i < 3; i++)
	{
		for (int j = 0; j < 3; j++)
		{
			const int sw = xs[i + 1] - xs[i], sh = ys[j + 1] - ys[j];
			const int tw = dx[i + 1] - dx[i], th = dy[j + 1] - dy[j];
			if (sw <= 0 || sh <= 0 || tw <= 0 || th <= 0)
				continue;
			for (int y = 0; y < th; y++)
			{
				for (int x = 0; x < tw; x++)
					std::copy_n(bevel.at(xs[i] + x * sw / tw, ys[j] + y * sh / th), 4, slices.at(dx[i] + x, dy[j] + y));
			}
		}
	}
	over(out, slices, 0, 0);
	return out;
}

/// <summary>The layer as straight-alpha RGBA8 pixels, ready for create_texture_from_rgba.</summary>
static hb::shared::render::image_pixels to_pixels(const compose_layer& layer)
{
	hb::shared::render::image_pixels out;
	out.width = layer.w;
	out.height = layer.h;
	out.rgba.resize(layer.px.size());
	const float* from = layer.px.data();
	std::uint8_t* to = out.rgba.data();
	const std::size_t count = static_cast<std::size_t>(layer.w) * static_cast<std::size_t>(layer.h);
	for (std::size_t i = 0; i < count; i++, from += 4, to += 4)
	{
		const float a = std::clamp(from[3], 0.0f, 1.0f);
		const float un = a > 0.0f ? 1.0f / a : 0.0f;
		for (int c = 0; c < 3; c++)
			to[c] = static_cast<std::uint8_t>(std::lround(std::clamp(from[c] * un, 0.0f, 1.0f) * 255.0f));
		to[3] = static_cast<std::uint8_t>(std::lround(a * 255.0f));
	}
	return out;
}

/// <summary>An [r, g, b] array of screens.json as an opaque colour.</summary>
static hb::shared::render::Color color_of(const nlohmann::json& rgb)
{
	return {rgb.at(0).get<std::uint8_t>(), rgb.at(1).get<std::uint8_t>(), rgb.at(2).get<std::uint8_t>()};
}

void composed_screen::release()
{
	m_picture.reset();
	m_titles.clear();
}

bool composed_screen::load(hb::shared::render::IRenderer& renderer, std::string_view screen)
{
	release();
	const auto started = std::chrono::steady_clock::now();
	nlohmann::json doc;
	try
	{
		doc = nlohmann::json::parse(asset_library::get().read_text("general/config/screens.json")).at("screens").at(std::string(screen));
	}
	catch (const std::exception& e)
	{
		hb::logger::error("Front-end screen {} not in general/config/screens.json ({})", screen, e.what());
		return false;
	}

	compose_layer canvas = picture_layer(doc.value("background", std::string()));
	if (canvas.w != screen_w || canvas.h != screen_h)
	{
		hb::logger::error("Front-end screen {}: its background is not a {}x{} picture", screen, screen_w, screen_h);
		return false;
	}

	hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer();
	try
	{
		for (const nlohmann::json& layer : doc.at("layers"))
		{
			const std::string draw = layer.at("draw").get<std::string>();
			if (draw == "text")
			{
				if (!text)
					continue;
				const std::string font = "general/fonts/" + layer.at("font").get<std::string>() + ".ttf";
				hb::shared::text::text_run run{text->load_face(font.c_str()), title_min_px};
				if (run.face <= 0)
				{
					hb::logger::warn("Front-end screen {}: title font {} not loaded", screen, font);
					continue;
				}
				// The smallest size whose ink is as wide as the layer's width; the words are the localization key's text
				const std::string& words = tr(layer.at("key").get<std::string>());
				const float target = layer.at("width").get<float>();
				while (run.pixel_size < screen_h)
				{
					const hb::shared::text::ink_box ink = text->measure_run(words, run);
					if (ink.right - ink.left >= target)
						break;
					run.pixel_size++;
				}
				title t;
				t.fill.reset(text->bake_run(words, run, color_of(layer.at("color")), title_pad));
				t.highlight.reset(text->bake_run(words, run, color_of(layer.at("highlight")), title_pad));
				if (!t.fill)
					continue;
				// Centred on its ink, the highlight one picture px right and down
				t.x = layer.at("center").at(0).get<float>() - static_cast<float>(t.fill->get_width()) / 2.0f;
				t.y = layer.at("center").at(1).get<float>() - static_cast<float>(t.fill->get_height()) / 2.0f;
				m_titles.push_back(std::move(t));
				continue;
			}

			const nlohmann::json& rect = layer.at("rect");
			const int x = rect.at(0).get<int>(), y = rect.at(1).get<int>(), w = rect.at(2).get<int>(), h = rect.at(3).get<int>();
			compose_layer drawn;
			if (draw == "picture")
				drawn = resized(picture_layer(layer.at("file").get<std::string>()), w, h);
			else if (draw == "wood")
				drawn = wood_layer(w, h, layer.at("scale").get<float>());
			else if (draw == "rope")
				drawn = rope_layer(w, h, layer.at("scale").get<float>(), layer.value("open_below", false));
			else if (draw == "inset")
				drawn = inset_layer(w, h, layer.at("darken").get<float>());
			else
				hb::logger::warn("Front-end screen {}: unknown layer \"{}\" left out", screen, draw);

			if (drawn.empty())
				continue;
			if (layer.value("blend", std::string()) == "multiply")
				multiply(canvas, drawn, x, y);
			else
				over(canvas, drawn, x, y);
		}
	}
	catch (const std::exception& e)
	{
		hb::logger::error("Front-end screen {}: invalid layer in general/config/screens.json ({})", screen, e.what());
		release();
		return false;
	}

	m_picture.reset(renderer.create_texture_from_rgba(to_pixels(canvas)));
	if (!m_picture)
	{
		hb::logger::error("Front-end screen {}: the composed picture could not be made a texture", screen);
		release();
		return false;
	}
	hb::logger::debug("Front-end screen {} composed in {} ms", screen,
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
	return true;
}

void composed_screen::draw_titles(hb::shared::render::IRenderer& renderer, const hb::shared::render::art_fit& fit) const
{
	for (const title& t : m_titles)
	{
		const float w = static_cast<float>(t.fill->get_width());
		const float h = static_cast<float>(t.fill->get_height());
		if (t.highlight)
			renderer.draw_texture_region(t.highlight.get(), 0.0f, 0.0f, w, h, fit.x(t.x + 1.0f), fit.y(t.y + 1.0f), w * fit.scale, h * fit.scale);
		renderer.draw_texture_region(t.fill.get(), 0.0f, 0.0f, w, h, fit.x(t.x), fit.y(t.y), w * fit.scale, h * fit.scale);
	}
}

}
