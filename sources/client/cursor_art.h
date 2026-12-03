// cursor_art.h: High-resolution software cursor art
//
// One picture per cursor, user_interface/cursors/<name>.png in the asset archives, frame index = cursor_type. Each is
// drawn at its logical size with its hotspot (the frame pivot, negated: the texel under the mouse point) on the mouse
// point, sampled smoothly from the high-resolution picture. A frame without a picture draws nothing.

#pragma once

#include <memory>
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
	/// <remarks>The cursor pictures are loaded on first use (a missing one is logged by the loader). The item-target frames
	/// (9-11) carry their hotspot at the figure's centre, so the grow/shrink animation is symmetric about the mouse point.</remarks>
	void draw_cursor(CGame* game);
}

class cursor_art
{
public:
	cursor_art();
	~cursor_art();

	/// <summary>Loads every cursor picture from the asset archives; returns false, logged, when none could be loaded.</summary>
	/// <tags>high-resolution art, asset archive</tags>
	bool load(hb::shared::render::IRenderer& renderer);

	/// <summary>Frees the pictures.</summary>
	void unload();
	bool is_loaded() const { return !m_frames.empty(); }

	/// <summary>Draws a frame with its hotspot at (x, y) in logical units; returns false when the frame has no picture.</summary>
	/// <tags>high-resolution art, hotspot</tags>
	bool draw(hb::shared::render::IRenderer& renderer, int frame, int x, int y) const;

private:
	struct frame_info
	{
		std::unique_ptr<hb::shared::render::ITexture> texture;   // null: no picture for this frame
		float src_x = 0.0f;
		float src_y = 0.0f;
		float src_w = 0.0f;
		float src_h = 0.0f;
		float hotspot_x = 0.0f;  // texels from the src top-left
		float hotspot_y = 0.0f;
		float scale = 0.0f;      // logical units per texel (uniform fit into the logical size)
	};

	std::vector<frame_info> m_frames;
};
