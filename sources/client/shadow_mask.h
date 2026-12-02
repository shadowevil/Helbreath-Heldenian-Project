#pragma once

#include <array>
#include <cstdint>
#include <vector>

/// <summary>Shadow masks of map objects from their pictures and their object_shadows.json entries (HH-0609, d-141): pure
/// geometry, no renderer or config.</summary>
/// <tags>shadows, map objects, projection, mask</tags>
/// <remarks>Ports of the reviewed reference scripts the user approved on the shadow page (.claude/scratch/pm/frame_shadows.py,
/// post_shadows.py, docks_deck.py, and the tree fit of shadow_fit.py): trees are a projection of the tree; legged frames,
/// signposts, lamps and wells are drawn from their logs, upright faces and round bodies, each starting at its own foot;
/// barrels, crates and carts are grounded per column; docks shift the deck and lean each leg in proportion to its height.</remarks>
namespace hb::client
{

namespace shadow_kind
{
enum type
{
	tree,
	frame,
	parts,
	ground,
	deck,
};
}

/// <summary>An object picture's drawn pixels (alpha above 0), row by row.</summary>
struct picture_alpha
{
	int width = 0;
	int height = 0;
	std::vector<std::uint8_t> drawn;

	bool at(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height && drawn[y * width + x] != 0; }
};

/// <summary>A shadow's pixels; x and y place its top-left corner relative to the picture's top-left corner.</summary>
struct shadow_mask
{
	int x = 0;
	int y = 0;
	int width = 0;
	int height = 0;
	std::vector<std::uint8_t> bits;
};

/// <summary>One object's shadow entry of object_shadows.json, its kind's defaults filled in. Points are picture pixels;
/// g is the ground row under the point.</summary>
struct shadow_spec
{
	shadow_kind::type kind = shadow_kind::parts;
	/// <summary>Tree: each picture row is height of a shadow row high and moves skew px sideways; offset places the base.</summary>
	float height = 0.0f;
	float skew = 0.0f;
	float offset_x = 0.0f;
	float offset_y = 0.0f;
	/// <summary>Frame: the log width; parts logs carry their own.</summary>
	float log_width = 0.0f;
	/// <summary>Logs: x1, y1, g1, x2, y2, g2, width.</summary>
	std::vector<std::array<float, 7>> logs;
	/// <summary>Upright faces: polygons of (x, y, g).</summary>
	std::vector<std::vector<std::array<float, 3>>> faces;
	/// <summary>Round bodies: x1, y1, g1, r1, x2, y2, g2, r2 (half widths); flat is their height over width on the ground.</summary>
	std::vector<std::array<float, 8>> rounds;
	float flat = 1.0f;
	/// <summary>Parts: picture rows from this one down are grounded like a crate; -1 for none.</summary>
	int stones = -1;
	/// <summary>Ground: how fast the ground line may rise per column.</summary>
	float slope = 0.6f;
	/// <summary>Deck: the deck's shadow shift and the leg height over which a leg's shadow leans to its foot.</summary>
	float shift_x = 0.0f;
	float shift_y = 0.0f;
	float leg = 64.0f;
};

/// <summary>The shadow mask of a picture; empty (width 0) when nothing casts.</summary>
shadow_mask build_shadow_mask(const picture_alpha& picture, const shadow_spec& spec);

}
