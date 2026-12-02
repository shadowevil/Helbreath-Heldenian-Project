#pragma once

#include "primitive_types.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <vector>

class CGame;

namespace hb::shared::render
{
class IRenderer;
}

/// <summary>Map object shadows drawn from object_shadows.json instead of baked into pictures (HH-0609, d-141).</summary>
/// <tags>shadows, map objects, trees, docks</tags>
/// <remarks>Each listed object gets a black texture made once at load from its shadow mask (shadow_mask.h), drawn at the
/// kind's alpha by day and by night, lighter while a tree covers the player. Objects not listed have no shadow; tiles never do.
/// The load is split for the loading worker (HH-0620): prepare_object_shadows builds the masks off the main thread,
/// install_object_shadows makes their textures on it.</remarks>
namespace hb::client
{

struct world_tables;

/// <summary>One object's shadow before its texture exists: the mask as black RGBA and how it is drawn.</summary>
struct shadow_image
{
	/// <summary>Its object's index (object id - 1).</summary>
	std::size_t index = 0;
	hb::shared::render::image_pixels pixels;
	/// <summary>Its corner from the object's draw position.</summary>
	int dx = 0;
	int dy = 0;
	std::uint8_t alpha_day = 140;
	std::uint8_t alpha_night = 70;
	std::uint8_t alpha_over_player = 140;
	std::uint8_t alpha_over_player_night = 70;
	bool under_objects = false;
};

/// <summary>Every object's shadow image, made by prepare_object_shadows; installed a few textures per frame.</summary>
struct object_shadow_plan
{
	/// <summary>The world's object count: the shadow table's size.</summary>
	std::size_t object_count = 0;
	std::vector<shadow_image> images;
	/// <summary>Time spent reading the object sheets and building the masks, for the load's log line.</summary>
	double sheet_ms = 0.0;
	double mask_ms = 0.0;
	/// <summary>How many images install_object_shadows has made into textures, and the time it took.</summary>
	std::size_t installed = 0;
	double texture_ms = 0.0;
};

/// <summary>Reads object_shadows.json and builds every listed object's shadow mask from the world's object sheets, decoding
/// each sheet once. Touches no game state: safe on the loading worker. A missing or malformed config is logged and yields no
/// shadows (it never ends the client); a stop request returns what is made so far.</summary>
object_shadow_plan prepare_object_shadows(const world_tables& world, const std::stop_token& stop);

/// <summary>Makes the plan's textures, from plan.installed on, until the deadline passes; true once every one is made. The first
/// call frees any previous shadows. Main thread, with the renderer up.</summary>
bool install_object_shadows(hb::shared::render::IRenderer& renderer, object_shadow_plan& plan,
	std::chrono::steady_clock::time_point deadline);

/// <summary>Draws the shadow of a map object drawn at (x, y) (its sprite's draw position), unless it has none or is drawn
/// under the objects. over_player: the object covers the player (its lighter shadow).</summary>
void draw_object_shadow(CGame& game, std::uint16_t object_id, int x, int y, bool over_player);

/// <summary>Draws the shadow of a map object drawn at (x, y) if its kind lies under every object (docks); the pass before the objects.</summary>
void draw_under_object_shadow(CGame& game, std::uint16_t object_id, int x, int y);

/// <summary>Frees the shadow textures; call before the renderer goes.</summary>
void unload_object_shadows();

}
