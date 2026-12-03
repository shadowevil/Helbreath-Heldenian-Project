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

    /// <summary>Sets the source every sheet sprite reads its pixels from (create_sprite_from_sheet).</summary>
    /// <tags>sprite sheet, asset archive, startup</tags>
    virtual void set_sheet_source(sheet_source source) = 0;

    /// <summary>Create a sprite that shows frames of a spritesheet entry; no pixels are read here.</summary>
    /// <tags>sprite sheet, asset archive, shared texture</tags>
    /// <remarks>frames are in sheet pixels, in the order the sprite numbers them; art_scale is image pixels per logical pixel,
    /// and the sprite reports and draws frames at logical size.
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
};

//------------------------------------------------------------------
// Global Sprite Factory Access
//------------------------------------------------------------------

class Sprites {
public:
    static void set_factory(ISpriteFactory* factory);

    static ISpriteFactory* get_factory();

    static void destroy(ISprite* sprite);

    static void set_ambient_light_level(int level);
    static int get_ambient_light_level();

private:
    static ISpriteFactory* s_factory;
};

} // namespace hb::shared::sprite
