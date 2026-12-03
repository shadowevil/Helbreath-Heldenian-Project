#pragma once

#include "game_geometry.h"
#include "primitive_types.h"

#include <map>
#include <string>
#include <string_view>

namespace hb::client
{

/// <summary>One CPU sheet packed at load from separate archive pictures, for kit_art (the panel and HUD kits, HH-0609).</summary>
/// <tags>kit, atlas, asset archive, hd art</tags>
/// <remarks>add() every picture first, then pack(); a picture's rect in the sheet is then where(entry). Pictures sit on
/// shelves 2 px apart; kit_art never samples past a source rect, so no bleed is needed.</remarks>
class kit_atlas
{
public:
	/// <summary>A picture's size in the archive, read now (no pixels); the same entry twice is one picture.</summary>
	/// <remarks>Throws std::runtime_error naming the entry when it is missing or not a picture.</remarks>
	void add(std::string_view entry);

	/// <summary>Reads every picture's pixels into the sheet. Throws std::runtime_error naming a picture that cannot be read.</summary>
	void pack();

	/// <summary>The picture's whole rect in the sheet. Throws std::runtime_error for an entry never added.</summary>
	hb::shared::geometry::GameRectangle where(std::string_view entry) const;

	/// <summary>The packed sheet; give it to kit_art::load (it may be moved from).</summary>
	hb::shared::render::image_pixels& pixels() { return m_pixels; }

private:
	std::map<std::string, hb::shared::geometry::GameRectangle, std::less<>> m_rects;   // size known; x, y set by pack
	hb::shared::render::image_pixels m_pixels;
};

}
