// Creates SFMLSprite instances over spritesheet entries read from the asset archives

#pragma once

#include "sprite_factory.h"
#include "sfml_sheet_cache.h"
#include <memory>
#include <string>

class SFMLRenderer;
class SFMLSprite;

class SFMLSpriteFactory : public hb::shared::sprite::ISpriteFactory
{
public:
    SFMLSpriteFactory(SFMLRenderer* renderer);
    virtual ~SFMLSpriteFactory();

    //------------------------------------------------------------------
    // ISpriteFactory Implementation
    //------------------------------------------------------------------

    void set_sheet_source(hb::shared::sprite::sheet_source source) override;
    hb::shared::sprite::ISprite* create_sprite_from_sheet(
        std::string_view entry,
        std::vector<hb::shared::sprite::SpriteRect> frames,
        bool alphaEffect = true,
        int art_scale = 1) override;

    void destroy_sprite(hb::shared::sprite::ISprite* sprite) override;

    void set_ambient_light_level(int level) override;
    int get_ambient_light_level() const override;

private:
    /// <summary>A new sprite at the current ambient light level; sheets set makes path a spritesheet entry.</summary>
    SFMLSprite* make_sprite(const std::vector<hb::shared::sprite::SpriteRect>& frames, const std::string& path,
                            bool alphaEffect, int art_scale, hb::shared::sprite::sfml_sheet_cache* sheets);

    SFMLRenderer* m_renderer;
    int m_ambient_light_level;
    // Sheets shared by the sprites of create_sprite_from_sheet, which point at it: the factory outlives its sprites
    std::unique_ptr<hb::shared::sprite::sfml_sheet_cache> m_sheets;
};
