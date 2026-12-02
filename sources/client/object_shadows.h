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
/// <remarks>Each listed object gets a black mask made once at load (shadow_mask.h), packed onto shared pages and drawn at the
/// kind's alpha by day and by night, lighter while a tree covers the player. Objects not listed have no shadow; tiles never do.
/// The load is split for the loading worker (HH-0620): prepare_object_shadows builds the masks off the main thread,
/// packed onto shared atlas pages; install_object_shadows makes the page textures and installs the shadows on it.</remarks>
namespace hb::client
{

struct world_tables;

/// <summary>One object's shadow before its page texture exists: where its mask sits on its page and how it is drawn.</summary>
struct shadow_image
{
	/// <summary>Its object's index (object id - 1).</summary>
	std::size_t index = 0;
	/// <summary>Its page (object_shadow_plan::pages) and its rect there.</summary>
	std::size_t page = 0;
	int u = 0;
	int v = 0;
	int width = 0;
	int height = 0;
	/// <summary>Its corner from the object's draw position.</summary>
	int dx = 0;
	int dy = 0;
	std::uint8_t alpha_day = 140;
	std::uint8_t alpha_night = 70;
	std::uint8_t alpha_over_player = 140;
	std::uint8_t alpha_over_player_night = 70;
	bool under_objects = false;
};

/// <summary>Every object's shadow image, made by prepare_object_shadows; installed a few per frame.</summary>
/// <remarks>The masks are packed onto shared pages (black RGBA) so neighbouring shadows draw from one texture and batch
/// (HH-0618); images are in page order, and a page becomes a texture when its first image is installed.</remarks>
struct object_shadow_plan
{
	/// <summary>The world's object count: the shadow table's size.</summary>
	std::size_t object_count = 0;
	std::vector<shadow_image> images;
	std::vector<hb::shared::render::image_pixels> pages;
	/// <summary>Time spent reading the object sheets and building the masks, for the load's log line.</summary>
	double sheet_ms = 0.0;
	double mask_ms = 0.0;
	/// <summary>How many images install_object_shadows has installed (their page textures made), and the time it took.</summary>
	std::size_t installed = 0;
	double texture_ms = 0.0;
};

/// <summary>Reads object_shadows.json and builds every listed object's shadow mask from the world's object sheets, decoding
/// each sheet once. Touches no game state: safe on the loading worker. A missing or malformed config is logged and yields no
/// shadows (it never ends the client); a stop request returns what is made so far.</summary>
object_shadow_plan prepare_object_shadows(const world_tables& world, const std::stop_token& stop);

/// <summary>Installs the plan's shadows from plan.installed on (a page's texture made with its first image) until the deadline
/// passes; true once every one is installed. The first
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
