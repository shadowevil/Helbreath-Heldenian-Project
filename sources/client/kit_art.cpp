// kit_art.cpp: A kit's art sheet drawn nearest on whole window pixels (the panel kit and the HUD kit, d-105)

#include "kit_art.h"
#include "log.h"
#include "renderer.h"
#include "texture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace hb::client
{
	namespace render = hb::shared::render;

	// A drag-resize changes the scale every frame: the last bakes are drawn stretched until it has held this long
	constexpr std::chrono::milliseconds scale_hold{150};
	constexpr std::chrono::seconds retry_after{1};
	constexpr float scale_tolerance = 0.001f;

	// Past the limit a new page first frees the page drawn least lately, when none of its bakes was drawn within
	// evict_after; pages on screen always stay, so a large window may exceed it
	constexpr std::size_t max_bake_bytes = 96u * 1024u * 1024u;
	constexpr std::chrono::seconds evict_after{2};

	// Bakes share pages this size (HH-0618); each keeps a one-pixel border, its edge pixels repeated, so a stretched
	// draw (a fill, the last bakes during a resize) never samples a neighbour
	constexpr int page_size = 2048;
	constexpr int page_border = 1;

	/// <summary>True when a draw hides what is under it, so widening it to a pixel doubles nothing.</summary>
	static bool is_opaque(const art_look& look)
	{
		return look.alpha >= 1.0f && look.tint.color.a == 255 && look.tint.blend == render::BlendMode::Alpha;
	}

	/// <summary>The whole pixel an edge falls on.</summary>
	/// <remarks>A shade over half, so float noise never splits ties: every edge on a half pixel goes the same way.</remarks>
	static int pixel_of(float pixels)
	{
		return static_cast<int>(std::floor(pixels + 0.5f + 1.0f / 64.0f));
	}

	/// <summary>A length in whole pixels, half to even (the render the user chose from, d-105).</summary>
	static int rounded_size(float units, float scale)
	{
		return (std::max)(1, static_cast<int>(std::nearbyint(units * scale)));
	}

	namespace kit_art_axis
	{
		/// <summary>For a pixel of a drawn axis: the art pixel it takes, and how far it blends into the next one.</summary>
		struct sample
		{
			int at = 0, next = 0;
			float weight = 0.0f;
		};
	}

	/// <remarks>Integer indices over the art's own pixels, so no driver's filtering or rounding takes part. strength (0..1) is
	/// the part of a drawn pixel, from its upper-left corner, that is averaged; only an enlarged axis blends.</remarks>
	static std::vector<kit_art_axis::sample> sample_axis(int art, int drawn, float strength, bool mirror)
	{
		std::vector<kit_art_axis::sample> samples(static_cast<std::size_t>(drawn));
		for (int i = 0; i < drawn; i++)
		{
			kit_art_axis::sample& s = samples[static_cast<std::size_t>(i)];
			const int from = i * art;
			s.at = from / drawn;
			s.next = (std::min)(s.at + 1, art - 1);
			const float band = strength * static_cast<float>(art);
			if (drawn > art && band > 0.0f)
				s.weight = std::clamp((band - static_cast<float>((s.at + 1) * drawn - from)) / band, 0.0f, 1.0f);
			if (mirror)
			{
				s.at = art - 1 - s.at;
				s.next = art - 1 - s.next;
			}
		}
		return samples;
	}

	kit_art::kit_art() = default;
	kit_art::~kit_art() = default;

	void kit_art::load(render::IRenderer& renderer, render::image_pixels pixels)
	{
		if (pixels.width <= 0 || pixels.height <= 0
			|| pixels.rgba.size() != static_cast<std::size_t>(pixels.width) * static_cast<std::size_t>(pixels.height) * 4)
			throw std::runtime_error("kit sheet has no pixels");
		m_renderer = &renderer;
		m_pixels = std::move(pixels);
	}

	void kit_art::check(const source& src, const std::string& name) const
	{
		if (src.width <= 0 || src.height <= 0)
			throw std::runtime_error("frame " + name + " has an empty size");
		if (src.x < 0 || src.y < 0 || src.Right() > m_pixels.width || src.Bottom() > m_pixels.height)
			throw std::runtime_error("frame " + name + " lies outside the sheet");
	}

	bool kit_art::is_flat(const source& src) const
	{
		const std::uint8_t* const first = &m_pixels.rgba[static_cast<std::size_t>(src.y * m_pixels.width + src.x) * 4];
		for (int y = src.y; y < src.Bottom(); y++)
		{
			const std::uint8_t* row = &m_pixels.rgba[static_cast<std::size_t>(y * m_pixels.width + src.x) * 4];
			for (int x = 0; x < src.width; x++)
			{
				if (!std::equal(first, first + 4, row + x * 4))
					return false;
			}
		}
		return true;
	}

	void kit_art::flush()
	{
		m_bakes.clear();
		m_pages.clear();
		m_bytes = 0;
	}

	bool kit_art::evict_page()
	{
		// Entries with no pixels (fully transparent art, a failed bake) hold no page: they go once idle
		std::erase_if(m_bakes, [this](const auto& entry) { return !entry.second.on && m_now - entry.second.used >= evict_after; });

		const auto oldest = std::min_element(m_pages.begin(), m_pages.end(),
			[](const std::unique_ptr<page>& a, const std::unique_ptr<page>& b) { return a->used < b->used; });
		if (oldest == m_pages.end() || m_now - (*oldest)->used < evict_after)
			return false;
		const page* const gone = oldest->get();
		std::erase_if(m_bakes, [gone](const auto& entry) { return entry.second.on == gone; });
		m_bytes -= gone->bytes;
		m_pages.erase(oldest);
		return true;
	}

	kit_art::page* kit_art::place(int w, int h, int& x, int& y)
	{
		if (!m_pages.empty())
		{
			// The open shelf, else a new shelf under it
			page& open = *m_pages.back();
			const bool on_shelf = open.cursor_x + w <= open.width;
			x = on_shelf ? open.cursor_x : 0;
			y = on_shelf ? open.shelf_y : open.shelf_y + open.shelf_h;
			if (x + w <= open.width && y + h <= open.height)
				return &open;
		}

		// A block larger than a page gets a page of exactly its size, kept out of the open position
		const bool own = w > page_size || h > page_size;
		const std::size_t page_bytes = static_cast<std::size_t>(own ? w : page_size) * static_cast<std::size_t>(own ? h : page_size) * 4;
		while (m_bytes + page_bytes > max_bake_bytes && evict_page())
		{
		}
		auto made = std::make_unique<page>();
		made->width = own ? w : page_size;
		made->height = own ? h : page_size;
		render::image_pixels blank;
		blank.width = made->width;
		blank.height = made->height;
		blank.rgba.assign(page_bytes, 0);
		made->texture.reset(m_renderer->create_texture_from_pixels(blank));
		if (!made->texture)
			return nullptr;
		made->bytes = page_bytes;
		made->used = m_now;
		m_bytes += made->bytes;
		x = 0;
		y = 0;
		page* const placed = made.get();
		m_pages.insert(own ? m_pages.begin() : m_pages.end(), std::move(made));
		return placed;
	}

	void kit_art::claim(page& on, int x, int y, int w, int h)
	{
		if (y != on.shelf_y)
		{
			on.shelf_y = y;
			on.shelf_h = 0;
		}
		on.cursor_x = x + w;
		on.shelf_h = (std::max)(on.shelf_h, h);
	}

	void kit_art::bake_ahead(const source& src, int tile_w, int tile_h)
	{
		m_ahead.push_back({src, tile_w, tile_h});
		m_ahead_done = false;
	}

	/// <summary>Settles the pixel grid and the anti-aliasing this draw uses; drops the bakes when they no longer fit it.</summary>
	void kit_art::begin()
	{
		m_now = std::chrono::steady_clock::now();
		const int aa = m_renderer->get_anti_aliasing().ui;
		if (aa != m_aa)
		{
			m_aa = aa;
			m_ahead_done = false;
			flush();
		}

		const render::pixel_grid now = m_renderer->ui_pixel_grid();
		if (m_grid.scale > 0.0f && std::fabs(now.scale - m_grid.scale) > scale_tolerance)
		{
			if (std::fabs(now.scale - m_pending_scale) > scale_tolerance)
			{
				m_pending_scale = now.scale;
				m_pending_since = m_now;
			}
			if (m_now - m_pending_since < scale_hold)
				return;
			m_ahead_done = false;
			flush();
		}
		m_pending_scale = 0.0f;
		m_grid = now;
		if (!m_ahead_done)
		{
			m_ahead_done = true;
			for (const tile_size& t : m_ahead)
				bake(t.art, rounded_size(static_cast<float>(t.w), now.scale), rounded_size(static_cast<float>(t.h), now.scale), false);
		}
	}

	kit_art::span kit_art::pixels_x(float x, float w) const
	{
		const render::pixel_grid grid = m_renderer->ui_pixel_grid();
		return {pixel_of((x - grid.x) / grid.unit_x), pixel_of((x + w - grid.x) / grid.unit_x)};
	}

	kit_art::span kit_art::pixels_y(float y, float h) const
	{
		const render::pixel_grid grid = m_renderer->ui_pixel_grid();
		return {pixel_of((y - grid.y) / grid.unit_y), pixel_of((y + h - grid.y) / grid.unit_y)};
	}

	kit_art::span kit_art::span_x(float x, float w, bool widen) const
	{
		span s{pixel_of((x - m_grid.x) / m_grid.unit_x), pixel_of((x + w - m_grid.x) / m_grid.unit_x)};
		if (widen)
			s.to = (std::max)(s.to, s.from + 1);
		return s;
	}

	kit_art::span kit_art::span_y(float y, float h, bool widen) const
	{
		span s{pixel_of((y - m_grid.y) / m_grid.unit_y), pixel_of((y + h - m_grid.y) / m_grid.unit_y)};
		if (widen)
			s.to = (std::max)(s.to, s.from + 1);
		return s;
	}

	/// <summary>The source at a drawn size, baked on first use; null when the bake failed (that one is tried again at most
	/// once a second).</summary>
	/// <tags>nearest, bake, ui anti-aliasing</tags>
	const kit_art::baked* kit_art::bake(const source& src, int w, int h, bool mirror)
	{
		const std::array<int, 7> key{src.x, src.y, src.width, src.height, w, h, mirror ? 1 : 0};
		const auto found = m_bakes.find(key);
		if (found != m_bakes.end())
		{
			found->second.used = m_now;
			if (!found->second.failed)
			{
				if (found->second.on)
					found->second.on->used = m_now;
				return &found->second;
			}
			if (m_now < found->second.retry_at)
				return nullptr;
		}

		baked& made = m_bakes[key];
		made.used = m_now;
		bool visible = false;
		for (int y = src.y; y < src.Bottom() && !visible; y++)
		{
			for (int x = src.x; x < src.Right() && !visible; x++)
				visible = m_pixels.rgba[static_cast<std::size_t>(y * m_pixels.width + x) * 4 + 3] != 0;
		}
		if (!visible)
			return &made;

		render::image_pixels out;
		out.width = w;
		out.height = h;
		render_bake(src, mirror, out);

		// The bake inside its border, the edge pixels repeated outward
		render::image_pixels framed;
		framed.width = w + 2 * page_border;
		framed.height = h + 2 * page_border;
		framed.rgba.resize(static_cast<std::size_t>(framed.width) * static_cast<std::size_t>(framed.height) * 4);
		const std::size_t row_bytes = static_cast<std::size_t>(w) * 4;
		const std::size_t framed_row_bytes = static_cast<std::size_t>(framed.width) * 4;
		for (int y = 0; y < framed.height; y++)
		{
			// Raw pointers, as in render_bake: a Debug build's checked access per pixel would stall the draw
			const std::uint8_t* const from = out.rgba.data() + row_bytes * static_cast<std::size_t>(std::clamp(y - page_border, 0, h - 1));
			std::uint8_t* const to = framed.rgba.data() + framed_row_bytes * static_cast<std::size_t>(y);
			for (int b = 0; b < page_border; b++)
			{
				std::copy_n(from, 4, to + b * 4);
				std::copy_n(from + row_bytes - 4, 4, to + framed_row_bytes - (b + 1) * 4);
			}
			std::copy_n(from, row_bytes, to + page_border * 4);
		}

		int at_x = 0, at_y = 0;
		page* const on = place(framed.width, framed.height, at_x, at_y);
		const bool written = on && m_renderer->update_texture(on->texture.get(), at_x, at_y, framed);
		if (written)
			claim(*on, at_x, at_y, framed.width, framed.height);   // a failed write keeps the room free
		made.on = written ? on : nullptr;
		made.x = at_x + page_border;
		made.y = at_y + page_border;
		if (!made.on)
		{
			made.retry_at = m_now + retry_after;
			if (!made.failed && m_failed_scale != m_grid.scale)
			{
				m_failed_scale = m_grid.scale;
				hb::logger::error("kit_art: cannot bake {}x{} at UI scale {}", w, h, m_grid.scale);
			}
			made.failed = true;
			return nullptr;
		}
		if (made.failed)
			m_failed_scale = 0.0f;
		made.failed = false;
		made.on->used = m_now;
		return &made;
	}

	/// <summary>Fills out, sized w x h, from the source.</summary>
	void kit_art::render_bake(const source& src, bool mirror, render::image_pixels& out) const
	{
		const int w = out.width;
		const int h = out.height;
		const float strength = static_cast<float>(m_aa) / static_cast<float>(render::aa_strength_full);
		const std::vector<kit_art_axis::sample> across = sample_axis(src.width, w, strength, mirror);
		const std::vector<kit_art_axis::sample> down = sample_axis(src.height, h, strength, false);
		const std::size_t stride = static_cast<std::size_t>(w) * 4;
		out.rgba.resize(stride * static_cast<std::size_t>(h));

		// Raw pointers in the loops keep a Debug build's checked vector access out of a bake that runs while drawing
		const kit_art_axis::sample* const columns = across.data();
		for (int y = 0; y < h; y++)
		{
			const kit_art_axis::sample& row = down[static_cast<std::size_t>(y)];
			std::uint8_t* const to = out.rgba.data() + stride * static_cast<std::size_t>(y);
			if (y > 0 && row.weight == 0.0f && down[static_cast<std::size_t>(y - 1)].weight == 0.0f
				&& row.at == down[static_cast<std::size_t>(y - 1)].at)
			{
				std::copy_n(to - stride, stride, to);
				continue;
			}
			const std::uint8_t* const above = m_pixels.rgba.data()
				+ static_cast<std::size_t>((src.y + row.at) * m_pixels.width + src.x) * 4;
			const std::uint8_t* const below = m_pixels.rgba.data()
				+ static_cast<std::size_t>((src.y + row.next) * m_pixels.width + src.x) * 4;
			for (int x = 0; x < w; x++)
			{
				const kit_art_axis::sample& col = columns[x];
				std::uint8_t* const pixel = to + x * 4;
				if (row.weight == 0.0f && col.weight == 0.0f)
				{
					std::copy_n(above + col.at * 4, 4, pixel);
					continue;
				}
				// Premultiplied, so a transparent neighbour never tints an edge
				const std::uint8_t* const taps[4] = {above + col.at * 4, above + col.next * 4, below + col.at * 4, below + col.next * 4};
				const float weights[4] = {(1.0f - col.weight) * (1.0f - row.weight), col.weight * (1.0f - row.weight),
					(1.0f - col.weight) * row.weight, col.weight * row.weight};
				float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
				for (int i = 0; i < 4; i++)
				{
					const float share = weights[i] * static_cast<float>(taps[i][3]);
					r += share * static_cast<float>(taps[i][0]);
					g += share * static_cast<float>(taps[i][1]);
					b += share * static_cast<float>(taps[i][2]);
					a += share;
				}
				if (a <= 0.0f)
					continue;
				pixel[0] = static_cast<std::uint8_t>(r / a + 0.5f);
				pixel[1] = static_cast<std::uint8_t>(g / a + 0.5f);
				pixel[2] = static_cast<std::uint8_t>(b / a + 0.5f);
				pixel[3] = static_cast<std::uint8_t>(a + 0.5f);
			}
		}
	}

	/// <summary>Draws the source as w x h pixels at pixel (x, y), cut to the spans.</summary>
	void kit_art::put(const source& src, int x, int y, int w, int h, const span& clip_x, const span& clip_y, const art_look& look, bool mirror)
	{
		if (src.width <= 0 || src.height <= 0)
			return;
		const int x0 = (std::max)(x, clip_x.from), x1 = (std::min)(x + w, clip_x.to);
		const int y0 = (std::max)(y, clip_y.from), y1 = (std::min)(y + h, clip_y.to);
		if (x0 >= x1 || y0 >= y1)
			return;
		const baked* made = bake(src, w, h, mirror);
		if (!made || !made->on)
			return;
		const float pw = static_cast<float>(x1 - x0), ph = static_cast<float>(y1 - y0);
		draw_baked(*made, static_cast<float>(x0 - x), static_cast<float>(y0 - y), pw, ph, static_cast<float>(x0),
			static_cast<float>(y0), pw, ph, look);
	}

	void kit_art::draw_baked(const baked& made, float src_x, float src_y, float src_w, float src_h,
		float dst_x, float dst_y, float dst_w, float dst_h, const art_look& look) const
	{
		m_renderer->draw_texture_region(made.on->texture.get(), static_cast<float>(made.x) + src_x,
			static_cast<float>(made.y) + src_y, src_w, src_h, m_grid.x + dst_x * m_grid.unit_x, m_grid.y + dst_y * m_grid.unit_y,
			dst_w * m_grid.unit_x, dst_h * m_grid.unit_y, look.alpha, look.tint);
	}

	void kit_art::draw(const source& src, const art_rect& dst, const art_look& look, bool mirror)
	{
		if (dst.w <= 0.0f || dst.h <= 0.0f)
			return;
		begin();
		const bool widen = is_opaque(look);
		const span sx = span_x(dst.x, dst.w, widen), sy = span_y(dst.y, dst.h, widen);
		put(src, sx.from, sy.from, sx.size(), sy.size(), sx, sy, look, mirror);
	}

	void kit_art::draw_clipped(const source& src, const art_rect& dst, const art_rect& clip, const art_look& look)
	{
		if (dst.w <= 0.0f || dst.h <= 0.0f || clip.w <= 0.0f || clip.h <= 0.0f)
			return;
		begin();
		const span sx = span_x(dst.x, dst.w), sy = span_y(dst.y, dst.h);
		put(src, sx.from, sy.from, sx.size(), sy.size(), span_x(clip.x, clip.w), span_y(clip.y, clip.h), look);
	}

	void kit_art::draw_sized(const source& src, const art_rect& dst, const art_look& look)
	{
		if (dst.w <= 0.0f || dst.h <= 0.0f)
			return;
		begin();
		const int w = rounded_size(dst.w, m_grid.scale), h = rounded_size(dst.h, m_grid.scale);
		const int x = span_x(dst.x, dst.w).from, y = span_y(dst.y, dst.h).from;
		put(src, x, y, w, h, {x, x + w}, {y, y + h}, look);
	}

	void kit_art::tile(const source& src, int tile_w, int tile_h, const art_rect& dst, float origin_x, float origin_y, const art_look& look)
	{
		if (dst.w <= 0.0f || dst.h <= 0.0f || tile_w <= 0 || tile_h <= 0)
			return;
		begin();
		const bool widen = is_opaque(look);
		const span sx = span_x(dst.x, dst.w, widen), sy = span_y(dst.y, dst.h, widen);
		if (sx.size() <= 0 || sy.size() <= 0)
			return;
		// An axis the tile fills exactly (a bar's thickness) takes the rect's own edges; a repeating one a fixed pitch
		const auto pitch = [this](float start, float length, float origin, int tile, const span& s)
		{
			const bool fills = start == origin && length == static_cast<float>(tile);
			return fills ? s.size() : rounded_size(static_cast<float>(tile), m_grid.scale);
		};
		const int w = pitch(dst.x, dst.w, origin_x, tile_w, sx);
		const int h = pitch(dst.y, dst.h, origin_y, tile_h, sy);
		// The tile at or before the rect's start, on the grid from the origin (floor division, so left of it too)
		const auto first = [](int start, int origin, int step)
		{
			const int past = (start - origin) % step;
			return start - (past < 0 ? past + step : past);
		};
		const int x0 = first(sx.from, span_x(origin_x, 1.0f).from, w);
		const int y0 = first(sy.from, span_y(origin_y, 1.0f).from, h);
		for (int y = y0; y < sy.to; y += h)
		{
			for (int x = x0; x < sx.to; x += w)
				put(src, x, y, w, h, sx, sy, look);
		}
	}

	void kit_art::fill(const source& src, const art_rect& dst, const art_look& look)
	{
		if (dst.w <= 0.0f || dst.h <= 0.0f)
			return;
		begin();
		const bool widen = is_opaque(look);
		const span sx = span_x(dst.x, dst.w, widen), sy = span_y(dst.y, dst.h, widen);
		if (sx.size() <= 0 || sy.size() <= 0)
			return;
		const baked* made = bake({src.x, src.y, 1, 1}, 1, 1, false);
		if (!made || !made->on)
			return;
		draw_baked(*made, 0.0f, 0.0f, 1.0f, 1.0f, static_cast<float>(sx.from), static_cast<float>(sy.from),
			static_cast<float>(sx.size()), static_cast<float>(sy.size()), look);
	}
}
