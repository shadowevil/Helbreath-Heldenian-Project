#pragma once

#include <cstdint>

class CGame;

/// <summary>Map object shadows drawn from object_shadows.json instead of baked into pictures (HH-0609, d-141).</summary>
/// <tags>shadows, map objects, trees, docks</tags>
/// <remarks>Each listed object gets a black texture made once at load from its shadow mask (shadow_mask.h), drawn at the
/// kind's alpha by day and by night, lighter while a tree covers the player. Objects not listed have no shadow; tiles never do.</remarks>
namespace hb::client
{

/// <summary>Reads object_shadows.json and makes every listed object's shadow texture, decoding each object sheet once. Call
/// after load_world_sprites, with the renderer up. False, with an error logged, when the config is missing or malformed.</summary>
bool build_object_shadows(CGame& game);

/// <summary>Draws the shadow of a map object drawn at (x, y) (its sprite's draw position), unless it has none or is drawn
/// under the objects. over_player: the object covers the player (its lighter shadow).</summary>
void draw_object_shadow(CGame& game, std::uint16_t object_id, int x, int y, bool over_player);

/// <summary>Draws the shadow of a map object drawn at (x, y) if its kind lies under every object (docks); the pass before the objects.</summary>
void draw_under_object_shadow(CGame& game, std::uint16_t object_id, int x, int y);

/// <summary>Frees the shadow textures; call before the renderer goes.</summary>
void unload_object_shadows();

}
