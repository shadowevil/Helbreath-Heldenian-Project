// front_end_backdrop.h: The 1920x1080 picture behind a front-end screen

#pragma once

#include "primitive_types.h"

namespace hb::shared::render
{
	class IRenderer;
	class ITexture;
}

namespace hb::client
{
	/// <summary>Draws a front-end screen's 1920x1080 picture at its height_fit. Where the window is wider than it, its sides
	/// fade to the black beside it.</summary>
	/// <tags>front-end screens, background art, ultra-wide, fade to black</tags>
	/// <remarks>Draw it before everything in front of the picture: the fade dims what is under it.</remarks>
	void draw_front_end_backdrop(hb::shared::render::IRenderer& renderer, hb::shared::render::ITexture* picture,
		const hb::shared::render::art_fit& fit);
}
