#pragma once

#include <cstdint>
#include <string_view>
#include "primitive_types.h"

namespace hb::shared::render {
class ITexture;
}

namespace hb::shared::text {

// The UI text face: Wine's Tahoma replacement (LGPL 2.1, licence beside it), drawn with a faux bold of
// bundled_bold_dx: the weight of the panel kit's Tahoma recipes (d-050). No system font is ever used.
constexpr const char* bundled_font_path = "fonts/wine_tahoma.ttf";
// The faux bold: every draw of the bundled font is repeated this many logical px to the right, blended
// between pixels (the kit recipes' bold_dx)
constexpr float bundled_bold_dx = 0.5f;

// ============== Basic Types ==============

struct TextMetrics
{
    int width;
    int height;
};

/// <summary>Text alignment flags (combine horizontal and vertical with bitwise OR).</summary>
/// <tags>text alignment, flags</tags>
enum Align : uint8_t
{
    // Horizontal (bits 0-1)
    Left    = 0x00,
    HCenter = 0x01,
    Right   = 0x02,

    // Vertical (bits 2-3)
    Top     = 0x00,
    VCenter = 0x04,
    Bottom  = 0x08,

    // Common combinations
    TopLeft      = Top | Left,
    TopCenter    = Top | HCenter,
    TopRight     = Top | Right,
    MiddleLeft   = VCenter | Left,
    Center       = VCenter | HCenter,
    MiddleRight  = VCenter | Right,
    BottomLeft   = Bottom | Left,
    BottomCenter = Bottom | HCenter,
    BottomRight  = Bottom | Right,

    // Masks for extracting components
    HMask = 0x03,
    VMask = 0x0C
};

/// <summary>A styled TTF run (panel kit labels): an exact pixel size in a loaded face, with extra space after every letter.</summary>
/// <tags>ttf label, panel kit, letter spacing</tags>
/// <remarks>Unlike fontSize below, pixel_size gets no GDI adjustment.</remarks>
struct text_run
{
    int face = 0;             // 0 = the bundled font, otherwise an id from load_face
    int pixel_size = 12;      // FreeType pixel size (PIL's truetype size)
    float tracking = 0.0f;    // extra logical px after every letter
};

/// <summary>A pixel-face run: a TTF traced from a bitmap font, laid out on whole logical pixels exactly as that bitmap font
/// was.</summary>
/// <tags>pixel font, bitmap font recreation, whole pixels</tags>
/// <remarks>Every printable glyph advances by its font advance (whole px at the face's pixel size); a space, a byte outside '
/// '..'~' and a missing glyph advance space_advance and draw nothing. The glyph origin sits baseline px below the
/// draw position (the bitmap's top-left).</remarks>
struct pixel_run
{
    int face = -1;            // an id from load_pixel_face
    int baseline = 0;         // logical px from the draw position down to the baseline
    int space_advance = 0;    // logical px for a space and for anything with no glyph
};

/// <summary>Ink box of a run in logical units, relative to the origin draw_run takes.</summary>
/// <tags>text bounds, ink box, centring, layout</tags>
struct ink_box
{
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

/// <summary>The text renderer behind text_lib.</summary>
/// <tags>text renderer, NUL contract</tags>
/// <remarks>Every text parameter here, in IRenderer and in IBitmapFont is drawn whole: a NUL in it is not an end (text_lib cuts its
/// text at the first NUL before it calls these, a direct caller passes none).</remarks>
class ITextRenderer
{
public:
    virtual ~ITextRenderer() = default;

    /// <summary>Font loading - client calls these to set up fonts Returns true on success.</summary>
    /// <tags>font loading, ttf, startup</tags>
    /// <remarks>The engine loads bundled_font_path itself at construction.</remarks>
    virtual bool LoadFontFromFile(const char* fontPath) = 0;

    virtual void SetFontSize(int size) = 0;

    /// <summary>Check if a font is loaded (either client-provided or default).</summary>
    /// <tags>font loading, fallback</tags>
    virtual bool IsFontLoaded() const = 0;

    /// <summary>fontSize: 0 = use default, nonzero = override for this call only.</summary>
    /// <tags>text width, measure, layout, font size</tags>
    virtual TextMetrics measure_text(std::string_view text, int fontSize = 0) const = 0;
    /// <summary>The width in logical px that a draw now gives the text: at a scaled UI the glyphs are another size's, whose
    /// width differs from line to line (some are over 10% wider than measure_text's), rounded up; at 1:1 measure_text's.
    /// 0 for an empty text.</summary>
    /// <tags>text width, ui scale, text fit</tags>
    /// <remarks>For deciding whether a text fits. Layout stays measure_text's (d-050). Neither counts the faux bold or a shadow.</remarks>
    virtual int measure_drawn_width(std::string_view text, int fontSize = 0) const
    {
        return text.empty() ? 0 : measure_text(text, fontSize).width;
    }
    virtual int get_fitting_char_count(std::string_view text, int maxWidth, int fontSize = 0) const = 0;
    virtual int get_line_height(int fontSize = 0) const = 0;

    /// <summary>fontSize: 0 = use default, nonzero = override for this call only. sf::Font lazily caches glyph pages per
    /// character size, so per-call size is free. bold is ignored: every draw already carries the faux bold
    /// (bundled_bold_dx).</summary>
    /// <tags>text drawing, font size, glyph cache</tags>
    /// <remarks>Scaled text is rasterised at the window's resolution, never scaled as an image: the character size is the one
    /// whose width best matches the logical layout (d-050).</remarks>
    virtual void draw_text(int x, int y, std::string_view text, const hb::shared::render::Color& color,
                          int fontSize = 0, bool bold = false) = 0;
    virtual void draw_text_aligned(int x, int y, int width, int height, std::string_view text, const hb::shared::render::Color& color,
                                 Align alignment = Align::TopLeft, int fontSize = 0, bool bold = false) = 0;
    /// <summary>A shadow or highlight copy: the text placed as by draw_text / draw_text_aligned at (x, y), then moved (dx, dy)
    /// logical px as whole output pixels (round(d * ui scale)).</summary>
    /// <tags>text shadow, highlight, offset copy</tags>
    /// <remarks>At a fractional UI scale, x + 1 and x round to output pixels separately, so the copy would sit 1 px from its
    /// text on some lines and 2 on others.</remarks>
    virtual void draw_text_offset(int x, int y, int dx, int dy, std::string_view text, const hb::shared::render::Color& color,
                                  int fontSize = 0, bool bold = false)
    {
        draw_text(x + dx, y + dy, text, color, fontSize, bold);
    }
    virtual void draw_text_aligned_offset(int x, int y, int width, int height, int dx, int dy, std::string_view text,
                                          const hb::shared::render::Color& color, Align alignment = Align::TopLeft,
                                          int fontSize = 0, bool bold = false)
    {
        draw_text_aligned(x + dx, y + dy, width, height, text, color, alignment, fontSize, bold);
    }

    // Styled runs. load_face returns a face id >= 1 for a TTF file (the same id again for a path and
    // smooth already loaded), or -1 when it cannot be opened. smooth = the glyph texture samples
    // linearly (a fractional origin blends between pixels) rather than nearest; the bundled font is
    // always smooth, for its faux bold.
    virtual int load_face(const char* path, bool smooth = true) { (void)path; (void)smooth; return -1; }
    virtual ink_box measure_run(std::string_view text, const text_run& run) const { (void)text; (void)run; return {}; }
    /// <summary>The run with its origin at (x, y): the whole part snapped to an output pixel, the fractional part kept, so
    /// with a smooth face a +0.5 faux-bold copy blends between pixels. (dx, dy) moves a copy (a shadow or an emboss)
    /// by logical px from that snapped origin, as draw_text_offset does: a whole number of output pixels, round(d *
    /// scale), so every copy sits the same distance from the text at any UI scale. color.a is the opacity; additive
    /// adds the glyphs to the target.</summary>
    /// <tags>text sub-pixel, whole pixel snap, ttf run</tags>
    virtual void draw_run(float x, float y, int dx, int dy, std::string_view text, const text_run& run,
                          const hb::shared::render::Color& color,
                          hb::shared::render::BlendMode blend = hb::shared::render::BlendMode::Alpha)
    {
        (void)x; (void)y; (void)dx; (void)dy; (void)text; (void)run; (void)color; (void)blend;
    }
    /// <summary>The run rasterised once into a display texture, for art drawn like a sprite label: run.pixel_size is in
    /// texture pixels, the texture is the ink box plus pad pixels on every side, every pixel is color with the glyph
    /// coverage as alpha, sampled smooth with mipmaps. nullptr when the face or text is unusable; the caller owns the
    /// texture. text is UTF-8 here (unlike draw_text and the other runs, whose text is read as ANSI, so legacy
    /// server bytes keep working): a baked label can carry any glyph its face has, e.g. the copyright sign as
    /// "\xC2\xA9".</summary>
    /// <tags>text baking, label texture, sprite label</tags>
    virtual hb::shared::render::ITexture* bake_run(std::string_view text, const text_run& run,
                                                   const hb::shared::render::Color& color, int pad = 2)
    {
        (void)text; (void)run; (void)color; (void)pad;
        return nullptr;
    }
    /// <summary>A soft glow for a run: its glyph coverage dilated by dilate px (a square window), blurred with a Gaussian of
    /// sigma blur px, drawn as color (color.a is the glow's peak opacity) with that coverage as alpha.
    /// run.pixel_size, dilate and blur are in texture pixels. The texture is the ink box plus glow_pad(dilate, blur)
    /// pixels on every side, so it lines up with a bake_run of the same run at that pad. text is UTF-8, as for
    /// bake_run. nullptr when the face or text is unusable; the caller owns the texture.</summary>
    /// <tags>text glow, blur, dilate, labels</tags>
    virtual hb::shared::render::ITexture* bake_glow(std::string_view text, const text_run& run,
                                                    const hb::shared::render::Color& color, int dilate, float blur)
    {
        (void)text; (void)run; (void)color; (void)dilate; (void)blur;
        return nullptr;
    }
    static int glow_pad(int dilate, float blur)
    {
        return dilate + static_cast<int>(blur * 3.0f + 0.999f) + 1;
    }

    // Pixel faces (TTF recreations of bitmap fonts). load_pixel_face returns a face id >= 1 for a TTF whose
    // design grid is pixel_size px (the same id again for a path already loaded), or -1 when it cannot be
    // opened. At a 1:1 UI the glyphs are two-level masks (point-sampled from a large render, so the
    // renderer's hinting and antialiasing never reach them); scaled, they are rasterised at the output
    // resolution. Layout is in whole logical px either way (see pixel_run).
    virtual int load_pixel_face(const char* path, int pixel_size) { (void)path; (void)pixel_size; return -1; }
    /// <summary>Width of a pixel run in logical px (the sum of its advances).</summary>
    /// <tags>pixel font, text width, layout</tags>
    virtual int measure_pixel_run(std::string_view text, const pixel_run& run) const { (void)text; (void)run; return 0; }
    /// <summary>Ink box of a pixel run in logical px from its draw position (the union of its 1:1 glyph masks); empty (all
    /// zero) when nothing has ink.</summary>
    /// <tags>pixel font, text bounds, ink box</tags>
    virtual ink_box measure_pixel_ink(std::string_view text, const pixel_run& run) const { (void)text; (void)run; return {}; }
    /// <summary>The run at (x, y), moved (dx, dy) logical px as whole output pixels (as draw_text_offset). y may be
    /// fractional: scaled, it lands on the nearest output pixel; at 1:1 it is floored. color.a is the opacity;
    /// additive adds the glyphs to the target.</summary>
    /// <tags>pixel font, text shadow, draw offset</tags>
    virtual void draw_pixel_run(int x, float y, int dx, int dy, std::string_view text, const pixel_run& run,
                                const hb::shared::render::Color& color,
                                hb::shared::render::BlendMode blend = hb::shared::render::BlendMode::Alpha)
    {
        (void)x; (void)y; (void)dx; (void)dy; (void)text; (void)run; (void)color; (void)blend;
    }

    virtual void begin_batch() = 0;
    virtual void end_batch() = 0;
};

/// <summary>Global accessor - set by RendererFactory during initialization.</summary>
/// <tags>global accessor, startup order</tags>
ITextRenderer* GetTextRenderer();
void SetTextRenderer(ITextRenderer* renderer);

} // namespace hb::shared::text
