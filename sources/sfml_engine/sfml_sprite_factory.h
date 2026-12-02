// Creates SFMLSprite instances from extracted sprite folders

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

    hb::shared::sprite::ISprite* create_sprite(const std::string& asset_name, int spriteIndex, bool alphaEffect = true) override;
    hb::shared::sprite::ISprite* create_sprite_from_metadata(
        const std::vector<hb::shared::sprite::SpriteRect>& frames,
        const std::string& image_path,
        bool alphaEffect = true,
        int art_scale = 1) override;

    void set_sheet_source(hb::shared::sprite::sheet_source source) override;
    hb::shared::sprite::ISprite* create_sprite_from_sheet(
        std::string_view entry,
        std::vector<hb::shared::sprite::SpriteRect> frames,
        bool alphaEffect = true,
        int art_scale = 1) override;

    void destroy_sprite(hb::shared::sprite::ISprite* sprite) override;

    void set_ambient_light_level(int level) override;
    int get_ambient_light_level() const override;

    int get_sprite_count(const std::string& asset_name) const override;

    //------------------------------------------------------------------
    // Configuration
    //------------------------------------------------------------------

    /// <summary>Set the sprite path prefix (default: "sprites").</summary>
    /// <tags>asset path, sprite root</tags>
    void SetSpritePath(const std::string& path) { m_spritePath = path; }
    std::string get_sprite_path() const override { return m_spritePath; }

private:
    /// <summary>A new sprite at the current ambient light level; sheets set makes path a spritesheet entry.</summary>
    SFMLSprite* make_sprite(const std::vector<hb::shared::sprite::SpriteRect>& frames, const std::string& path,
                            bool alphaEffect, int art_scale, hb::shared::sprite::sfml_sheet_cache* sheets);

    SFMLRenderer* m_renderer;
    std::string m_spritePath;
    int m_ambient_light_level;
    // Sheets shared by the sprites of create_sprite_from_sheet, which point at it: the factory outlives its sprites
    std::unique_ptr<hb::shared::sprite::sfml_sheet_cache> m_sheets;
};
