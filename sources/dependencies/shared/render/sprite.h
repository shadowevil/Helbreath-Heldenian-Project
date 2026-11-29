#pragma once

#include "sprite_types.h"
#include <cstdint>

namespace hb::shared::sprite {

class ISprite {
public:
    virtual ~ISprite() = default;

    //------------------------------------------------------------------
    // Core Drawing
    //------------------------------------------------------------------

    /// <summary>Primary draw method - renderer implements effect handling internally.</summary>
    /// <tags>sprite drawing, alpha effects, blend</tags>
    virtual void draw(int x, int y, int frame, const DrawParams& params = DrawParams{}) = 0;

    /// <summary>draw to a specific destination (e.g., background surface).</summary>
    /// <tags>legacy ddraw, background surface</tags>
    virtual void DrawToSurface(void* destSurface, int x, int y, int frame, const DrawParams& params = DrawParams{}) = 0;

    //------------------------------------------------------------------
    // Convenience draw Methods (call draw() with appropriate params)
    //------------------------------------------------------------------

    void DrawFast(int x, int y, int frame) {
        draw(x, y, frame, DrawParams::opaque());
    }

    void DrawFastNoColorKey(int x, int y, int frame) {
        draw(x, y, frame, DrawParams::no_color_key());
    }

    /// <summary>Partial width drawing (for progress bars, etc.).</summary>
    /// <tags>progress bar, partial draw, hp bar</tags>
    virtual void DrawWidth(int x, int y, int frame, int width, bool vertical = false) = 0;

    void DrawAlpha(int x, int y, int frame, float alpha) {
        draw(x, y, frame, DrawParams::alpha_blend(alpha));
    }

    void DrawAlpha70(int x, int y, int frame) {
        draw(x, y, frame, DrawParams::alpha_blend(AlphaPreset::Alpha70));
    }

    void DrawAlpha50(int x, int y, int frame) {
        draw(x, y, frame, DrawParams::alpha_blend(AlphaPreset::Alpha50));
    }

    void DrawAlpha25(int x, int y, int frame) {
        draw(x, y, frame, DrawParams::alpha_blend(AlphaPreset::Alpha25));
    }

    void DrawAlphaNoColorKey(int x, int y, int frame, float alpha) {
        DrawParams p = DrawParams::alpha_blend(alpha);
        p.m_use_color_key = false;
        draw(x, y, frame, p);
    }

    void DrawAlpha70NoColorKey(int x, int y, int frame) {
        DrawParams p = DrawParams::alpha_blend(AlphaPreset::Alpha70);
        p.m_use_color_key = false;
        draw(x, y, frame, p);
    }

    void DrawAlpha50NoColorKey(int x, int y, int frame) {
        DrawParams p = DrawParams::alpha_blend(AlphaPreset::Alpha50);
        p.m_use_color_key = false;
        draw(x, y, frame, p);
    }

    void DrawAlpha25NoColorKey(int x, int y, int frame) {
        DrawParams p = DrawParams::alpha_blend(AlphaPreset::Alpha25);
        p.m_use_color_key = false;
        draw(x, y, frame, p);
    }

    void DrawTinted(int x, int y, int frame, int16_t r, int16_t g, int16_t b) {
        draw(x, y, frame, DrawParams::tint(r, g, b));
    }

    void DrawTintedAlpha(int x, int y, int frame, int16_t r, int16_t g, int16_t b, float alpha) {
        draw(x, y, frame, DrawParams::tinted_alpha(r, g, b, alpha));
    }

    void DrawShadow(int x, int y, int frame) {
        draw(x, y, frame, DrawParams::shadow());
    }

    void DrawFade(int x, int y, int frame) {
        draw(x, y, frame, DrawParams::fade());
    }

    //------------------------------------------------------------------
    // Shifted Drawing (position offset)
    //------------------------------------------------------------------

    virtual void DrawShifted(int x, int y, int shiftX, int shiftY, int frame, const DrawParams& params = DrawParams{}) = 0;

    //------------------------------------------------------------------
    // Frame Information
    //------------------------------------------------------------------

    virtual int GetFrameCount() const = 0;
    virtual SpriteRect GetFrameRect(int frame) const = 0;
    virtual void GetBoundingRect(int x, int y, int frame, int& left, int& top, int& right, int& bottom) = 0;

    /// <summary>Calculate and store bounds for later retrieval (without drawing).</summary>
    /// <tags>picking, sprite bounds, cursor hover</tags>
    /// <remarks>Used for pre-checking collision before deciding how to draw.</remarks>
    virtual void CalculateBounds(int x, int y, int frame) = 0;

    /// <summary>get bounds from the last draw() or CalculateBounds() call Returns true if valid bounds exist (top != -1),
    /// false otherwise.</summary>
    /// <tags>picking, entity hit test, cursor target</tags>
    virtual bool GetLastDrawBounds(int& left, int& top, int& right, int& bottom) const = 0;

    virtual BoundRect GetBoundRect() const = 0;

    //------------------------------------------------------------------
    // Collision Detection
    //------------------------------------------------------------------

    virtual bool CheckCollision(int spriteX, int spriteY, int frame, int pointX, int pointY) = 0;

    //------------------------------------------------------------------
    // Resource Management
    //------------------------------------------------------------------

    virtual void Preload() = 0;
    virtual void Unload() = 0;
    virtual bool IsLoaded() const = 0;
    virtual void Restore() = 0;  // Restore after device loss (DDraw specific, no-op for modern)

    /// <summary>Check if sprite is currently in use (e.g., in a critical section during draw).</summary>
    /// <tags>sprite lifetime, thread safety</tags>
    virtual bool IsInUse() const = 0;

    /// <summary>get timestamp of last access (for cache eviction).</summary>
    /// <tags>sprite cache, eviction, lru</tags>
    virtual uint32_t GetLastAccessTime() const = 0;
};

} // namespace hb::shared::sprite
