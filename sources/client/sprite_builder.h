#pragma once

#include "primitive_types.h"
#include "sprite_collection.h"
#include "sprite_factory.h"
#include "texture.h"

#include <cstddef>
#include <memory>
#include <span>
#include <string_view>

namespace hb::shared::render
{
class IRenderer;
}

/// <summary>Sprites and pictures cut from the asset archives (HH-0609): what the category loaders call instead of reading sprite folders.</summary>
/// <tags>sprite sheet, asset archive, sprite loading, pictures</tags>
/// <remarks>
/// Entry paths are archive paths with the pack first and the file name as packed, ".png" included:
/// "entities/creatures/ogre/attack.png", "items/models/wizard_hat/015.png", "world/tiles/tiles_00.png".
/// Every .png of the archives is a spritesheet entry: raw RGBA pixels plus a frame table (x, y, w, h, pivot_x, pivot_y in
/// sheet pixels). Frame k of a sheet is the k-th record of that table; a sprite numbers its own frames 0.. in the order it
/// was given them. An entity action sheet holds its 8 directions one after another, N, NE, E, SE, S, SW, W, NW, with
/// K = frames / 8 each, so the old sprite of direction d (1..8) is make_sheet_sprite(entry, (d - 1) * K, K).
///
/// Nothing is decoded here: a sprite reads only the frame table now and its pixels at its first draw. All sprites of one
/// entry share a single texture, which stays resident while any of them is loaded and is freed when the last one
/// unloads (ISprite::Unload, as release_unused_sprites does); the resident byte totals count each sheet once.
///
/// A missing entry, or frames past the end of the sheet, give an empty sprite that draws nothing (never a crash and never
/// nullptr while a sprite factory is set), with one warning per entry path. A sheet larger than the GPU texture limit
/// (sf::Texture::getMaximumSize; the largest archive sheet is 2384 px) also draws nothing, with a warning.
/// High-resolution sheets (logical size an exact integer fraction of the sheet size) get that art scale; a non-integer
/// ratio is drawn at scale 1 with a warning. Game thread only.
/// </remarks>
namespace hb::client
{

/// <summary>An owned sprite; hand it to a SpriteCollection with set(index, std::move(sprite)).</summary>
using sprite_ptr = hb::shared::sprite::SpriteCollection::SpritePtr;

/// <summary>Points the sprite factory's sheet source at the asset archives. Called once by CGame::on_start after the
/// factory is created; every sheet sprite reads its pixels through it.</summary>
void install_sheet_source(hb::shared::sprite::ISpriteFactory& factory);

/// <summary>A sprite of every frame of a sheet, in the sheet's order.</summary>
/// <remarks>Example: item atlas 0 is make_whole_sheet_sprite("items/atlas/000.png").</remarks>
sprite_ptr make_whole_sheet_sprite(std::string_view entry, bool alpha_effect = true);

/// <summary>A sprite of count frames of a sheet starting at first; its frame 0 is the sheet's frame first.</summary>
/// <remarks>Example: ogre attack facing east (direction 3, 6 frames each) is make_sheet_sprite("entities/creatures/ogre/attack.png", 12, 6).</remarks>
sprite_ptr make_sheet_sprite(std::string_view entry, std::size_t first, std::size_t count, bool alpha_effect = true);

/// <summary>A sprite of the listed sheet frames in the order listed (its frame i is the sheet's frame frames[i]): several
/// ranges joined (hair and underwear sets), or a renumbered effect slot.</summary>
sprite_ptr make_sheet_sprite(std::string_view entry, std::span<const std::size_t> frames, bool alpha_effect = true);

/// <summary>A whole picture as a display texture, as create_texture_from_file gives: a .png spritesheet entry from its raw
/// pixels, any other entry (a .jpg minimap) decoded from its bytes. nullptr, with a warning, when the entry is missing or
/// cannot be made a texture.</summary>
/// <remarks>Example: load_picture(renderer, "world/minimaps/aresden_near.jpg").</remarks>
std::unique_ptr<hb::shared::render::ITexture> load_picture(hb::shared::render::IRenderer& renderer, std::string_view entry,
	hb::shared::render::texture_filter filter = hb::shared::render::texture_filter::smooth);

}
