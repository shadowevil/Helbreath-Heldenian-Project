#pragma once

#include <cstdint>
#include <string_view>

namespace hb::shared::text {

struct BitmapTextParams
{
    int16_t m_tint_r = 0;
    int16_t m_tint_g = 0;
    int16_t m_tint_b = 0;
    float m_alpha = 1.0f;
    bool m_shadow = false;
    bool m_color_replace = false;  // true = direct RGB color, false = offset-based tint
    bool m_use_additive = false;     // true = additive blending for bright text on dark sprites

    /// <summary>Factory methods for common configurations.</summary>
    static BitmapTextParams make_default()
    {
        return BitmapTextParams{};
    }

    /// <summary>ColorReplace: Direct RGB color - what you specify is what you get Use this for bitmap fonts where you want a
    /// specific output color.</summary>
    /// <tags>exact colour, rgb</tags>
    static BitmapTextParams color_replace(int16_t r, int16_t g, int16_t b)
    {
        BitmapTextParams p;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_color_replace = true;
        return p;
    }

    static BitmapTextParams color_replace_with_shadow(int16_t r, int16_t g, int16_t b)
    {
        BitmapTextParams p;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_shadow = true;
        p.m_color_replace = true;
        return p;
    }

    static BitmapTextParams color_replace_with_alpha(int16_t r, int16_t g, int16_t b, float a)
    {
        BitmapTextParams p;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_alpha = a;
        p.m_color_replace = true;
        return p;
    }

    /// <summary>Tinted: Offset-based tinting (legacy system using gray base).</summary>
    /// <tags>legacy tint, gray base</tags>
    /// <remarks>Values are offsets from base gray (96): final = 96 + tint.</remarks>
    static BitmapTextParams tinted(int16_t r, int16_t g, int16_t b)
    {
        BitmapTextParams p;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_color_replace = false;
        return p;
    }

    static BitmapTextParams with_shadow()
    {
        BitmapTextParams p;
        p.m_shadow = true;
        return p;
    }

    static BitmapTextParams tinted_with_alpha(int16_t r, int16_t g, int16_t b, float a)
    {
        BitmapTextParams p;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_alpha = a;
        return p;
    }

    static BitmapTextParams tinted_with_shadow(int16_t r, int16_t g, int16_t b)
    {
        BitmapTextParams p;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_shadow = true;
        return p;
    }
};

class IBitmapFont
{
public:
    virtual ~IBitmapFont() = default;

    virtual int measure_text(std::string_view text) const = 0;
    virtual int get_char_width(char c) const = 0;

    virtual void draw_text(int x, int y, std::string_view text, const BitmapTextParams& params = BitmapTextParams::make_default()) = 0;
    virtual void draw_text_centered(int x1, int x2, int y, std::string_view text, const BitmapTextParams& params = BitmapTextParams::make_default()) = 0;
};

} // namespace hb::shared::text
