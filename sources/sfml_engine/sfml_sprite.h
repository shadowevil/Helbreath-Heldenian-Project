// Handles sprite rendering using SFML textures with support for
// alpha blending, tinting, shadows, and other effects

#pragma once

#include "sprite.h"
#include "sprite_types.h"
#include "sfml_sheet_cache.h"
#include <SFML/Graphics/Image.hpp>
#include <SFML/Graphics/Texture.hpp>
#include <SFML/Graphics/RenderTarget.hpp>
#include <SFML/Graphics/RenderTexture.hpp>
#include <SFML/Graphics/Vertex.hpp>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>
#include <cstdint>

class SFMLRenderer;

class SFMLSprite : public hb::shared::sprite::ISprite
{
public:
    // Construction from pre-loaded metadata (no file I/O, no image data); the texture is
    // loaded from image_path on first draw, and an empty image_path is an empty sprite.
    // frames are in image pixels; art_scale > 1 marks a high-resolution sheet (image pixels per logical
    // pixel): frame rects and pivots are reported divided by it, and frames draw at that logical size
    // with smooth, mipmapped sampling.
    // With sheets set, image_path is a spritesheet entry read through that cache, and the texture is shared
    // with every other sprite of the entry (the cache must outlive the sprite, as the factory does).
    SFMLSprite(SFMLRenderer* renderer, const std::vector<hb::shared::sprite::SpriteRect>& frames,
               const std::string& image_path, bool alphaEffect = true, int art_scale = 1,
               hb::shared::sprite::sfml_sheet_cache* sheets = nullptr);

    virtual ~SFMLSprite();

    /// <summary>A copy would count its loaded image into the resident totals twice and release it twice.</summary>
    SFMLSprite(const SFMLSprite&) = delete;
    SFMLSprite& operator=(const SFMLSprite&) = delete;

    //------------------------------------------------------------------
    // ISprite Implementation
    //------------------------------------------------------------------

    void draw(int x, int y, int frame, const hb::shared::sprite::DrawParams& params = hb::shared::sprite::DrawParams{}) override;
    void DrawToSurface(void* destSurface, int x, int y, int frame, const hb::shared::sprite::DrawParams& params = hb::shared::sprite::DrawParams{}) override;
    void DrawWidth(int x, int y, int frame, int width, bool vertical = false) override;
    void DrawShifted(int x, int y, int shiftX, int shiftY, int frame, const hb::shared::sprite::DrawParams& params = hb::shared::sprite::DrawParams{}) override;

    int GetFrameCount() const override;
    hb::shared::sprite::SpriteRect GetFrameRect(int frame) const override;
    void GetBoundingRect(int x, int y, int frame, int& left, int& top, int& right, int& bottom) override;
    void CalculateBounds(int x, int y, int frame) override;
    bool GetLastDrawBounds(int& left, int& top, int& right, int& bottom) const override;
    hb::shared::sprite::BoundRect GetBoundRect() const override;

    bool CheckCollision(int spriteX, int spriteY, int frame, int pointX, int pointY) override;

    /// <summary>Resource management — Unload() releases GPU texture and collision image but keeps frame metadata and image
    /// path for lazy reload on next draw. A shared sheet is freed when the last of its loaded sprites unloads.</summary>
    /// <tags>texture unloading, gpu memory, lazy load</tags>
    void Preload() override;
    void Unload() override;
    bool IsLoaded() const override;
    void Restore() override;
    bool IsInUse() const override;
    uint32_t GetLastAccessTime() const override;

    //------------------------------------------------------------------
    // SFML-Specific Methods
    //------------------------------------------------------------------

    /// <summary>The texture, loaded on first use; nullptr when there is nothing to draw (no image, a failed load).</summary>
    /// <tags>tile batch, texture, lazy load</tags>
    const sf::Texture* loaded_texture();

    // Tile batch (SFMLRenderer::draw_tile): writes tile_vertex_count vertices (two triangles, logical units, texture
    // coordinates in image pixels) for frame at (x, y), pivot applied, in the colour a plain draw() gets (white, or
    // the night darkening). Loads the texture on first use and stamps the access time and bounds like draw(). False,
    // writing nothing, when there is nothing to draw: no image, a failed load or a frame out of range.
    static constexpr std::size_t tile_vertex_count = 6;
    bool tile_vertices(int x, int y, int frame, sf::Vertex* out);

    /// <summary>Bytes held by every loaded sprite: textures with mipmaps, and collision images (IRenderer::
    /// get_resident_gpu_bytes / get_resident_cpu_bytes).</summary>
    /// <tags>vram, memory stats, debug overlay</tags>
    /// <remarks>Process-wide totals rather than the renderer's, so a sprite outliving the renderer never reaches it.</remarks>
    static uint64_t resident_gpu_bytes() { return hb::shared::sprite::sfml_sheet::resident_gpu_bytes(); }
    static uint64_t resident_cpu_bytes() { return hb::shared::sprite::sfml_sheet::resident_cpu_bytes(); }

    void set_ambient_light_level(char level);
    char get_ambient_light_level() const { return m_ambient_light_level; }
    bool HasAlphaEffect() const { return m_alphaEffect; }

private:
    //------------------------------------------------------------------
    // Internal Methods
    //------------------------------------------------------------------

    /// <summary>Read the image file (or acquire the shared sheet) for the texture and collision image; called lazily on first
    /// use and again after Unload().</summary>
    /// <tags>lazy load, texture upload, hit mask</tags>
    bool load_texture();

    /// <summary>draw implementation; placement moves the drawn frame by a fraction of a logical pixel (the world pass's draw
    /// offset, IRenderer::set_world_draw_offset), leaving the bounds on the whole pixels given.</summary>
    /// <tags>sub-pixel camera, sprite draw offset</tags>
    void DrawInternal(sf::RenderTarget* target, int x, int y, int frame, const hb::shared::sprite::DrawParams& params,
                      sf::Vector2f placement = {});

    /// <summary>A frame's rect in image pixels (the stored rect; the logical one at art scale 1).</summary>
    /// <tags>art scale, high resolution, frame rect</tags>
    const hb::shared::sprite::SpriteRect& art_rect(int frame) const
    {
        return m_art_frames.empty() ? m_frames[frame] : m_art_frames[frame];
    }

    void ApplyAmbientLightLevel();

    //------------------------------------------------------------------
    // Member Variables
    //------------------------------------------------------------------

    SFMLRenderer* m_renderer;

    // Image file, or spritesheet entry when m_sheets is set (for lazy loading); empty for an empty sprite
    std::string m_image_path;
    hb::shared::sprite::sfml_sheet_cache* m_sheets;

    // Frame data from the asset manifest, in logical pixels (what GetFrameRect reports). With art_scale > 1
    // only width, height and pivots are meaningful; x/y are floored and never sampled (m_art_frames is)
    std::vector<hb::shared::sprite::SpriteRect> m_frames;

    // High-resolution sheet: image pixels per logical pixel, and the frames as stored, in image
    // pixels (empty at art scale 1, where m_frames is already in image pixels)
    int m_art_scale;
    std::vector<hb::shared::sprite::SpriteRect> m_art_frames;

    uint16_t m_bitmapWidth;
    uint16_t m_bitmapHeight;

    // Texture and collision image while loaded: this sprite's own, or the sheet it shares with the entry's other sprites
    std::shared_ptr<hb::shared::sprite::sfml_sheet> m_sheet;
    bool m_textureLoaded;
    bool m_load_failed;  // Image unreadable: logged once, not retried until Unload() (image files) or Restore() (both)

    bool m_alphaEffect;
    char m_ambient_light_level;

    bool m_inUse;
    hb::shared::sprite::BoundRect m_boundRect;
    uint32_t m_lastAccessTime;
};
