#include "sfml_sprite_factory.h"
#include "sfml_sprite.h"
#include "sfml_renderer.h"
#include <utility>

SFMLSpriteFactory::SFMLSpriteFactory(SFMLRenderer* renderer)
    : m_renderer(renderer)
    , m_ambient_light_level(1)
    , m_sheets(std::make_unique<hb::shared::sprite::sfml_sheet_cache>())
{
}

SFMLSpriteFactory::~SFMLSpriteFactory()
{
    // Note: Factory does not own created sprites
    // Caller is responsible for destroying sprites via destroy_sprite
}

void SFMLSpriteFactory::set_sheet_source(hb::shared::sprite::sheet_source source)
{
    m_sheets->set_source(std::move(source));
}

hb::shared::sprite::ISprite* SFMLSpriteFactory::create_sprite_from_sheet(
    std::string_view entry,
    std::vector<hb::shared::sprite::SpriteRect> frames,
    bool alphaEffect,
    int art_scale)
{
    // No frames is the empty sprite: it never reads its sheet
    const std::string path = frames.empty() ? std::string() : std::string(entry);
    return make_sprite(frames, path, alphaEffect, art_scale, m_sheets.get());
}

SFMLSprite* SFMLSpriteFactory::make_sprite(const std::vector<hb::shared::sprite::SpriteRect>& frames, const std::string& path,
                                           bool alphaEffect, int art_scale, hb::shared::sprite::sfml_sheet_cache* sheets)
{
    SFMLSprite* sprite = new SFMLSprite(m_renderer, frames, path, alphaEffect, art_scale, sheets);

    if (alphaEffect && m_ambient_light_level != 1)
    {
        sprite->set_ambient_light_level(static_cast<char>(m_ambient_light_level));
    }

    return sprite;
}

void SFMLSpriteFactory::destroy_sprite(hb::shared::sprite::ISprite* sprite)
{
    delete sprite;
}

void SFMLSpriteFactory::set_ambient_light_level(int level)
{
    m_ambient_light_level = level;

    if (m_renderer)
    {
        m_renderer->set_ambient_light_level(static_cast<char>(level));
    }
}

int SFMLSpriteFactory::get_ambient_light_level() const
{
    return m_ambient_light_level;
}
