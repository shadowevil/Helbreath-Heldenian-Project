#pragma once

#include "text_renderer.h"
#include <SFML/Graphics/Font.hpp>
#include <SFML/Graphics/RenderTarget.hpp>
#include <SFML/Graphics/RenderStates.hpp>
#include <SFML/Graphics/Text.hpp>
#include <SFML/Graphics/Texture.hpp>
#include <SFML/Graphics/VertexArray.hpp>
#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

class SFMLRenderer;

namespace hb::shared::text {

class SFMLTextRenderer : public ITextRenderer
{
public:
    /// <summary>Text draws to the renderer's current target (world target or window), never a fixed one.</summary>
    explicit SFMLTextRenderer(SFMLRenderer* renderer);
    ~SFMLTextRenderer() override = default;

    bool LoadFontFromFile(const char* fontPath) override;

    void SetFontSize(int size) override;
    bool IsFontLoaded() const override;

    /// <summary>Text measurement (fontSize: 0 = use default).</summary>
    /// <tags>text width, layout, font size</tags>
    TextMetrics measure_text(std::string_view text, int fontSize = 0) const override;
    /// <summary>The text at the size draw_at_output_resolution picks, in logical px.</summary>
    /// <tags>text width, ui scale, text fit</tags>
    int measure_drawn_width(std::string_view text, int fontSize = 0) const override;
    int get_fitting_char_count(std::string_view text, int maxWidth, int fontSize = 0) const override;
    int get_line_height(int fontSize = 0) const override;

    /// <summary>Drawing (fontSize: 0 = use default, nonzero = per-call override).</summary>
    void draw_text(int x, int y, std::string_view text, const hb::shared::render::Color& color,
                  int fontSize = 0, bool bold = false) override;
    void draw_text_aligned(int x, int y, int width, int height, std::string_view text, const hb::shared::render::Color& color,
                         Align alignment = Align::TopLeft, int fontSize = 0, bool bold = false) override;
    void draw_text_offset(int x, int y, int dx, int dy, std::string_view text, const hb::shared::render::Color& color,
                          int fontSize = 0, bool bold = false) override;
    void draw_text_aligned_offset(int x, int y, int width, int height, int dx, int dy, std::string_view text,
                                  const hb::shared::render::Color& color, Align alignment = Align::TopLeft,
                                  int fontSize = 0, bool bold = false) override;

    int load_face(const char* path, bool smooth = true) override;
    ink_box measure_run(std::string_view text, const text_run& run) const override;
    void draw_run(float x, float y, int dx, int dy, std::string_view text, const text_run& run,
                  const hb::shared::render::Color& color, hb::shared::render::BlendMode blend) override;
    hb::shared::render::ITexture* bake_run(std::string_view text, const text_run& run,
                                           const hb::shared::render::Color& color, int pad = 2) override;
    hb::shared::render::ITexture* bake_glow(std::string_view text, const text_run& run,
                                            const hb::shared::render::Color& color, int dilate, float blur) override;

    int load_pixel_face(const char* path, int pixel_size) override;
    int measure_pixel_run(std::string_view text, const pixel_run& run) const override;
    ink_box measure_pixel_ink(std::string_view text, const pixel_run& run) const override;
    void draw_pixel_run(int x, float y, int dx, int dy, std::string_view text, const pixel_run& run,
                        const hb::shared::render::Color& color, hb::shared::render::BlendMode blend) override;

    /// <summary>Batching (no-op for SFML, no DC acquisition needed).</summary>
    void begin_batch() override;
    void end_batch() override;

private:
    struct face
    {
        std::string path;
        bool smooth = true;
        std::unique_ptr<sf::Font> font;
    };

    // Printable ASCII, the range a pixel face covers
    static constexpr char32_t pixel_first_char = U' ';
    static constexpr std::size_t pixel_glyph_count = 95;

    struct pixel_glyph
    {
        bool present = false;     // the face maps the character
        int advance = 0;          // logical px
        sf::IntRect mask;         // the 1:1 mask in the face's atlas (empty for a glyph with no ink)
        sf::Vector2i offset;      // the mask's top-left from the pen position on the baseline, logical px
        sf::IntRect ink;          // the mask's inked pixels (its edge rows and columns can be empty), mask px
    };

    struct pixel_face
    {
        std::string path;
        int pixel_size = 16;
        std::unique_ptr<sf::Font> font;   // scaled draws, nearest sampled
        sf::Texture atlas;                // 1:1 masks: white, alpha 0 or 255
        std::array<pixel_glyph, pixel_glyph_count> glyphs;
    };

    /// <summary>The face for a pixel run's face id, or nullptr when it is not loaded.</summary>
    const pixel_face* pixel_face_at(int face_id) const;
    /// <summary>The glyph for a byte, or nullptr for a space, a byte outside ' '..'~' or a character the face lacks.</summary>
    static const pixel_glyph* pixel_glyph_for(const pixel_face& face, char c);
    /// <summary>Lay out a pixel run: visit(c, glyph, pen) for each glyph at its pen position (logical px from the run's
    /// start); a space or anything without a glyph advances run.space_advance.</summary>
    /// <tags>pixel font, layout, pen position</tags>
    /// <remarks>Returns the run's width.</remarks>
    template <typename Visit>
    static int for_each_pixel_glyph(const pixel_face& face, std::string_view text, const pixel_run& run, Visit visit);

    /// <summary>The font for a run's face id, or nullptr when it is not loaded.</summary>
    const sf::Font* face_font(int face_id) const;

    /// <summary>A run laid out at its logical pixel size, tracking applied.</summary>
    /// <tags>letter spacing, ttf run</tags>
    sf::Text make_run(const sf::Font& font, const sf::String& text, const text_run& run) const;

    /// <summary>(dx, dy) logical px as a logical shift of whole output pixels, added after the origin is snapped.</summary>
    /// <tags>pixel snapping, text shadow offset</tags>
    sf::Vector2f output_shift(int dx, int dy) const;

    bool LoadDefaultFont();

    /// <summary>Resolve font size for a draw/measure call.</summary>
    /// <remarks>0 = use m_font_size (default), nonzero = apply GDI-2 adjustment. sf::Font lazily caches glyph pages per
    /// character size internally.</remarks>
    unsigned int resolve_font_size(int fontSize) const;

    /// <summary>The character size to rasterise a logical size at for a UI scale: the integer size near logical * scale whose
    /// reference-line width, in logical units, best matches the logical size's.</summary>
    /// <tags>ui scale, crisp text, integer font size</tags>
    /// <remarks>Cached per font, size and scale (a session sees only a few scales).</remarks>
    unsigned int fitted_size(const sf::Font& font, unsigned int logical_size, float scale) const;

    /// <summary>Draw text laid out at logical size with its origin at a logical position.</summary>
    /// <tags>crisp text, ui scale, output pixels</tags>
    /// <remarks>In screen space it is rasterised at the window's resolution (fitted_size, drawn at 1/scale on a whole-pixel
    /// origin); in the world pass, or at 1:1, it draws exactly as given.</remarks>
    void draw_at_output_resolution(sf::RenderTarget& target, sf::Text& text, unsigned int logical_size,
                                   float x, float y, const sf::RenderStates& states = sf::RenderStates::Default,
                                   sf::Vector2f subpixel = {}) const;
    /// <summary>A bundled-font draw: draw_at_output_resolution twice, the second copy bundled_bold_dx to the right.</summary>
    /// <tags>bundled font, faux bold</tags>
    void draw_bundled(sf::RenderTarget& target, sf::Text& text, unsigned int logical_size, float x, float y,
                      sf::Vector2f shift) const;

    SFMLRenderer* m_renderer;     // Not owned
    sf::Font m_font;             // Owned font (client-loaded or default)
    bool m_fontLoaded;
    unsigned int m_font_size;     // Default SFML character size (GDI-adjusted)
    std::vector<face> m_faces;    // load_face fonts; face id = index + 1
    std::vector<std::unique_ptr<pixel_face>> m_pixel_faces;  // load_pixel_face fonts; face id = index + 1
    sf::VertexArray m_pixel_quads{sf::PrimitiveType::Triangles};  // draw_pixel_run's quads, reused per call

    // fitted_size's cache: font, logical size, scale in thousandths
    using fit_key = std::tuple<const sf::Font*, unsigned int, int>;
    mutable std::map<fit_key, unsigned int> m_fitted_sizes;

    // measure_drawn_width's cache, all at one scale
    static constexpr std::size_t max_drawn_widths = 4096;
    using drawn_widths = std::map<std::string, int, std::less<>>;
    mutable std::map<unsigned int, drawn_widths> m_drawn_widths;   // by logical size
    mutable std::size_t m_drawn_width_count = 0;
    mutable float m_drawn_width_scale = 1.0f;
};

} // namespace hb::shared::text
