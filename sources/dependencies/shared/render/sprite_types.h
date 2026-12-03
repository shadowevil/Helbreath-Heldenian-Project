// sprite_types.h: Shared sprite types for renderer abstraction

#pragma once

#include <cstdint>

namespace hb::shared::sprite {

/// <summary>Frame rectangle of a sprite sheet, read from the archive entry's frame table.</summary>
/// <tags>sprite frames, manifest, pivot</tags>
struct SpriteRect {
    uint16_t x;
    uint16_t y;
    uint16_t width;
    uint16_t height;
    int16_t pivotX;
    int16_t pivotY;
};

/// <summary>Bounding rectangle from last draw operation Used for hit testing and collision detection.</summary>
/// <tags>hit testing, collision, hover bounds</tags>
struct BoundRect {
    int left = 0;
    int top = -1;  // -1 indicates invalid/not drawn
    int right = 0;
    int bottom = 0;

    bool IsValid() const { return top != -1; }
};

/// <summary>Alpha blend presets matching legacy transparency levels.</summary>
/// <tags>transparency, alpha levels, legacy ddraw</tags>
enum class AlphaPreset {
    Opaque = 100,   // No transparency
    Alpha70 = 70,   // 70% opacity
    Alpha50 = 50,   // 50% opacity
    Alpha25 = 25    // 25% opacity
};

/// <summary>Blend modes for sprite rendering.</summary>
/// <tags>additive blend, multiply, transparency</tags>
enum class BlendMode {
    Alpha,          // Standard alpha blending: result = src * alpha + dst * (1-alpha)
    Additive,       // Additive blending: result = src + dst (for light effects)
    AdditiveOffset, // Additive blend with per-pixel color offset (DDraw PutTransSpriteRGB)
    Average,        // 50/50 averaging: result = (src + dst) / 2 (original PutTransSprite2)
    Multiply,       // Multiply blending: result = src * dst (DDraw PutDarkSprite, for dark fog/shadow)
    Subtract        // Subtractive blending: result = dst - src (DDraw PutRevTransSprite, for dark smoke)
};

/// <summary>Drawing parameters for sprite rendering.</summary>
/// <tags>draw options, tint, alpha, blend</tags>
struct DrawParams {
    // Alpha/transparency (0.0 = invisible, 1.0 = opaque)
    float m_alpha = 1.0f;

    // Color tint offset (-255 to +255 for each channel)
    int16_t m_tint_r = 0;
    int16_t m_tint_g = 0;
    int16_t m_tint_b = 0;
    bool m_has_tint = false;

    // Rendering flags
    bool m_use_color_key = true;    // false = NoColorKey variants
    bool m_shadow = false;      // Shadow projection effect
    bool m_reverse = false;     // Reverse blend effect
    bool m_fade = false;        // Fade effect
    bool m_additive = false;    // Deprecated: use blendMode instead
    bool m_nearest_filter = false; // Force nearest-neighbor filtering (no bilinear smoothing)
    bool m_ignore_pivot = false;   // Draw at exact position, ignoring the sprite's baked-in pivot offset
    BlendMode m_blend_mode = BlendMode::Alpha;  // Blend mode for rendering

    /// <summary>Static factory methods for common configurations.</summary>
    static DrawParams opaque() {
        return {};
    }

    static DrawParams alpha_blend(float a) {
        DrawParams p;
        p.m_alpha = a;
        return p;
    }

    static DrawParams alpha_blend(AlphaPreset preset) {
        DrawParams p;
        p.m_alpha = static_cast<float>(preset) / 100.0f;
        return p;
    }

    static DrawParams tint(int16_t r, int16_t g, int16_t b) {
        DrawParams p;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_has_tint = true;
        return p;
    }

    static DrawParams tinted_alpha(int16_t r, int16_t g, int16_t b, float a) {
        DrawParams p;
        p.m_alpha = a;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_has_tint = true;
        return p;
    }

    static DrawParams shadow() {
        DrawParams p;
        p.m_shadow = true;
        return p;
    }

    static DrawParams no_color_key() {
        DrawParams p;
        p.m_use_color_key = false;
        return p;
    }

    static DrawParams fade() {
        DrawParams p;
        p.m_fade = true;
        return p;
    }

    static DrawParams additive(float a = 1.0f) {
        DrawParams p;
        p.m_alpha = a;
        p.m_blend_mode = BlendMode::Additive;
        return p;
    }

    /// <summary>Additive without color key - matches original PutTransSprite_NoColorKey Black pixels naturally become
    /// transparent through additive blending (adding 0 = no change).</summary>
    /// <tags>legacy ddraw, additive blend, glow, black key</tags>
    static DrawParams additive_no_color_key(float a = 1.0f) {
        DrawParams p;
        p.m_alpha = a;
        p.m_use_color_key = false;
        p.m_blend_mode = BlendMode::Additive;
        return p;
    }

    /// <summary>Additive with tint offset and no color key - matches original PutTransSpriteRGB Applies RGB offset to source
    /// channels before additive blending.</summary>
    /// <tags>legacy ddraw, tint, rgb offset</tags>
    static DrawParams additive_tinted(int16_t r, int16_t g, int16_t b) {
        DrawParams p;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_use_color_key = false;
        p.m_blend_mode = BlendMode::AdditiveOffset;
        p.m_has_tint = true;
        return p;
    }

    /// <summary>Additive with color boost for light effects - multiplies sprite by bright color before adding.</summary>
    /// <tags>light effects, glow, bright color</tags>
    static DrawParams additive_colored(int16_t r, int16_t g, int16_t b, float a = 1.0f) {
        DrawParams p;
        p.m_alpha = a;
        p.m_tint_r = r;
        p.m_tint_g = g;
        p.m_tint_b = b;
        p.m_blend_mode = BlendMode::Additive;
        p.m_has_tint = true;
        return p;
    }

    /// <summary>50/50 averaging blend: result = (src + dst) / 2 Makes sprites semi-transparent by blending equally with
    /// background.</summary>
    /// <tags>transparency, 50% blend, ghost</tags>
    static DrawParams average() {
        DrawParams p;
        p.m_blend_mode = BlendMode::Average;
        return p;
    }

    /// <summary>Multiply blend: result = src * dst (darkening effect).</summary>
    /// <tags>darkening, shadow, blend</tags>
    /// <remarks>Dark sprite pixels darken the background, white pixels preserve it Used for dark fog, shadows, and ground
    /// darkening effects (DDraw PutDarkSprite)</remarks>
    static DrawParams multiply(float a = 1.0f) {
        DrawParams p;
        p.m_alpha = a;
        p.m_blend_mode = BlendMode::Multiply;
        return p;
    }

    /// <summary>Subtractive blend: result = dst - src * alpha, clamped at black.</summary>
    /// <tags>darkening, smoke, blend, legacy ddraw</tags>
    /// <remarks>Bright sprite pixels darken the background most, black pixels leave it as it is: the original
    /// PutRevTransSprite, which draws the meteor trail and Crusade smoke as dark clouds.</remarks>
    static DrawParams subtract(float a = 1.0f) {
        DrawParams p;
        p.m_alpha = a;
        p.m_blend_mode = BlendMode::Subtract;
        return p;
    }
};

} // namespace hb::shared::sprite
