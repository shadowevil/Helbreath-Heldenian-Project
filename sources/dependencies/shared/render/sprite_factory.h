#pragma once

#include "primitive_types.h"
#include "sprite.h"
#include "sprite_types.h"
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::shared::sprite {

/// <summary>Where sheet pixels come from: the raw RGBA of the spritesheet entry at a path (width, height and
/// width * height * 4 bytes); width 0 when the entry is absent or not a sheet. Must not throw.</summary>
/// <tags>sprite sheet, asset archive, pixels</tags>
/// <remarks>The client sets it from its asset archives (sprite_builder); the engine calls it at a sheet's first draw.</remarks>
using sheet_source = std::function<hb::shared::render::image_pixels(std::string_view entry)>;

class ISpriteFactory {
public:
    virtual ~ISpriteFactory() = default;

    //------------------------------------------------------------------
    // Sprite Creation/Destruction
    //------------------------------------------------------------------

    /// <summary>Create a sprite from an extracted sprite folder asset_name: Asset name below the sprite path (e.g.,
    /// "npcs/ogre") spriteIndex: Index of the sprite within the asset alphaEffect: Whether this sprite supports alpha
    /// degree changes.</summary>
    /// <tags>sprite loading, asset folder, npc art</tags>
    virtual ISprite* create_sprite(const std::string& asset_name, int spriteIndex, bool alphaEffect = true) = 0;

    /// <summary>Create a sprite from pre-loaded metadata (used by SpriteLoader for batch loading).</summary>
    /// <tags>sprite loading, batch, manifest</tags>
    /// <remarks>Only stores frame rects + image path — no image data is read. Texture is loaded on demand from image_path when
    /// the sprite is first drawn; an empty image_path is an empty sprite. frames are in image pixels; art_scale is
    /// image pixels per logical pixel (folder_sprite::art_scale), and the sprite reports and draws frames at logical
    /// size.</remarks>
    virtual ISprite* create_sprite_from_metadata(
        const std::vector<SpriteRect>& frames,
        const std::string& image_path,
        bool alphaEffect = true,
        int art_scale = 1) = 0;

    /// <summary>Sets the source every sheet sprite reads its pixels from (create_sprite_from_sheet).</summary>
    /// <tags>sprite sheet, asset archive, startup</tags>
    virtual void set_sheet_source(sheet_source source) = 0;

    /// <summary>Create a sprite that shows frames of a spritesheet entry; no pixels are read here.</summary>
    /// <tags>sprite sheet, asset archive, shared texture</tags>
    /// <remarks>frames are in sheet pixels, in the order the sprite numbers them; art_scale as for create_sprite_from_metadata.
    /// Every sprite of one entry shares one texture, read from the sheet source at the first draw of any of them and
    /// released when the last of them unloads. No frames, or an entry the source cannot give, draws nothing.</remarks>
    virtual ISprite* create_sprite_from_sheet(
        std::string_view entry,
        std::vector<SpriteRect> frames,
        bool alphaEffect = true,
        int art_scale = 1) = 0;

    virtual void destroy_sprite(ISprite* sprite) = 0;

    //------------------------------------------------------------------
    // Global Alpha Degree (legacy feature)
    //------------------------------------------------------------------

    /// <summary>Set global alpha degree affecting all sprites with alphaEffect enabled Degree 1 = normal, Degree 2 =
    /// night/dark mode.</summary>
    /// <tags>night mode, day night, ambient light, alpha</tags>
    virtual void set_ambient_light_level(int level) = 0;
    virtual int get_ambient_light_level() const = 0;

    //------------------------------------------------------------------
    // Asset Information
    //------------------------------------------------------------------

    /// <summary>get the number of sprites in an asset Returns 0 if the asset is unknown or its manifest is invalid.</summary>
    /// <tags>sprite sheet, manifest, asset</tags>
    virtual int get_sprite_count(const std::string& asset_name) const = 0;

    //------------------------------------------------------------------
    // Path Configuration
    //------------------------------------------------------------------

    virtual std::string get_sprite_path() const = 0;
};

//------------------------------------------------------------------
// Global Sprite Factory Access
//------------------------------------------------------------------

class Sprites {
public:
    static void set_factory(ISpriteFactory* factory);

    static ISpriteFactory* get_factory();

    static ISprite* create(const std::string& asset_name, int spriteIndex, bool alphaEffect = true);
    static void destroy(ISprite* sprite);

    static void set_ambient_light_level(int level);
    static int get_ambient_light_level();

    static int get_sprite_count(const std::string& asset_name);

    static std::string get_sprite_path();

private:
    static ISpriteFactory* s_factory;
};

} // namespace hb::shared::sprite
