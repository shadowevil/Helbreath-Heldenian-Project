// Wraps sf::Texture and sf::RenderTexture for rendering operations
// Supports two modes:
//   - Render target mode (default): off-screen rendering via sf::RenderTexture
//   - Image mode: loaded from file with mipmaps for display-only use

#pragma once

#include "texture.h"
#include <SFML/Graphics/Texture.hpp>
#include <SFML/Graphics/RenderTexture.hpp>
#include <cstdint>
#include <functional>

namespace sf { class Image; }

/// <summary>Straight-alpha bilinear sampling and mipmap generation blend the RGB of fully transparent texels into the visible
/// edge; sprite art keys those texels white or black, which draws as a light or dark fringe whenever the art is
/// scaled (HH-0203). Gives each alpha-0 texel within `rings` texels of a visible one the mean RGB of its visible or
/// already filled 8-neighbours, ring by ring. Alpha and visible texels are unchanged; rings = 0 changes nothing. One
/// ring covers bilinear sampling (bleed_bilinear_rings). Call before the image is uploaded or downsampled, and
/// multiply the rings by 2 for each halving that follows.</summary>
/// <tags>texture bleed, mipmaps, alpha fringe, black halo</tags>
void bleed_transparent_rgb(sf::Image& image, unsigned int rings);

constexpr unsigned int bleed_bilinear_rings = 1;

// Rings for a mipmapped texture. Mip level L averages 2^L x 2^L blocks and trilinear sampling also reads level
// L + 1, so a draw minified n times (level log2 n) reads texels up to 2n away from the art. 16 covers 8x
// minification. The UI scale is never below 1, so the client's draws stay within it (magic_numerals and the
// cursor 4x, map-kit paper/ink 1200 -> 300 4x, kits about 5x at most), except map-kit icons.png, drawn at up to
// about 14x: that sheet is safe only because its transparent texels are already keyed to the ink colour.
// Filling the whole image instead costs up to half a second per 2048x2048 sheet in a Debug build.
constexpr unsigned int bleed_mipmap_rings = 16;

class SFMLTexture : public hb::shared::render::ITexture
{
public:
    /// <summary>Render-target mode: creates both texture and render texture.</summary>
    SFMLTexture(uint16_t width, uint16_t height);

    /// <summary>Image mode: loaded from pre-existing image (display-only); smooth = bilinear with mipmaps, otherwise nearest
    /// without mipmaps.</summary>
    SFMLTexture(const sf::Image& image, bool smooth);

    virtual ~SFMLTexture();

    // ============== hb::shared::render::ITexture Implementation ==============
    uint16_t get_width() const override;
    uint16_t get_height() const override;

    /// <summary>Render-target operations (no-ops in image mode).</summary>
    /// <tags>minimap, off-screen rendering</tags>
    void begin_render() override;
    void end_render() override;
    void set_view(float origin_x, float origin_y, float width, float height) override;
    void reset_view() override;
    void* get_render_surface() override;
    void clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) override;
    void set_smooth(bool smooth) override;

    // ============== SFML-Specific Access ==============

    /// <summary>Get the texture to use for display (works for both modes).</summary>
    const sf::Texture& get_display_texture() const;

    /// <summary>Get the SFML render texture (for rendering operations — render-target mode only).</summary>
    sf::RenderTexture* GetRenderTexture() { return m_image_mode ? nullptr : &m_renderTexture; }

    bool is_image_mode() const { return m_image_mode; }

    /// <summary>Image mode: overwrites w x h RGBA pixels from (x, y); false when they do not fit or in render-target mode.</summary>
    /// <tags>texture upload, atlas page, sub-rect</tags>
    bool write_pixels(int x, int y, int w, int h, const std::uint8_t* rgba);

    /// <summary>Called with the display texture of every SFMLTexture as it is destroyed, before its storage goes, and
    /// before set_smooth changes its sampling: the renderer draws a batch still queued from it (SFMLRenderer's UI
    /// batch). One hook; an empty function clears it.</summary>
    /// <tags>texture lifetime, ui batch, release hook</tags>
    static void set_release_hook(std::function<void(const sf::Texture&)> hook);
    /// <summary>Runs the release hook for texture as it goes: an SFMLTexture's own, or a bare sf::Texture the batch can
    /// also read (a sprite sheet's, hb::shared::sprite::sfml_sheet).</summary>
    /// <tags>texture lifetime, ui batch, release hook</tags>
    static void release(const sf::Texture& texture);

private:
    sf::Texture m_texture;
    sf::RenderTexture m_renderTexture;

    uint16_t m_width;
    uint16_t m_height;
    bool m_image_mode;
};
