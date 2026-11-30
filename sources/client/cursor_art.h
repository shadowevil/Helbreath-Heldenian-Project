// cursor_art.h: High-resolution software cursor art
//
// Draws the cursor frames from sprites/interface/cursors_hq.png (frame table in cursors_hq.json)
// at the original cursor frame's logical size and hotspot, sampled smoothly from the high-resolution
// source. A frame without HQ art, or a missing/invalid asset, makes draw() return false and
// nothing is drawn.

#pragma once

#include <memory>
#include <string>
#include <vector>

namespace hb::shared::render
{
	class IRenderer;
	class ITexture;
}

class CGame;

namespace hb::client
{
	/// <summary>Draws the cursor art for the current game mode at the mouse position, last in the frame so it is on top.</summary>
	/// <tags>cursor, mouse, hourglass, cursor art</tags>
	/// <remarks>The high-resolution cursor art is loaded on first use (a failure is logged by the loader). It is the only cursor art: a frame it lacks draws nothing. The item-target frames (9-11) carry their hotspot at the figure's centre in cursors_hq.json, so the grow/shrink animation is symmetric about the mouse point with no special case.</remarks>
	void draw_cursor(CGame* game);
}

class cursor_art
{
public:
	cursor_art();
	~cursor_art();

	/// <summary>Loads the sheet and frame table; logs and returns false on failure, after which draw() always
	/// returns false.</summary>
	/// <tags>high-resolution art, sprite sheet</tags>
	bool load(hb::shared::render::IRenderer& renderer, const std::string& png_path, const std::string& json_path);

	/// <summary>Frees the sheet and the frame table.</summary>
	void unload();
	bool is_loaded() const { return m_texture != nullptr; }

	/// <summary>Draws a frame with its hotspot at (x, y) in logical units; returns false when the frame has no HQ
	/// art.</summary>
	/// <tags>high-resolution art, hotspot</tags>
	bool draw(hb::shared::render::IRenderer& renderer, int frame, int x, int y) const;

private:
	struct frame_info
	{
		bool valid = false;
		float src_x = 0.0f;
		float src_y = 0.0f;
		float src_w = 0.0f;
		float src_h = 0.0f;
		float hotspot_x = 0.0f;  // source pixels from the src top-left
		float hotspot_y = 0.0f;
		float scale = 0.0f;      // logical units per source pixel (uniform fit into the original frame)
	};

	std::unique_ptr<hb::shared::render::ITexture> m_texture;
	std::vector<frame_info> m_frames;
};
