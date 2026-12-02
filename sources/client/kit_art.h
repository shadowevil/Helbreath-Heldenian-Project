// kit_art.h: A kit's art sheet drawn nearest on whole window pixels (the panel kit and the HUD kit, d-105)
//
// Every draw puts its edges on whole window pixels, so adjoining draws share an edge. The art between them is baked
// on the CPU at that size, each pixel from source pixel floor(pixel * art / drawn), the upper-left of its group, and
// drawn 1:1. UI Anti-Aliasing softens the seams of an enlarged axis: 0% nothing, 100% a one-pixel blend. Bakes are
// kept until the UI scale or the strength changes.

#pragma once

#include "game_geometry.h"
#include "primitive_types.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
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
	/// <summary>A rect in UI units; fractional where a draw spans the window.</summary>
	struct art_rect
	{
		float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
	};

	/// <summary>How an art draw is coloured.</summary>
	struct art_look
	{
		float alpha = 1.0f;
		hb::shared::render::draw_tint tint;
	};

	/// <summary>A kit sheet's pixels and their bakes for the UI scale in force.</summary>
	/// <tags>nearest, bake, ui scale, ui anti-aliasing, hd art</tags>
	/// <remarks>For the UI view only. Sources are sheet pixels, destinations UI units.</remarks>
	class kit_art
	{
	public:
		using source = hb::shared::geometry::GameRectangle;

		/// <summary>Window pixels from one to another, on one axis.</summary>
		struct span
		{
			int from = 0, to = 0;
			int size() const { return to - from; }
		};

		kit_art();
		~kit_art();

		/// <summary>Takes the sheet's pixels (a kit_atlas packed from archive pictures); throws std::runtime_error when they
		/// are empty or malformed. The renderer must outlive this.</summary>
		void load(hb::shared::render::IRenderer& renderer, hb::shared::render::image_pixels pixels);
		/// <summary>Throws std::runtime_error unless the source is a non-empty part of the sheet.</summary>
		void check(const source& src, const std::string& name) const;
		/// <summary>True when every pixel of the source is the same: it then draws as a plain fill.</summary>
		bool is_flat(const source& src) const;

		/// <summary>Bakes a tile whenever the scale or the anti-aliasing changes, so the first dialog that shows it does not stall.</summary>
		void bake_ahead(const source& src, int tile_w, int tile_h);

		/// <summary>The window pixels a length is drawn on now, for a text placed on its art.</summary>
		/// <tags>window pixels, centring, text fit</tags>
		span pixels_x(float x, float w) const;
		span pixels_y(float y, float h) const;
		/// <summary>Draws the source between the rect's pixel edges.</summary>
		void draw(const source& src, const art_rect& dst, const art_look& look = {}, bool mirror = false);
		/// <summary>The same, but only the part of it inside the clip rect (a gauge's fill): the art stays where the whole is.</summary>
		void draw_clipped(const source& src, const art_rect& dst, const art_rect& clip, const art_look& look = {});
		/// <summary>Draws the source at its rounded size (half to even) from the pixel nearest the corner, so it is the same size wherever it is.</summary>
		void draw_sized(const source& src, const art_rect& dst, const art_look& look = {});
		/// <summary>Repeats a tile of tile_w x tile_h units over the rect, the grid starting at the origin.</summary>
		/// <remarks>Every repeat is the same whole number of pixels, so no tile differs from the next.</remarks>
		void tile(const source& src, int tile_w, int tile_h, const art_rect& dst, float origin_x, float origin_y, const art_look& look = {});
		/// <summary>Fills the rect with the colour of the source's first pixel.</summary>
		void fill(const source& src, const art_rect& dst, const art_look& look = {});

	private:
		struct tile_size
		{
			source art;
			int w = 0, h = 0;   // units
		};

		/// <summary>A shared texture the bakes are packed into on shelves (HH-0618), so a dialog's pieces draw from one
		/// texture and the renderer batches them into a few draw calls. A bake larger than a page gets a page of its own.</summary>
		/// <tags>atlas page, shelf packing, ui batch</tags>
		struct page
		{
			std::unique_ptr<hb::shared::render::ITexture> texture;
			int width = 0, height = 0;
			int shelf_y = 0, shelf_h = 0, cursor_x = 0;   // the open shelf
			std::size_t bytes = 0;
			std::chrono::steady_clock::time_point used{};   // the latest draw of any bake on it
		};

		struct baked
		{
			page* on = nullptr;   // null: the art there is fully transparent, or failed
			int x = 0, y = 0;     // the bake's top-left on its page, inside its replicated one-pixel border
			std::chrono::steady_clock::time_point used{};   // read for pixel-less entries (evict_page)
			std::chrono::steady_clock::time_point retry_at{};
			bool failed = false;
		};

		/// <summary>The pixels between two edges; a length that rounds to none is one pixel when widened, else empty.</summary>
		span span_x(float x, float w, bool widen = true) const;
		span span_y(float y, float h, bool widen = true) const;
		void begin();
		void flush();
		/// <summary>Drops the pixel-less entries idle past evict_after, then frees the page drawn least lately, with its
		/// bakes, if none of them was drawn within evict_after; true when a page went.</summary>
		bool evict_page();
		/// <summary>Room for a w x h block: the open shelf of the newest page, a new shelf, or a new page; nullptr when no
		/// page can be made. Takes nothing: claim takes the room once the block is written there.</summary>
		page* place(int w, int h, int& x, int& y);
		/// <summary>Marks the room place gave as used (the shelf it opened, the cursor past the block).</summary>
		static void claim(page& on, int x, int y, int w, int h);
		void render_bake(const source& src, bool mirror, hb::shared::render::image_pixels& out) const;
		const baked* bake(const source& src, int w, int h, bool mirror);
		void put(const source& src, int x, int y, int w, int h, const span& clip_x, const span& clip_y, const art_look& look, bool mirror = false);
		/// <summary>Draws part of a bake: src_* in its own pixels, dst_* window pixels.</summary>
		void draw_baked(const baked& made, float src_x, float src_y, float src_w, float src_h,
			float dst_x, float dst_y, float dst_w, float dst_h, const art_look& look) const;

		hb::shared::render::IRenderer* m_renderer = nullptr;   // not owned
		hb::shared::render::image_pixels m_pixels;
		std::map<std::array<int, 7>, baked> m_bakes;   // source rect, drawn size, mirrored
		std::vector<std::unique_ptr<page>> m_pages;    // the newest last
		std::size_t m_bytes = 0;                       // every page's
		std::vector<tile_size> m_ahead;
		bool m_ahead_done = false;
		hb::shared::render::pixel_grid m_grid;         // the grid baked for; scale 0: none
		int m_aa = 0;
		float m_pending_scale = 0.0f;                  // a scale not held long enough to bake for yet
		std::chrono::steady_clock::time_point m_pending_since{};
		std::chrono::steady_clock::time_point m_now{};   // this draw's time
		float m_failed_scale = 0.0f;                   // the scale whose failure was logged; 0: none
	};
}
