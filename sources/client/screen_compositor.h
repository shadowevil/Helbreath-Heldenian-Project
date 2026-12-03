#pragma once

#include "primitive_types.h"
#include "texture.h"

#include <memory>
#include <string_view>
#include <vector>

namespace hb::shared::render
{
class IRenderer;
}

namespace hb::client
{

/// <summary>A front-end screen's 1920x1080 picture, put together at runtime from general/config/screens.json (HH-0612).</summary>
/// <tags>front-end screens, compositor, background art, screens.json</tags>
/// <remarks>
/// The background and every layer but text are composed once on the CPU (premultiplied, in order) into one texture, so
/// draw_front_end_backdrop draws it like the old baked sheet and multiply needs no renderer support. Layers: "picture"
/// (a picture scaled into its rect; "blend": "multiply" darkens what is under it), "wood" (the wood frame's corners whole,
/// each edge an odd number of whole pieces, every second mirrored, over the tiled grain), "rope" (corners whole, each edge
/// whole pieces; "open_below" leaves out the bottom edge), "inset" (black at 1 - darken inside, then the panel kit's
/// bevel_box_g3 as a nine-slice at 2x) and "text" (a title, its words the localization "key"'s text, drawn live over the picture by draw_titles). Rects are pixels of
/// the 1920x1080 picture. The kit sizes (corners, grain inset, bevel margin) are not in screens.json; they are the trial's
/// values, below in screen_compositor.cpp.
/// </remarks>
class composed_screen
{
public:
	/// <summary>Composes the named screen of screens.json; false, logged, when the config or its background cannot be read
	/// (a missing layer picture is left out with a warning).</summary>
	bool load(hb::shared::render::IRenderer& renderer, std::string_view screen);

	/// <summary>The composed 1920x1080 picture, or nullptr before a successful load.</summary>
	hb::shared::render::ITexture* picture() const { return m_picture.get(); }

	/// <summary>Draws the screen's text layers placed by the backdrop's fit; call after draw_front_end_backdrop.</summary>
	void draw_titles(hb::shared::render::IRenderer& renderer, const hb::shared::render::art_fit& fit) const;

	void release();

private:
	struct title
	{
		std::unique_ptr<hb::shared::render::ITexture> fill;
		std::unique_ptr<hb::shared::render::ITexture> highlight;
		float x = 0.0f, y = 0.0f;   // picture px: the texture's top-left
	};

	std::unique_ptr<hb::shared::render::ITexture> m_picture;
	std::vector<title> m_titles;
};

}
