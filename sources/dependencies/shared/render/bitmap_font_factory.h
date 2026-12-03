#pragma once

#include "bitmap_font.h"
#include "sprite.h"
#include <vector>
#include <memory>

namespace hb::shared::text {

struct FontSpacing
{
    std::vector<int> charWidths;  // Per-character widths (if not using dynamic)
    int defaultWidth = 5;          // Default width when charWidths is empty
    bool useDynamicSpacing = false; // Use sprite frame widths for spacing
};

class BitmapFontFactory
{
public:
    virtual ~BitmapFontFactory() = default;

    virtual std::unique_ptr<IBitmapFont> CreateFont(hb::shared::sprite::ISprite* sprite, char firstChar, char lastChar,
                                                    int frameOffset, const FontSpacing& spacing) = 0;

    virtual std::unique_ptr<IBitmapFont> CreateFontDynamic(hb::shared::sprite::ISprite* sprite, char firstChar, char lastChar,
                                                           int frameOffset) = 0;
};

BitmapFontFactory* GetBitmapFontFactory();
void SetBitmapFontFactory(BitmapFontFactory* factory);

inline std::unique_ptr<IBitmapFont> CreateBitmapFont(hb::shared::sprite::ISprite* sprite, char firstChar, char lastChar,
                                                     int frameOffset, const FontSpacing& spacing)
{
    BitmapFontFactory* factory = GetBitmapFontFactory();
    if (!factory)
        return nullptr;
    return factory->CreateFont(sprite, firstChar, lastChar, frameOffset, spacing);
}

inline std::unique_ptr<IBitmapFont> CreateBitmapFontDynamic(hb::shared::sprite::ISprite* sprite, char firstChar, char lastChar,
                                                            int frameOffset)
{
    BitmapFontFactory* factory = GetBitmapFontFactory();
    if (!factory)
        return nullptr;
    return factory->CreateFontDynamic(sprite, firstChar, lastChar, frameOffset);
}

} // namespace hb::shared::text
