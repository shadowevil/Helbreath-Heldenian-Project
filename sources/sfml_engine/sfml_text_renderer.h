#pragma once

#include "text_renderer.h"
#include <SFML/Graphics/Font.hpp>
#include <SFML/Graphics/RenderTarget.hpp>
#include <SFML/Graphics/RenderStates.hpp>
#include <SFML/Graphics/Text.hpp>
#include <SFML/Graphics/Texture.hpp>
#include <SFML/Graphics/VertexArray.hpp>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

class SFMLRenderer;
// FreeType's handles, opaque here (sfml_text_renderer.cpp includes FreeType)
struct FT_LibraryRec_;
struct FT_FaceRec_;

namespace hb::shared::text {

class SFMLTextRenderer : public ITextRenderer
{
public:
    /// <summary>Text draws to the renderer's current target (world target or window), never a fixed one.</summary>
    explicit SFMLTextRenderer(SFMLRenderer* renderer);
    /// <summary>Drops the renderer's queued UI batch first: glyphs queued from this renderer's pages must not be drawn
    /// once the pages are freed (the release hook does not see them).</summary>
    ~SFMLTextRenderer() override;

    void set_byte_source(byte_source source) override;
    bool LoadFontFromFile(const char* fontPath) override;

    void SetFontSize(int size) override;
    bool IsFontLoaded() const override;

    /// <summary>Text measurement (fontSize: 0 = use default).</summary>
    /// <tags>text width, layout, font size</tags>
    TextMetrics measure_text(std::string_view text, int fontSize = 0,
                             font_weight::type weight = font_weight::regular) const override;
    /// <summary>The text at the size draw_at_output_resolution picks, in logical px.</summary>
    /// <tags>text width, ui scale, text fit</tags>
    int measure_drawn_width(std::string_view text, int fontSize = 0,
                            font_weight::type weight = font_weight::regular) const override;
    int get_fitting_char_count(std::string_view text, int maxWidth, int fontSize = 0,
                               font_weight::type weight = font_weight::regular) const override;
    int get_line_height(int fontSize = 0) const override;

    /// <summary>Drawing (fontSize: 0 = use default, nonzero = per-call override).</summary>
    void draw_text(int x, int y, std::string_view text, const hb::shared::render::Color& color,
                  int fontSize = 0, font_weight::type weight = font_weight::regular) override;
    void draw_text_aligned(int x, int y, int width, int height, std::string_view text, const hb::shared::render::Color& color,
                         Align alignment = Align::TopLeft, int fontSize = 0, font_weight::type weight = font_weight::regular,
                         bool solid_edge = false) override;
    void draw_text_offset(int x, int y, int dx, int dy, std::string_view text, const hb::shared::render::Color& color,
                          int fontSize = 0, font_weight::type weight = font_weight::regular) override;
    void draw_text_aligned_offset(int x, int y, int width, int height, int dx, int dy, std::string_view text,
                                  const hb::shared::render::Color& color, Align alignment = Align::TopLeft, int fontSize = 0,
                                  font_weight::type weight = font_weight::regular, bool solid_edge = false) override;

    int load_face(const char* path, bool smooth = true) override;
    ink_box measure_run(std::string_view text, const text_run& run) const override;
    ink_box measure_drawn_run(std::string_view text, const text_run& run) const override;
    ink_box measure_solid_run(std::string_view text, const text_run& run) const override;
    float drawn_cap_middle(const text_run& run) const override;
    int drawn_size(const text_run& run) const override;
    void draw_run(float x, float y, int dx, int dy, std::string_view text, const text_run& run,
                  const hb::shared::render::Color& color, hb::shared::render::BlendMode blend) override;
    hb::shared::render::ITexture* bake_run(std::string_view text, const text_run& run,
                                           const hb::shared::render::Color& color, int pad = 2) override;
    hb::shared::render::ITexture* bake_glow(std::string_view text, const text_run& run,
                                            const hb::shared::render::Color& color, int dilate, float blur) override;
    hb::shared::render::ITexture* bake_bevel(std::string_view text, const text_run& run, const text_bevel& bevel,
                                             bevel_layer::type layer, int pad = 2) override;

    int load_pixel_face(const char* path, int pixel_size) override;
    int measure_pixel_run(std::string_view text, const pixel_run& run) const override;
    ink_box measure_pixel_ink(std::string_view text, const pixel_run& run) const override;
    void draw_pixel_run(int x, float y, int dx, int dy, std::string_view text, const pixel_run& run,
                        const hb::shared::render::Color& color, hb::shared::render::BlendMode blend) override;

    /// <summary>Batching (no-op for SFML, no DC acquisition needed).</summary>
    void begin_batch() override;
    void end_batch() override;

    void set_text_timing(bool on) override;
    void set_font_hinting(bool on) override;
    text_stats get_text_stats() const override;

private:
    /// <summary>Times the outermost public call it is made in into text_stats::ms (HH-0618 profiler); a call made from
    /// another is in its time already, and nothing is timed while timing is off.</summary>
    /// <tags>profiler, text timing</tags>
    class timed_scope
    {
    public:
        explicit timed_scope(const SFMLTextRenderer& owner);
        ~timed_scope();
        timed_scope(const timed_scope&) = delete;
        timed_scope& operator=(const timed_scope&) = delete;

    private:
        const SFMLTextRenderer& m_owner;
        bool m_counted = false;   // it raised the depth (timing was on)
        bool m_outer = false;     // and was the outermost, so it times
        std::chrono::steady_clock::time_point m_start{};
    };
    bool m_timing = false;
    mutable int m_call_depth = 0;   // open timed_scopes while timing
    mutable text_stats m_text_stats;

    struct face
    {
        std::string path;
        bool smooth = true;
        std::unique_ptr<sf::Font> font;
        std::shared_ptr<const std::vector<std::uint8_t>> bytes;   // the font file, which font reads from for its life
        int bold = -1;   // its bold's face id, or -1
    };

    // Printable ASCII, the range a pixel face covers
    static constexpr char32_t pixel_first_char = U' ';
    static constexpr std::size_t pixel_glyph_count = 95;

    struct ft_library_release
    {
        void operator()(FT_LibraryRec_* library) const;
    };
    struct ft_face_release
    {
        void operator()(FT_FaceRec_* face) const;
    };

    /// <summary>A character's layout in a pixel face: the same at every size and either hinting (HH-0621).</summary>
    struct pixel_glyph
    {
        bool present = false;     // the face maps the character
        int advance = 0;          // logical px: the unhinted advance at the face's pixel size, rounded
    };

    /// <summary>A glyph's coverage in a strike's atlas.</summary>
    struct strike_glyph
    {
        sf::IntRect rect;         // in the atlas (empty for a glyph with no ink)
        sf::Vector2i offset;      // the bitmap's top-left from the pen position on the baseline, strike px
        sf::IntRect ink;          // its pixels at half coverage or more, rect px (empty when none)
    };

    /// <summary>A pixel face rasterised by FreeType at one pixel size, antialiased, hinted or not (HH-0621, d-143).</summary>
    /// <tags>pixel font, freetype, glyph atlas, hinting</tags>
    struct pixel_strike
    {
        sf::Texture atlas;        // white, alpha = coverage; drawn nearest, one texel per target pixel
        std::array<strike_glyph, pixel_glyph_count> glyphs;
    };

    struct pixel_face
    {
        std::string path;
        int pixel_size = 16;
        std::unique_ptr<sf::Font> font;   // fitted_size's cap measure for the scaled size
        std::shared_ptr<const std::vector<std::uint8_t>> bytes;   // the font file, which font and ft read from for their life
        std::unique_ptr<FT_FaceRec_, ft_face_release> ft;
        std::array<pixel_glyph, pixel_glyph_count> glyphs;
        // By pixel size: the face's own (1:1) and the output sizes the scaled UI draws at; all of the hinting in force
        mutable std::map<unsigned int, pixel_strike> strikes;
    };

    /// <summary>The face for a pixel run's face id, or nullptr when it is not loaded.</summary>
    const pixel_face* pixel_face_at(int face_id) const;
    /// <summary>The face's strike at a pixel size under the hinting in force, rasterised on first use; nullptr when
    /// FreeType fails.</summary>
    const pixel_strike* strike_of(const pixel_face& face, unsigned int size) const;
    /// <summary>Rasterises every glyph of the face at a pixel size into a new strike; false when FreeType or the upload fails.</summary>
    static bool build_strike(const pixel_face& face, unsigned int size, bool hinted, pixel_strike& out);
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

    /// <summary>A text as it is drawn: its face and size, the output px between its letters, and the semi-bold's copy.</summary>
    struct glyph_style
    {
        const sf::Font* font = nullptr;
        unsigned int size = 0;
        float spacing = 0.0f;        // output px after every letter
        int copy = 0;                // output px from the text to its copy; 0: none
        float copy_alpha = 1.0f;     // the copy's share of the text's opacity
        bool strong = false;         // drawn from its strong page
        unsigned int smooth = 0;     // the size its smooth glyphs are rasterised at, or 0: hinted
    };
    /// <summary>The semi-bold's copy for a character size of the bundled face.</summary>
    struct semi_bold_copy
    {
        int offset = 1;
        float alpha = 1.0f;
    };

    /// <summary>The style that draws a run of a face at a scale (1: the layout).</summary>
    /// <tags>font weight, ui scale, fitted size</tags>
    glyph_style style_of(const sf::Font& face, const text_run& run, float scale) const;
    sf::Text make_text(const glyph_style& style, const sf::String& text) const;
    /// <summary>A text's ink in its own px, the semi-bold's copy included.</summary>
    static sf::FloatRect ink_of(const sf::Text& text, const glyph_style& style);
    // A smooth run's glyphs are rasterised this many times larger than drawn, and stand on that fraction of an output px
    static constexpr int smooth_factor = 8;
    // After a failed read or page upload the text is drawn plain for this long
    static constexpr std::chrono::seconds retry_after{5};
    /// <summary>A large glyph, in its own px: its box from the pen on the baseline, and its coverage.</summary>
    struct smooth_glyph
    {
        sf::IntRect box;
        int advance = 0;
        std::vector<std::uint8_t> coverage;
    };
    using smooth_glyphs = std::map<char32_t, smooth_glyph>;
    struct smooth_face
    {
        smooth_glyphs glyphs;
        std::chrono::steady_clock::time_point retry;   // no read before it
        bool layout = false;                           // measured at 1:1, so kept when the scale changes
    };
    /// <summary>The large glyphs of a font that hold a text's letters.</summary>
    /// <tags>antialiasing, box filter, subpixel text</tags>
    /// <remarks>Read from a font opened for it alone and closed again: sf::Font never frees the pages of a size. nullptr when they
    /// cannot be read (tried again later): the text is measured and drawn hinted.</remarks>
    const smooth_glyphs* smooth_glyphs_of(const glyph_style& style, const sf::String& text) const;
    /// <summary>One letter at one fraction of an output px, box-filtered.</summary>
    struct smooth_cell
    {
        sf::Vector2i at;     // its top left, output px from the whole px its pen is in, on the baseline
        sf::Vector2i size;
        sf::IntRect area;    // on the page, a clear pixel around it
        std::vector<std::uint8_t> coverage;
    };
    struct smooth_page
    {
        sf::Texture texture;
        std::map<std::pair<char32_t, int>, smooth_cell> cells;   // by letter and fraction (of smooth_factor)
        std::chrono::steady_clock::time_point retry;             // no upload before it
    };
    static smooth_cell filtered(const smooth_glyph& glyph, int fraction);
    /// <summary>A smooth text's glyphs as quads on its page, in output px from its origin, its pen starting start
    /// smooth_factor-ths of a px from it; nullptr when the page cannot be made.</summary>
    const smooth_page* smooth_quads(const glyph_style& style, const sf::String& text, int start, sf::VertexArray& quads) const;
    /// <summary>A smooth text's ink from its origin, in output px.</summary>
    static sf::FloatRect smooth_ink(const glyph_style& style, const sf::String& text, const smooth_glyphs& glyphs);
    /// <summary>The file a loaded font came from.</summary>
    const std::string& path_of(const sf::Font& font) const;
    /// <summary>The bytes a loaded font reads from.</summary>
    const std::shared_ptr<const std::vector<std::uint8_t>>& bytes_of(const sf::Font& font) const;
    /// <summary>Opens font from the byte source's bytes at path and returns them (keep them as long as font lives), or nullptr when
    /// the file is absent or not a font.</summary>
    /// <remarks>Throws std::runtime_error when no byte source is set.</remarks>
    std::shared_ptr<const std::vector<std::uint8_t>> open_font(sf::Font& font, std::string_view path) const;
    /// <summary>A text's ink from its origin, in its style's px.</summary>
    sf::FloatRect run_ink(const glyph_style& style, const sf::String& text) const;
    /// <summary>A style's glyphs, the semi-bold's copy in their coverage, their alpha through the strong curve.</summary>
    struct strong_page
    {
        sf::Texture texture;
        std::map<char32_t, sf::IntRect> glyphs;   // each with a clear pixel around it; empty after a failed upload
        std::chrono::steady_clock::time_point retry;   // no upload before it
    };
    /// <summary>The strong page that holds a text's letters.</summary>
    /// <tags>antialiasing, coverage curve, glyph page, semi-bold</tags>
    /// <remarks>Holds printable ASCII from the start; made again when a text brings another letter. nullptr when its texture
    /// cannot be made (tried again later) or nothing has ink: the text is drawn plain.</remarks>
    const strong_page* strong_page_of(const glyph_style& style, const sf::String& text) const;
    /// <summary>A text's glyphs as quads on its strong page, in the text's own px, every glyph on whole px.</summary>
    static sf::VertexArray strong_quads(const sf::String& text, const glyph_style& style, const strong_page& page);
    /// <summary>Loads the bold file of a font file that has one; the face id, or -1.</summary>
    int load_bold(std::string_view path);
    /// <summary>How far in from a glyph's sides its solid columns are, in px.</summary>
    struct solid_inset
    {
        int left = 0, right = 0;
    };
    const solid_inset& solid_inset_of(const sf::Font& font, unsigned int size, char32_t letter) const;
    /// <summary>The insets of a text's first and last glyphs.</summary>
    solid_inset solid_inset_of(const sf::Text& text, const glyph_style& style) const;
    /// <summary>The middle of the capitals below a text's origin, in its own px.</summary>
    float cap_middle_of(const glyph_style& style) const;
    /// <summary>The bold of a face; a face without one is its own.</summary>
    const sf::Font& bold_of(const sf::Font& face) const;
    /// <summary>Where the semi-bold's copy goes so that the stems are half way from regular to bold.</summary>
    /// <tags>semi-bold, stem width</tags>
    /// <remarks>Whole px, at least 1. Where 1 px already makes the bold's stems, the copy is as opaque as half way needs.</remarks>
    const semi_bold_copy& copy_of(const sf::Font& face, unsigned int size, unsigned int bold_size) const;
    /// <summary>An upright stem's width: the coverage across the "l" at the capitals' middle.</summary>
    static float stem_width(const sf::Font& font, unsigned int size);
    /// <summary>Drops what is kept per character size when the UI scale has changed, so a resized window leaves nothing behind.</summary>
    void drop_other_scales() const;
    /// <summary>The scale glyphs are rasterised at now: exactly 1 at 1:1 and in the world pass.</summary>
    float drawn_scale() const;

    /// <summary>(dx, dy), in logical px or (pixels) output pixels, as a logical shift of whole output pixels, added after the
    /// origin is snapped.</summary>
    /// <tags>pixel snapping, text shadow offset</tags>
    sf::Vector2f output_shift(int dx, int dy, bool pixels = false) const;

    bool LoadDefaultFont();

    /// <summary>Resolve font size for a draw/measure call.</summary>
    /// <remarks>0 = use m_font_size (default), nonzero = apply GDI-2 adjustment. sf::Font lazily caches glyph pages per
    /// character size internally.</remarks>
    unsigned int resolve_font_size(int fontSize) const;

    /// <summary>The character size to rasterise a logical size at for a UI scale: the integer size near logical * scale whose
    /// reference-line width, in logical units, best matches the logical size's; with match_caps, whose capitals do by the face's own proportion, the width only between equals.</summary>
    /// <tags>ui scale, crisp text, integer font size</tags>
    /// <remarks>Cached per font, size and scale (a session sees only a few scales).</remarks>
    unsigned int fitted_size(const sf::Font& font, unsigned int logical_size, float scale, bool match_caps = false) const;

    /// <summary>Draws a text with its origin at a logical position.</summary>
    /// <tags>crisp text, ui scale, output pixels, font weight</tags>
    /// <remarks>In screen space the glyphs are rasterised at the window's resolution and drawn at 1/scale on a whole-pixel
    /// origin, moved by shift; in the world pass, or at 1:1, on whole logical px.</remarks>
    void draw_styled(sf::RenderTarget& target, const glyph_style& style, const sf::String& text, float x, float y,
                     sf::Vector2f shift, sf::Color color, hb::shared::render::BlendMode blend) const;

    SFMLRenderer* m_renderer;     // Not owned
    sf::Font m_font;             // Owned font (client-loaded or default)
    std::string m_font_path;
    std::shared_ptr<const std::vector<std::uint8_t>> m_font_bytes;   // the bytes m_font reads from
    byte_source m_byte_source;
    int m_bold = -1;             // its bold's face id, or -1
    bool m_fontLoaded;
    unsigned int m_font_size;     // Default SFML character size (GDI-adjusted)
    std::vector<face> m_faces;    // load_face fonts; face id = index + 1
    std::unique_ptr<FT_LibraryRec_, ft_library_release> m_ft;   // before the faces, so it outlives their ft
    bool m_font_hinting = true;
    std::vector<std::unique_ptr<pixel_face>> m_pixel_faces;  // load_pixel_face fonts; face id = index + 1
    sf::VertexArray m_pixel_quads{sf::PrimitiveType::Triangles};  // draw_pixel_run's quads, reused per call
    mutable std::vector<sf::Vertex> m_text_glyphs;                 // draw_styled's sf::Text glyphs, reused per pass

    // fitted_size's cache: font, logical size, scale in thousandths, match_caps
    using fit_key = std::tuple<const sf::Font*, unsigned int, int, bool>;
    mutable std::map<fit_key, unsigned int> m_fitted_sizes;

    // copy_of's cache: face, size, the bold's size
    mutable std::map<std::tuple<const sf::Font*, unsigned int, unsigned int>, semi_bold_copy> m_copies;

    using letter_insets = std::map<char32_t, solid_inset>;
    mutable std::map<std::pair<const sf::Font*, unsigned int>, letter_insets> m_solid_insets;   // by font and size
    mutable std::map<std::tuple<const sf::Font*, unsigned int, int, float>, strong_page> m_strong_pages;   // by font, size, copy and its alpha

    // measure_drawn_width's cache, all at one scale
    static constexpr std::size_t max_drawn_widths = 4096;
    using drawn_widths = std::map<std::string, int, std::less<>>;
    mutable std::map<std::pair<unsigned int, font_weight::type>, drawn_widths> m_drawn_widths;   // by logical size and weight
    mutable std::map<std::pair<const sf::Font*, unsigned int>, smooth_face> m_smooth_faces;   // by font and large size
    mutable std::map<std::pair<const sf::Font*, unsigned int>, smooth_page> m_smooth_pages;
    mutable float m_cache_scale = 0.0f;   // the UI scale everything kept per character size is for
    mutable std::size_t m_drawn_width_count = 0;
    mutable float m_drawn_width_scale = 1.0f;
};

} // namespace hb::shared::text
