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

		struct baked
		{
			std::unique_ptr<hb::shared::render::ITexture> texture;   // null: the art there is fully transparent, or failed
			std::size_t bytes = 0;
			std::chrono::steady_clock::time_point used{};
			std::chrono::steady_clock::time_point retry_at{};
			bool failed = false;
		};

		/// <summary>The pixels between two edges; a length that rounds to none is one pixel when widened, else empty.</summary>
		span span_x(float x, float w, bool widen = true) const;
		span span_y(float y, float h, bool widen = true) const;
		void begin();
		void flush();
		void evict();
		void render_bake(const source& src, bool mirror, hb::shared::render::image_pixels& out) const;
		const baked* bake(const source& src, int w, int h, bool mirror);
		void put(const source& src, int x, int y, int w, int h, const span& clip_x, const span& clip_y, const art_look& look, bool mirror = false);

		hb::shared::render::IRenderer* m_renderer = nullptr;   // not owned
		hb::shared::render::image_pixels m_pixels;
		std::map<std::array<int, 7>, baked> m_bakes;   // source rect, drawn size, mirrored
		std::size_t m_bytes = 0;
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
