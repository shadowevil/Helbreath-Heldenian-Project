// Creates SFMLSprite instances from extracted sprite folders

#pragma once

#include "sprite_factory.h"
#include <string>

class SFMLRenderer;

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
    SFMLRenderer* m_renderer;
    std::string m_spritePath;
    int m_ambient_light_level;
};
