#include "sfml_text_renderer.h"
#include "sfml_renderer.h"
#include "sfml_texture.h"
#include "log.h"
#include "util/utf8.h"
#include <SFML/Graphics/Image.hpp>
#include <SFML/Graphics/RenderTexture.hpp>
#include <SFML/Graphics/Text.hpp>
#include <SFML/Graphics/VertexArray.hpp>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <array>
#include <chrono>
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::shared::text {

/// <summary>Decodes the UTF-8 text used by the game into SFML code points.</summary>
static sf::String utf8_string(std::string_view text)
{
    return sf::String::fromUtf8(text.begin(), text.end());
}

static ITextRenderer* s_pTextRenderer = nullptr;

ITextRenderer* GetTextRenderer()
{
    return s_pTextRenderer;
}

void SetTextRenderer(ITextRenderer* renderer)
{
    s_pTextRenderer = renderer;
}

SFMLTextRenderer::SFMLTextRenderer(SFMLRenderer* renderer)
    : m_renderer(renderer)
    , m_fontLoaded(false)
    , m_font_size(12)  // Default size to match GDI rendering
{
}

SFMLTextRenderer::~SFMLTextRenderer()
{
    // Renderer::Destroy deletes this before the renderer, which is still whole here
    if (m_renderer)
        m_renderer->discard_ui_batch();
}

void SFMLTextRenderer::set_byte_source(byte_source source)
{
    m_byte_source = std::move(source);
    LoadDefaultFont();
}

std::shared_ptr<const std::vector<std::uint8_t>> SFMLTextRenderer::open_font(sf::Font& font, std::string_view path) const
{
    if (!m_byte_source)
        throw std::runtime_error("text renderer: no byte source set, cannot load font " + std::string(path));
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
    try
    {
        bytes = m_byte_source(path);
    }
    catch (const std::exception& e)
    {
        hb::logger::error("Font {} not read: {}", path, e.what());
        return nullptr;
    }
    if (!bytes || !font.openFromMemory(bytes->data(), bytes->size()))
        return nullptr;
    return bytes;
}

bool SFMLTextRenderer::LoadDefaultFont()
{
    return LoadFontFromFile(bundled_font_path);
}

bool SFMLTextRenderer::LoadFontFromFile(const char* fontPath)
{
    if (!fontPath)
        return false;

    if (m_renderer)
        m_renderer->flush_ui_batch();   // the font and its pages are replaced: glyphs queued from them draw first
    if (auto bytes = open_font(m_font, fontPath))
    {
        m_font_bytes = std::move(bytes);
        m_font.setSmooth(true);
        m_font_path = fontPath;
        m_bold = load_bold(fontPath);
        m_copies.clear();
        m_solid_insets.clear();
        m_strong_pages.clear();
        m_smooth_faces.clear();
        m_smooth_pages.clear();
        m_fontLoaded = true;
        m_drawn_widths.clear();
        m_drawn_width_count = 0;
        return true;
    }

    return false;
}

void SFMLTextRenderer::SetFontSize(int size)
{
    // SFML/FreeType renders ~2 points larger than GDI, so compensate
    int adjustedSize = (size > 2) ? (size - 2) : size;
    m_font_size = static_cast<unsigned int>(adjustedSize);
}

unsigned int SFMLTextRenderer::resolve_font_size(int fontSize) const
{
    if (fontSize <= 0)
        return m_font_size;  // Use default

    // Apply GDI-2 adjustment for the requested size.
    // sf::Font lazily caches glyph pages per character size internally,
    // so requesting different sizes has no reload cost.
    return static_cast<unsigned int>((fontSize > 2) ? (fontSize - 2) : fontSize);
}

bool SFMLTextRenderer::IsFontLoaded() const
{
    return m_fontLoaded;
}

TextMetrics SFMLTextRenderer::measure_text(std::string_view text, int fontSize, font_weight::type weight) const
{
    const timed_scope timing(*this);
    TextMetrics metrics = {0, 0};

    if (!m_fontLoaded)
        return metrics;

    const glyph_style style = style_of(m_font, {0, static_cast<int>(resolve_font_size(fontSize)), 0.0f, weight}, 1.0f);
    const sf::FloatRect bounds = ink_of(make_text(style, utf8_string(text)), style);

    metrics.width = static_cast<int>(bounds.size.x);
    metrics.height = static_cast<int>(bounds.size.y);

    return metrics;
}

int SFMLTextRenderer::measure_drawn_width(std::string_view text, int fontSize, font_weight::type weight) const
{
    const timed_scope timing(*this);
    if (!m_fontLoaded || text.empty())
        return 0;
    const float scale = drawn_scale();
    if (scale == 1.0f)
        return measure_text(text, fontSize, weight).width;

    if (scale != m_drawn_width_scale || m_drawn_width_count >= max_drawn_widths)
    {
        m_drawn_widths.clear();
        m_drawn_width_count = 0;
        m_drawn_width_scale = scale;
    }
    const unsigned int logical_size = resolve_font_size(fontSize);
    drawn_widths& widths = m_drawn_widths[{logical_size, weight}];
    if (const auto it = widths.find(text); it != widths.end())
        return it->second;

    // Up to the ink's right edge from the draw position: the first glyph's bearing is drawn too
    const glyph_style style = style_of(m_font, {0, static_cast<int>(logical_size), 0.0f, weight}, scale);
    const sf::FloatRect ink = ink_of(make_text(style, utf8_string(text)), style);
    const int width = static_cast<int>(std::ceil(((std::max)(ink.position.x, 0.0f) + ink.size.x) / scale));
    widths.emplace(text, width);
    m_drawn_width_count++;
    return width;
}

int SFMLTextRenderer::get_fitting_char_count(std::string_view text, int maxWidth, int fontSize,
                                             font_weight::type weight) const
{
    const timed_scope timing(*this);
    if (!m_fontLoaded)
        return 0;

    const auto size = resolve_font_size(fontSize);
    const glyph_style style = style_of(m_font, {0, static_cast<int>(size), 0.0f, weight}, 1.0f);
    sf::Text measured = make_text(style, {});

    // Callers slice the UTF-8 input, so return the byte offset of the last complete code point.
    for (std::size_t count = text.size(); count > 0; count = hb::shared::utf8::prefix_size(text, count - 1))
    {
        measured.setString(utf8_string(text.substr(0, count)));
        if (ink_of(measured, style).size.x <= static_cast<float>(maxWidth))
            return static_cast<int>(count);
    }

    return 0;
}

int SFMLTextRenderer::get_line_height(int fontSize) const
{
    const timed_scope timing(*this);
    if (!m_fontLoaded)
        return 0;

    return static_cast<int>(m_font.getLineSpacing(resolve_font_size(fontSize)));
}

void SFMLTextRenderer::draw_text(int x, int y, std::string_view text, const hb::shared::render::Color& color,
                                int fontSize, font_weight::type weight)
{
    const timed_scope timing(*this);
    draw_text_offset(x, y, 0, 0, text, color, fontSize, weight);
}

void SFMLTextRenderer::draw_text_offset(int x, int y, int dx, int dy, std::string_view text,
                                       const hb::shared::render::Color& color, int fontSize, font_weight::type weight)
{
    const timed_scope timing(*this);
    sf::RenderTarget* target = m_renderer ? m_renderer->get_current_target() : nullptr;
    if (!m_fontLoaded || !target)
        return;

    const glyph_style style = style_of(m_font, {0, static_cast<int>(resolve_font_size(fontSize)), 0.0f, weight}, drawn_scale());
    draw_styled(*target, style, utf8_string(text), static_cast<float>(x), static_cast<float>(y), output_shift(dx, dy),
                sf::Color(color.r, color.g, color.b), hb::shared::render::BlendMode::Alpha);
}

sf::Vector2f SFMLTextRenderer::output_shift(int dx, int dy, bool pixels) const
{
    // At 1:1 (and in the world pass) text is placed in logical px, so the shift is too
    const sf::Vector2f shift{static_cast<float>(dx), static_cast<float>(dy)};
    if (std::abs(m_renderer->text_scale() - 1.0f) < 0.001f)
        return shift;
    // Per axis, as snap_to_output_pixel: a stretched UI has different x and y scales
    const sf::Vector2f scale = m_renderer->output_pixels_per_unit();
    if (scale.x <= 0.0f || scale.y <= 0.0f)
        return shift;
    if (pixels)
        return {shift.x / scale.x, shift.y / scale.y};
    return {std::round(shift.x * scale.x) / scale.x, std::round(shift.y * scale.y) / scale.y};
}

float SFMLTextRenderer::drawn_scale() const
{
    // 1 in the world pass (world text stays at logical size until Phase 3) and at 800x600
    const float scale = m_renderer ? m_renderer->text_scale() : 1.0f;
    return std::abs(scale - 1.0f) < 0.001f ? 1.0f : scale;
}

const sf::Font& SFMLTextRenderer::bold_of(const sf::Font& face) const
{
    const auto loaded = std::ranges::find_if(m_faces, [&face](const auto& f) { return f.font.get() == &face; });
    const sf::Font* bold = nullptr;
    if (&face == &m_font)
        bold = m_bold > 0 ? face_font(m_bold) : nullptr;
    else if (loaded != m_faces.end() && loaded->bold > 0)
        bold = face_font(loaded->bold);
    return bold ? *bold : face;
}

/// <summary>Whether a font page was read back and holds a glyph; false when the driver refused the page.</summary>
static bool holds(const sf::Image& page, const sf::Glyph& glyph)
{
    const sf::IntRect area = glyph.textureRect;
    if (area.size != sf::Vector2i(glyph.bounds.size) || area.position.x < 0 || area.position.y < 0)
        return false;
    const sf::Vector2i end = area.position + area.size;
    const sf::Vector2i size(page.getSize());
    return end.x <= size.x && end.y <= size.y;
}

float SFMLTextRenderer::stem_width(const sf::Font& font, unsigned int size)
{
    const sf::Glyph stem = font.getGlyph(U'l', size, false);
    const sf::FloatRect cap = font.getGlyph(U'H', size, false).bounds;
    const int row = static_cast<int>(std::floor(cap.position.y + cap.size.y / 2.0f - stem.bounds.position.y));
    const sf::Image page = font.getTexture(size).copyToImage();
    if (row < 0 || row >= stem.textureRect.size.y || !holds(page, stem))
        return 0.0f;
    int coverage = 0;
    for (int x = 0; x < stem.textureRect.size.x; x++)
    {
        coverage += page.getPixel({static_cast<unsigned int>(stem.textureRect.position.x + x),
                                   static_cast<unsigned int>(stem.textureRect.position.y + row)}).a;
    }
    return static_cast<float>(coverage) / 255.0f;
}

const SFMLTextRenderer::semi_bold_copy& SFMLTextRenderer::copy_of(const sf::Font& face, unsigned int size, unsigned int bold_size) const
{
    const auto [it, is_new] = m_copies.try_emplace({&face, size, bold_size});
    if (is_new)
    {
        // Half the way to the bold's stems; a px that already reaches them is drawn that share opaque
        constexpr float reached = 0.05f;
        const float added = stem_width(bold_of(face), bold_size) - stem_width(face, size);
        it->second.offset = (std::max)(static_cast<int>(std::lround(added / 2.0f)), 1);
        if (added > 0.0f && static_cast<float>(it->second.offset) >= added - reached)
            it->second.alpha = added / 2.0f / static_cast<float>(it->second.offset);
    }
    return it->second;
}

void SFMLTextRenderer::drop_other_scales() const
{
    const float scale = m_renderer ? m_renderer->ui_scale() : 1.0f;
    if (scale == m_cache_scale)
        return;
    if (m_renderer)
        m_renderer->flush_ui_batch();   // glyphs queued from the pages dropped here draw first
    m_copies.clear();
    m_solid_insets.clear();
    m_strong_pages.clear();
    std::erase_if(m_smooth_faces, [](const auto& entry) { return !entry.second.layout; });
    m_smooth_pages.clear();
    m_cache_scale = scale;
}

SFMLTextRenderer::glyph_style SFMLTextRenderer::style_of(const sf::Font& face, const text_run& run, float scale) const
{
    drop_other_scales();   // before anything is taken from them
    const auto logical_size = static_cast<unsigned int>((std::max)(run.pixel_size, 1));
    const auto size_of = [&](const sf::Font& font)
    {
        const unsigned int size = scale == 1.0f ? logical_size : fitted_size(font, logical_size, scale, run.match_caps);
        return static_cast<unsigned int>((std::max)(static_cast<int>(size) - run.shrink, 1));
    };
    const sf::Font& bold = bold_of(face);
    const font_weight::type weight = &bold == &face ? font_weight::regular : run.weight;

    glyph_style style;
    if (run.smooth)
    {
        const long size = std::lround(static_cast<float>(logical_size) * scale * smooth_factor) - static_cast<long>(run.shrink) * smooth_factor;
        style.font = &face;
        style.smooth = static_cast<unsigned int>((std::max)(size, static_cast<long>(smooth_factor)));
        style.size = (style.smooth + smooth_factor / 2) / smooth_factor;
        style.spacing = run.tracking * scale;
        if (scale == 1.0f)
            m_smooth_faces[{&face, style.smooth}].layout = true;
        return style;
    }
    style.font = weight == font_weight::bold ? &bold : &face;
    style.size = size_of(*style.font);
    style.strong = run.strong;
    style.spacing = weight == font_weight::regular && !run.strong ? run.tracking * scale : std::round(run.tracking * scale);
    if (weight == font_weight::semi_bold)
    {
        const semi_bold_copy& copy = copy_of(face, style.size, size_of(bold));
        style.copy = copy.offset;
        style.copy_alpha = copy.alpha;
        style.spacing += static_cast<float>(copy.offset);
    }
    return style;
}

sf::Text SFMLTextRenderer::make_text(const glyph_style& style, const sf::String& text) const
{
    sf::Text sf_text(*style.font, text, style.size);
    // SFML spaces letters by (space advance / 3) * (factor - 1) px
    const float space_advance = style.font->getGlyph(U' ', style.size, false).advance;
    if (style.spacing != 0.0f && space_advance > 0.0f)
        sf_text.setLetterSpacing(1.0f + 3.0f * style.spacing / space_advance);
    return sf_text;
}

/// <summary>Adds a page's area to a list of triangles, at its own size.</summary>
static void append_quad(sf::VertexArray& quads, sf::Vector2f at, sf::IntRect area)
{
    const sf::Vector2f size(area.size);
    const sf::Vector2f source(area.position);
    constexpr std::array<sf::Vector2f, 6> corners{{{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}}};
    for (const sf::Vector2f& c : corners)
        quads.append({at + size.componentWiseMul(c), sf::Color::White, source + size.componentWiseMul(c)});
}

const std::string& SFMLTextRenderer::path_of(const sf::Font& font) const
{
    const auto loaded = std::ranges::find_if(m_faces, [&font](const auto& f) { return f.font.get() == &font; });
    return loaded != m_faces.end() ? loaded->path : m_font_path;
}

const std::shared_ptr<const std::vector<std::uint8_t>>& SFMLTextRenderer::bytes_of(const sf::Font& font) const
{
    const auto loaded = std::ranges::find_if(m_faces, [&font](const auto& f) { return f.font.get() == &font; });
    return loaded != m_faces.end() ? loaded->bytes : m_font_bytes;
}

const SFMLTextRenderer::smooth_glyphs* SFMLTextRenderer::smooth_glyphs_of(const glyph_style& style, const sf::String& text) const
{
    smooth_face& face = m_smooth_faces[{style.font, style.smooth}];
    std::vector<char32_t> wanted;
    if (face.glyphs.empty())
    {
        for (char32_t letter = U' '; letter <= U'~'; letter++)
            wanted.push_back(letter);
    }
    for (const char32_t letter : text)
    {
        if (!face.glyphs.contains(letter))
            wanted.push_back(letter);
    }
    if (wanted.empty())
        return &face.glyphs;
    const auto now = std::chrono::steady_clock::now();
    if (now < face.retry)
        return nullptr;

    const auto font_bytes = bytes_of(*style.font);
    sf::Font font;
    sf::Image page;
    bool read = font_bytes && font.openFromMemory(font_bytes->data(), font_bytes->size());
    if (read)
    {
        for (const char32_t letter : wanted)
            (void)font.getGlyph(letter, style.smooth, false);   // all on the page before it is read back
        page = font.getTexture(style.smooth).copyToImage();
        read = std::ranges::all_of(wanted, [&](char32_t letter) { return holds(page, font.getGlyph(letter, style.smooth, false)); });
    }
    if (!read)
    {
        hb::logger::error("Smooth glyphs not read from {} at {} px: drawn hinted", path_of(*style.font), style.smooth);
        face.retry = now + retry_after;
        return nullptr;
    }
    for (const char32_t letter : wanted)
    {
        smooth_glyph& glyph = face.glyphs[letter];
        if (!glyph.coverage.empty())
            continue;
        const sf::Glyph source = font.getGlyph(letter, style.smooth, false);
        const sf::IntRect area = source.textureRect;
        glyph.advance = static_cast<int>(std::lround(source.advance));
        glyph.box = {sf::Vector2i(static_cast<int>(std::lround(source.bounds.position.x)),
                                  static_cast<int>(std::lround(source.bounds.position.y))), area.size};
        for (int y = 0; y < area.size.y; y++)
        {
            const std::uint8_t* row = page.getPixelsPtr() + (static_cast<std::size_t>(area.position.y + y) * page.getSize().x + area.position.x) * 4;
            for (int x = 0; x < area.size.x; x++)
                glyph.coverage.push_back(row[static_cast<std::size_t>(x) * 4 + 3]);
        }
    }
    return &face.glyphs;
}

SFMLTextRenderer::smooth_cell SFMLTextRenderer::filtered(const smooth_glyph& glyph, int fraction)
{
    smooth_cell cell;
    if (glyph.coverage.empty())
        return cell;
    const auto px_of = [](int large) { return static_cast<int>(std::floor(static_cast<float>(large) / smooth_factor)); };
    const sf::Vector2i first{glyph.box.position.x + fraction, glyph.box.position.y};
    const sf::Vector2i last = first + glyph.box.size - sf::Vector2i{1, 1};
    cell.at = {px_of(first.x), px_of(first.y)};
    cell.size = sf::Vector2i{px_of(last.x), px_of(last.y)} - cell.at + sf::Vector2i{1, 1};
    const sf::Vector2i inset = first - cell.at * smooth_factor;
    std::vector<int> sums(static_cast<std::size_t>(cell.size.x) * cell.size.y);
    std::size_t from = 0;
    for (int y = 0; y < glyph.box.size.y; y++)
    {
        for (int x = 0; x < glyph.box.size.x; x++)
            sums[static_cast<std::size_t>((y + inset.y) / smooth_factor) * cell.size.x + (x + inset.x) / smooth_factor] += glyph.coverage[from++];
    }
    constexpr int area = smooth_factor * smooth_factor;
    for (const int sum : sums)
        cell.coverage.push_back(static_cast<std::uint8_t>((sum + area / 2) / area));
    return cell;
}

sf::FloatRect SFMLTextRenderer::smooth_ink(const glyph_style& style, const sf::String& text, const smooth_glyphs& glyphs)
{
    const float unit = 1.0f / smooth_factor;
    float pen = 0.0f;
    sf::Vector2f least, most;
    bool inked = false;
    for (const char32_t letter : text)
    {
        const smooth_glyph& glyph = glyphs.at(letter);
        if (!glyph.coverage.empty())
        {
            const sf::Vector2f from{pen + static_cast<float>(glyph.box.position.x) * unit,
                                    static_cast<float>(style.size) + static_cast<float>(glyph.box.position.y) * unit};
            const sf::Vector2f to = from + sf::Vector2f(glyph.box.size) * unit;
            least = inked ? sf::Vector2f{(std::min)(least.x, from.x), (std::min)(least.y, from.y)} : from;
            most = inked ? sf::Vector2f{(std::max)(most.x, to.x), (std::max)(most.y, to.y)} : to;
            inked = true;
        }
        pen += static_cast<float>(glyph.advance) * unit + style.spacing;
    }
    return {least, most - least};
}

const SFMLTextRenderer::smooth_page* SFMLTextRenderer::smooth_quads(const glyph_style& style, const sf::String& text, int start,
                                                                    sf::VertexArray& quads) const
{
    const smooth_glyphs* const glyphs = smooth_glyphs_of(style, text);
    if (!glyphs)
        return nullptr;
    smooth_page& page = m_smooth_pages[{style.font, style.smooth}];
    const auto now = std::chrono::steady_clock::now();
    if (now < page.retry)
        return nullptr;

    struct placed
    {
        const smooth_cell* cell;
        int x;   // output px
    };
    std::vector<placed> letters;
    bool complete = true;
    float pen = static_cast<float>(start);
    for (const char32_t letter : text)
    {
        const smooth_glyph& glyph = glyphs->at(letter);
        const int at = static_cast<int>(std::lround(pen));
        const int px = static_cast<int>(std::floor(static_cast<float>(at) / smooth_factor));
        const int fraction = at - px * smooth_factor;
        const auto [it, is_new] = page.cells.try_emplace({letter, fraction});
        if (is_new)
            it->second = filtered(glyph, fraction);
        complete = complete && !is_new;
        letters.push_back({&it->second, px});
        pen += static_cast<float>(glyph.advance) + style.spacing * smooth_factor;
    }

    if (!complete || page.texture.getSize().x == 0)
    {
        // The page is laid out afresh: glyphs already queued from it are drawn first
        if (m_renderer)
            m_renderer->flush_ui_batch();
        constexpr int row_width = 512;
        sf::Vector2i next;
        sf::Vector2i size;
        for (auto& [key, cell] : page.cells)
        {
            if (cell.coverage.empty())
                continue;
            const sf::Vector2i room = cell.size + sf::Vector2i{2, 2};
            if (next.x > 0 && next.x + room.x > row_width)
                next = {0, size.y};
            cell.area = {next, room};
            next.x += room.x;
            size = {(std::max)(size.x, next.x), (std::max)(size.y, next.y + room.y)};
        }
        if (size.x <= 0)
            return nullptr;
        sf::Image image(sf::Vector2u(size), sf::Color(255, 255, 255, 0));
        for (const auto& [key, cell] : page.cells)
        {
            for (std::size_t i = 0; i < cell.coverage.size(); i++)
            {
                const sf::Vector2i at{static_cast<int>(i) % cell.size.x + 1, static_cast<int>(i) / cell.size.x + 1};
                image.setPixel(sf::Vector2u(cell.area.position + at), sf::Color(255, 255, 255, cell.coverage[i]));
            }
        }
        if (!page.texture.loadFromImage(image))
        {
            hb::logger::error("Smooth glyph page not created ({} x {}): drawn hinted", size.x, size.y);
            page.texture = sf::Texture();
            page.retry = now + retry_after;
            return nullptr;
        }
        page.texture.setSmooth(style.font->isSmooth());
    }

    for (const placed& letter : letters)
    {
        const smooth_cell& cell = *letter.cell;
        if (cell.coverage.empty())
            continue;
        const sf::Vector2f at{static_cast<float>(letter.x + cell.at.x - 1), static_cast<float>(static_cast<int>(style.size) + cell.at.y - 1)};
        append_quad(quads, at, cell.area);
    }
    return &page;
}

sf::FloatRect SFMLTextRenderer::run_ink(const glyph_style& style, const sf::String& text) const
{
    const smooth_glyphs* const glyphs = style.smooth ? smooth_glyphs_of(style, text) : nullptr;
    return glyphs ? smooth_ink(style, text, *glyphs) : ink_of(make_text(style, text), style);
}

const SFMLTextRenderer::strong_page* SFMLTextRenderer::strong_page_of(const glyph_style& style, const sf::String& text) const
{
    static const auto curve = []
    {
        std::array<std::uint8_t, 256> table{};
        for (std::size_t i = 0; i < table.size(); i++)
            table[i] = static_cast<std::uint8_t>(std::lround(std::pow(static_cast<double>(i) / 255.0, 1.0 / 2.2) * 255.0));
        return table;
    }();

    strong_page& page = m_strong_pages[{style.font, style.size, style.copy, style.copy_alpha}];
    const auto now = std::chrono::steady_clock::now();
    if (now < page.retry)
        return nullptr;
    const auto usable = [&page] { return page.texture.getSize().x > 0 ? &page : nullptr; };
    bool complete = !page.glyphs.empty();
    if (!complete)
    {
        for (char32_t letter = U' '; letter <= U'~'; letter++)
            page.glyphs.try_emplace(letter);
    }
    for (const char32_t letter : text)
        complete = !page.glyphs.try_emplace(letter).second && complete;
    if (complete)
        return usable();

    // Rows of cells: the glyph, its copy's reach to the right and a clear pixel around them. The page is laid out afresh,
    // so glyphs already queued from it are drawn first
    if (m_renderer)
        m_renderer->flush_ui_batch();
    constexpr int row_width = 512;
    sf::Vector2i next;
    sf::Vector2i size;
    for (auto& [letter, cell] : page.glyphs)
    {
        const sf::IntRect from = style.font->getGlyph(letter, style.size, false).textureRect;
        cell = {};
        if (from.size.x <= 0 || from.size.y <= 0)
            continue;
        const sf::Vector2i room{from.size.x + style.copy + 2, from.size.y + 2};
        if (next.x > 0 && next.x + room.x > row_width)
            next = {0, size.y};
        cell = {next, room};
        next.x += room.x;
        size = {(std::max)(size.x, next.x), (std::max)(size.y, next.y + room.y)};
    }
    if (size.x <= 0)
        return usable();

    const sf::Image source = style.font->getTexture(style.size).copyToImage();
    const bool read = std::ranges::all_of(page.glyphs, [&](const auto& entry)
                                          { return holds(source, style.font->getGlyph(entry.first, style.size, false)); });
    sf::Image image(sf::Vector2u(size), sf::Color(255, 255, 255, 0));
    for (const auto& [letter, cell] : page.glyphs)
    {
        const sf::IntRect from = style.font->getGlyph(letter, style.size, false).textureRect;
        const auto coverage = [&](int x, int y)
        {
            return !read || x < 0 || x >= from.size.x ? 0.0f
                : static_cast<float>(source.getPixel(sf::Vector2u(from.position + sf::Vector2i{x, y})).a) / 255.0f;
        };
        for (int y = 0; y < cell.size.y - 2; y++)
        {
            for (int x = 0; x < cell.size.x - 2; x++)
            {
                float a = coverage(x, y);
                if (style.copy > 0)
                    a = 1.0f - (1.0f - a) * (1.0f - coverage(x - style.copy, y) * style.copy_alpha);
                const auto level = static_cast<std::size_t>(std::lround(a * 255.0f));
                image.setPixel(sf::Vector2u(cell.position + sf::Vector2i{x + 1, y + 1}), sf::Color(255, 255, 255, curve[level]));
            }
        }
    }
    if (!read || !page.texture.loadFromImage(image))
    {
        hb::logger::error("Strong glyph page not created ({} x {}): drawn plain", size.x, size.y);
        page.glyphs.clear();
        page.texture = sf::Texture();
        page.retry = now + retry_after;
        return nullptr;
    }
    page.texture.setSmooth(style.font->isSmooth());
    return &page;
}

sf::VertexArray SFMLTextRenderer::strong_quads(const sf::String& text, const glyph_style& style, const strong_page& page)
{
    sf::VertexArray quads(sf::PrimitiveType::Triangles);
    float pen = 0.0f;
    char32_t previous = 0;
    for (const char32_t letter : text)
    {
        const sf::Glyph glyph = style.font->getGlyph(letter, style.size, false);
        pen += style.font->getKerning(previous, letter, style.size);
        previous = letter;
        // As sf::Text: the baseline a character size below the origin
        const sf::Vector2f at{std::round(pen + glyph.bounds.position.x) - 1.0f,
                              std::round(static_cast<float>(style.size) + glyph.bounds.position.y) - 1.0f};
        pen += glyph.advance + style.spacing;
        const sf::IntRect& cell = page.glyphs.at(letter);
        if (cell.size.x <= 0)
            continue;
        append_quad(quads, at, cell);
    }
    return quads;
}

sf::FloatRect SFMLTextRenderer::ink_of(const sf::Text& text, const glyph_style& style)
{
    sf::FloatRect ink = text.getLocalBounds();
    if (ink.size.x > 0.0f)
        ink.size.x += static_cast<float>(style.copy);
    return ink;
}

/// <summary>The triangles sf::Text draws for a regular, unoutlined text (its glyph quads, one pixel of padding around each),
/// in its local space and coloured: so the text can join the UI batch instead of drawing on its own (HH-0618).</summary>
/// <tags>text geometry, glyph quads, ui batch</tags>
/// <remarks>Follows SFML 3's Text::ensureGeometryUpdate and addGlyphQuad for that style; make_text sets no other.</remarks>
static void text_triangles(const sf::Text& text, sf::Color color, std::vector<sf::Vertex>& out)
{
    const sf::Font& font = text.getFont();
    const unsigned int size = text.getCharacterSize();
    float whitespace = font.getGlyph(U' ', size, false).advance;
    const float letter_spacing = (whitespace / 3.0f) * (text.getLetterSpacing() - 1.0f);
    whitespace += letter_spacing;
    const float line_spacing = font.getLineSpacing(size) * text.getLineSpacing();
    float x = 0.0f;
    float y = static_cast<float>(size);
    std::uint32_t previous = 0;
    for (const std::uint32_t letter : text.getString())
    {
        if (letter == U'\r')
            continue;
        x += font.getKerning(previous, letter, size, false);
        previous = letter;
        if (letter == U' ' || letter == U'\t' || letter == U'\n')
        {
            if (letter == U' ')
                x += whitespace;
            else if (letter == U'\t')
                x += whitespace * 4.0f;
            else
            {
                y += line_spacing;
                x = 0.0f;
            }
            continue;
        }
        const sf::Glyph& glyph = font.getGlyph(letter, size, false);
        // The same float operations in the same order as SFML, so every vertex lands where sf::Text put it
        const sf::Vector2f padding(1.0f, 1.0f);
        const sf::Vector2f pen(x, y);
        const sf::Vector2f p1 = pen + (glyph.bounds.position - padding);
        const sf::Vector2f p2 = pen + (glyph.bounds.position + glyph.bounds.size + padding);
        const sf::Vector2f uv1 = sf::Vector2f(glyph.textureRect.position) - padding;
        const sf::Vector2f uv2 = sf::Vector2f(glyph.textureRect.position + glyph.textureRect.size) + padding;
        out.insert(out.end(), {{{p1.x, p1.y}, color, {uv1.x, uv1.y}}, {{p2.x, p1.y}, color, {uv2.x, uv1.y}},
                               {{p1.x, p2.y}, color, {uv1.x, uv2.y}}, {{p1.x, p2.y}, color, {uv1.x, uv2.y}},
                               {{p2.x, p1.y}, color, {uv2.x, uv1.y}}, {{p2.x, p2.y}, color, {uv2.x, uv2.y}}});
        x += glyph.advance + letter_spacing;
    }
}

void SFMLTextRenderer::draw_styled(sf::RenderTarget& target, const glyph_style& style, const sf::String& text, float x, float y,
                                   sf::Vector2f shift, sf::Color color, hb::shared::render::BlendMode blend) const
{
    // Rasterised at window resolution and drawn at 1/s, so the UI view maps it back to logical size: the glyphs are
    // never scaled as an image (d-050). The origin is snapped once to a whole window pixel; sf::Text keeps every glyph
    // of a line on one shared baseline at an integer offset from it, so glyph y is never snapped on its own
    const float scale = drawn_scale();
    sf::Text sf_text = make_text(style, text);
    sf_text.setScale({1.0f / scale, 1.0f / scale});
    const sf::Vector2f origin = scale == 1.0f ? sf::Vector2f{std::round(x), std::round(y)} : m_renderer->snap_to_output_pixel({x, y});
    sf::RenderStates states(blend == hb::shared::render::BlendMode::Additive ? sf::BlendAdd : sf::BlendAlpha);

    // Two copies at a would stack to 1 - (1 - a)^2 where they overlap (2a when additive), nearly all of the glyph. Each
    // at 1 - sqrt(1 - a) (a / 2) stacks back to a there
    float alpha = static_cast<float>(color.a) / 255.0f;
    sf::VertexArray quads(sf::PrimitiveType::Triangles);
    const sf::Texture* texture = nullptr;   // the page a strong or smooth text is drawn from
    if (style.smooth)
    {
        // The pen starts on a fraction of a px, as given
        const int start = static_cast<int>(std::lround((x - origin.x) * scale * smooth_factor));
        if (const smooth_page* const page = smooth_quads(style, text, start, quads))
            texture = &page->texture;
    }
    else if (style.strong)
    {
        if (const strong_page* const page = strong_page_of(style, text))
        {
            quads = strong_quads(text, style, *page);
            texture = &page->texture;
        }
    }
    states.texture = texture;
    const bool copied = style.copy > 0 && !texture;   // a strong page's glyphs hold the copy
    if (copied)
        alpha = blend == hb::shared::render::BlendMode::Additive ? alpha * 0.5f : 1.0f - std::sqrt(1.0f - alpha);
    const auto draw = [&](sf::Vector2f at, float a)
    {
        const sf::Color tint(color.r, color.g, color.b, static_cast<std::uint8_t>(a * 255.0f));
        sf_text.setPosition(at);
        if (!texture)
        {
            // sf::Text's own glyph quads, queued in the UI batch from the font's page
            m_text_glyphs.clear();
            text_triangles(sf_text, tint, m_text_glyphs);
            sf::RenderStates placed = states;
            placed.texture = &style.font->getTexture(style.size);
            placed.transform *= sf_text.getTransform();
            if (!m_text_glyphs.empty())
                m_renderer->queue_triangles(target, m_text_glyphs.data(), m_text_glyphs.size(), placed, true);
            return;
        }
        for (std::size_t i = 0; i < quads.getVertexCount(); i++)
            quads[i].color = tint;
        sf::RenderStates placed = states;
        placed.transform *= sf_text.getTransform();
        if (quads.getVertexCount() > 0)
            m_renderer->queue_triangles(target, &quads[0], quads.getVertexCount(), placed, true);
    };
    draw(origin + shift, alpha);
    if (copied)
        draw(origin + shift + sf::Vector2f{static_cast<float>(style.copy) / scale, 0.0f}, alpha * style.copy_alpha);
}

unsigned int SFMLTextRenderer::fitted_size(const sf::Font& font, unsigned int logical_size, float scale, bool match_caps) const
{
    // Hinted widths do not grow in proportion to the size, so floor(logical * s) could come out several
    // percent narrow and the layout drift between resolutions. Of the integer sizes around logical * s,
    // take the one whose reference line, divided by s, is closest to its width at the logical size.
    const fit_key key{&font, logical_size, static_cast<int>(std::lround(scale * 1000.0f)), match_caps};
    if (const auto it = m_fitted_sizes.find(key); it != m_fitted_sizes.end())
        return it->second;

    constexpr const char* reference = "The quick brown fox jumps over the lazy dog 0123456789";
    const auto width_at = [&font](unsigned int size)
    {
        return sf::Text(font, reference, size).getLocalBounds().size.x;
    };
    const float target = width_at(logical_size) * scale;
    const float exact = static_cast<float>(logical_size) * scale;
    const auto cap_height = [&font](unsigned int size)
    {
        return font.getGlyph(U'H', size, false).bounds.size.y;
    };
    // The face's own proportion: hinting can be a row off it at the logical size (serif bold 18: 13 rows for 11.9)
    constexpr unsigned int design_size = 256;
    const float design_cap = match_caps ? cap_height(design_size) * exact / static_cast<float>(design_size) : 0.0f;
    const auto error_at = [&](unsigned int size)
    {
        return std::pair{match_caps ? std::abs(cap_height(size) - design_cap) : 0.0f, std::abs(width_at(size) - target)};
    };
    const long lowest = (std::max)(static_cast<long>(std::floor(exact)) - 1, 1L);
    const long highest = static_cast<long>(std::ceil(exact)) + 1;
    unsigned int best = static_cast<unsigned int>(lowest);
    auto best_error = error_at(best);
    for (long size = lowest + 1; size <= highest; size++)
    {
        const auto error = error_at(static_cast<unsigned int>(size));
        if (error < best_error)
        {
            best = static_cast<unsigned int>(size);
            best_error = error;
        }
    }

    const auto floor_size = static_cast<unsigned int>((std::max)(static_cast<long>(std::floor(exact + 0.001f)), 1L));
    hb::logger::debug("Text size fit: {} px at scale {:.3f} -> {} px (floor {}): reference width {:.1f} at 1x, "
                      "{:.1f} fitted, {:.1f} floor (logical units)",
                      logical_size, scale, best, floor_size, target / scale, width_at(best) / scale,
                      width_at(floor_size) / scale);
    m_fitted_sizes.emplace(key, best);
    return best;
}

int SFMLTextRenderer::load_bold(std::string_view path)
{
    const char* bold = path == bundled_font_path ? bundled_bold_font_path : path == serif_font_path ? serif_bold_font_path : nullptr;
    if (!bold)
        return -1;
    const int id = load_face(bold, true);
    if (id < 0)
        hb::logger::error("Bold font not loaded ({}): {} has no weights", bold, path);
    return id;
}

int SFMLTextRenderer::load_face(const char* path, bool smooth)
{
    if (!path)
        return -1;
    for (std::size_t i = 0; i < m_faces.size(); i++)
    {
        if (m_faces[i].path == path && m_faces[i].smooth == smooth)
            return static_cast<int>(i) + 1;
    }
    auto font = std::make_unique<sf::Font>();
    auto bytes = open_font(*font, path);
    if (!bytes)
        return -1;
    font->setSmooth(smooth);
    const int bold = load_bold(path);
    m_faces.push_back({path, smooth, std::move(font), std::move(bytes), bold});
    return static_cast<int>(m_faces.size());
}

const sf::Font* SFMLTextRenderer::face_font(int face_id) const
{
    if (face_id == 0)
        return m_fontLoaded ? &m_font : nullptr;
    if (face_id < 1 || face_id > static_cast<int>(m_faces.size()))
        return nullptr;
    return m_faces[static_cast<std::size_t>(face_id - 1)].font.get();
}

ink_box SFMLTextRenderer::measure_run(std::string_view text, const text_run& run) const
{
    const timed_scope timing(*this);
    const sf::Font* font = face_font(run.face);
    if (!font)
        return {};
    const glyph_style style = style_of(*font, run, 1.0f);
    const sf::FloatRect bounds = run_ink(style, utf8_string(text));
    return {bounds.position.x, bounds.position.y, bounds.position.x + bounds.size.x, bounds.position.y + bounds.size.y};
}

ink_box SFMLTextRenderer::measure_drawn_run(std::string_view text, const text_run& run) const
{
    const timed_scope timing(*this);
    const sf::Font* font = face_font(run.face);
    if (!font)
        return {};
    const float scale = drawn_scale();
    const glyph_style style = style_of(*font, run, scale);
    const sf::FloatRect bounds = run_ink(style, utf8_string(text));
    return {bounds.position.x / scale, bounds.position.y / scale, (bounds.position.x + bounds.size.x) / scale,
            (bounds.position.y + bounds.size.y) / scale};
}

const SFMLTextRenderer::solid_inset& SFMLTextRenderer::solid_inset_of(const sf::Font& font, unsigned int size, char32_t letter) const
{
    letter_insets& insets = m_solid_insets[{&font, size}];
    if (const auto it = insets.find(letter); it != insets.end())
        return it->second;

    std::vector<char32_t> wanted{letter};
    if (insets.empty())
    {
        for (char32_t c = U' '; c <= U'~'; c++)
            wanted.push_back(c);
    }
    for (const char32_t c : wanted)
        (void)font.getGlyph(c, size, false);   // all on the page before it is read back
    const sf::Image page = font.getTexture(size).copyToImage();
    for (const char32_t c : wanted)
    {
        const sf::Glyph glyph = font.getGlyph(c, size, false);
        const sf::IntRect area = glyph.textureRect;
        const bool read = holds(page, glyph);
        const auto solid = [&](int x)
        {
            constexpr int solid_alpha = 96;
            for (int y = 0; read && y < area.size.y; y++)
            {
                if (page.getPixel(sf::Vector2u(area.position + sf::Vector2i{x, y})).a >= solid_alpha)
                    return true;
            }
            return false;
        };
        solid_inset inset;
        while (inset.left < area.size.x && !solid(inset.left))
            inset.left++;
        if (inset.left == area.size.x)
        {
            inset.left = 0;   // nothing solid (a space)
        }
        else
        {
            while (!solid(area.size.x - 1 - inset.right))
                inset.right++;
        }
        insets[c] = inset;
    }
    return insets.at(letter);
}

SFMLTextRenderer::solid_inset SFMLTextRenderer::solid_inset_of(const sf::Text& text, const glyph_style& style) const
{
    const sf::String& string = text.getString();
    if (string.isEmpty())
        return {};
    return {solid_inset_of(*style.font, style.size, string[0]).left,
            solid_inset_of(*style.font, style.size, string[string.getSize() - 1]).right};
}

ink_box SFMLTextRenderer::measure_solid_run(std::string_view text, const text_run& run) const
{
    const timed_scope timing(*this);
    const sf::Font* font = face_font(run.face);
    if (!font)
        return {};
    const float scale = drawn_scale();
    const glyph_style style = style_of(*font, run, scale);
    ink_box box = measure_drawn_run(text, run);
    if (style.smooth)
        return box;   // no hinting, no faint columns to skip
    const solid_inset inset = solid_inset_of(make_text(style, utf8_string(text)), style);
    box.left += static_cast<float>(inset.left) / scale;
    box.right -= static_cast<float>(inset.right) / scale;
    return box;
}

float SFMLTextRenderer::cap_middle_of(const glyph_style& style) const
{
    if (const smooth_glyphs* const glyphs = style.smooth ? smooth_glyphs_of(style, "H") : nullptr)
    {
        const sf::IntRect box = glyphs->at(U'H').box;
        return static_cast<float>(style.size) + (static_cast<float>(box.position.y) + static_cast<float>(box.size.y) / 2.0f) / smooth_factor;
    }
    // A text's baseline is its character size below the origin
    const sf::FloatRect cap = style.font->getGlyph(U'H', style.size, false).bounds;
    return static_cast<float>(style.size) + cap.position.y + cap.size.y / 2.0f;
}

float SFMLTextRenderer::drawn_cap_middle(const text_run& run) const
{
    const timed_scope timing(*this);
    const sf::Font* font = face_font(run.face);
    if (!font)
        return 0.0f;
    const float scale = drawn_scale();
    const glyph_style style = style_of(*font, run, scale);
    return cap_middle_of(style) / scale;
}

int SFMLTextRenderer::drawn_size(const text_run& run) const
{
    const timed_scope timing(*this);
    const sf::Font* font = face_font(run.face);
    if (!font)
        return run.pixel_size;
    text_run whole = run;
    whole.shrink = 0;
    return static_cast<int>(style_of(*font, whole, drawn_scale()).size);
}

void SFMLTextRenderer::draw_run(float x, float y, int dx, int dy, std::string_view text, const text_run& run,
                                const hb::shared::render::Color& color, hb::shared::render::BlendMode blend)
{
    const timed_scope timing(*this);
    sf::RenderTarget* target = m_renderer ? m_renderer->get_current_target() : nullptr;
    const sf::Font* font = face_font(run.face);
    if (!font || !target)
        return;

    // A copy's offset is added after the snap in whole output pixels: snapping x + 1 on its own moved it 1 or 2 output
    // px from the text line by line at a non-integer UI scale (HH-0162)
    draw_styled(*target, style_of(*font, run, drawn_scale()), utf8_string(text), x, y,
                output_shift(dx, dy, run.pixel_offsets), sf::Color(color.r, color.g, color.b, color.a), blend);
}

/// <summary>The glyph coverage of a UTF-8 text as the alpha of an image: the ink box plus pad pixels on every side.</summary>
/// <tags>glyph, coverage, mask, shadow</tags>
/// <returns>White glyphs onto transparent black at whole pixels (the union of the glyphs' coverage). False when the
/// text has no ink or the canvas cannot be made.</returns>
bool rasterize_coverage(sf::Text& sf_text, int pad, sf::Image& image)
{
    sf_text.setFillColor(sf::Color::White);
    const sf::FloatRect ink = sf_text.getLocalBounds();
    pad = (std::max)(pad, 0);
    const sf::Vector2u size(static_cast<unsigned int>(std::ceil(ink.size.x)) + 2u * static_cast<unsigned int>(pad),
                            static_cast<unsigned int>(std::ceil(ink.size.y)) + 2u * static_cast<unsigned int>(pad));
    sf::RenderTexture canvas;
    if (ink.size.x <= 0.0f || ink.size.y <= 0.0f || !canvas.resize(size))
        return false;

    canvas.clear(sf::Color::Transparent);
    sf_text.setPosition({std::round(static_cast<float>(pad) - ink.position.x),
                         std::round(static_cast<float>(pad) - ink.position.y)});
    canvas.draw(sf_text, sf::RenderStates(sf::BlendAlpha));
    canvas.display();
    image = canvas.getTexture().copyToImage();
    return true;
}

/// <summary>An image's alpha as a row-major plane of coverage, 0..1.</summary>
/// <tags>glyph, coverage, glow, bevel</tags>
std::vector<float> coverage_plane(const sf::Image& image)
{
    const sf::Vector2u size = image.getSize();
    std::vector<float> plane(static_cast<std::size_t>(size.x) * size.y);
    for (unsigned int y = 0; y < size.y; y++)
    {
        for (unsigned int x = 0; x < size.x; x++)
            plane[static_cast<std::size_t>(y) * size.x + x] = static_cast<float>(image.getPixel({x, y}).a) / 255.0f;
    }
    return plane;
}

/// <summary>One separable pass over a width x height plane of alpha: each sample becomes the maximum (dilate) or the
/// weighted sum (blur) of its neighbours along one axis; horizontal or vertical.</summary>
/// <tags>text blur, dilation, glow, outline</tags>
template <typename Combine>
void filter_plane(std::vector<float>& plane, unsigned int width, unsigned int height, bool horizontal, int radius, Combine combine)
{
    std::vector<float> out(plane.size());
    for (unsigned int y = 0; y < height; y++)
    {
        for (unsigned int x = 0; x < width; x++)
        {
            float result = 0.0f;
            for (int k = -radius; k <= radius; k++)
            {
                const int sx = static_cast<int>(x) + (horizontal ? k : 0);
                const int sy = static_cast<int>(y) + (horizontal ? 0 : k);
                const bool inside = sx >= 0 && sy >= 0 && sx < static_cast<int>(width) && sy < static_cast<int>(height);
                result = combine(result, inside ? plane[static_cast<std::size_t>(sy) * width + static_cast<std::size_t>(sx)] : 0.0f, k);
            }
            out[static_cast<std::size_t>(y) * width + x] = result;
        }
    }
    plane.swap(out);
}

hb::shared::render::ITexture* SFMLTextRenderer::bake_run(std::string_view text, const text_run& run,
                                                         const hb::shared::render::Color& color, int pad)
{
    const timed_scope timing(*this);
    const sf::Font* font = face_font(run.face);
    if (text.empty() || !font)
        return nullptr;

    sf::Text sf_text = make_text(style_of(*font, run, 1.0f), utf8_string(text));
    sf::Image image;
    if (!rasterize_coverage(sf_text, pad, image))
        return nullptr;

    // Every pixel's colour is set to the run's colour (straight alpha), the coverage kept as its alpha
    const sf::Vector2u size = image.getSize();
    for (unsigned int y = 0; y < size.y; y++)
    {
        for (unsigned int x = 0; x < size.x; x++)
        {
            const std::uint8_t coverage = image.getPixel({x, y}).a;
            image.setPixel({x, y}, sf::Color(color.r, color.g, color.b, static_cast<std::uint8_t>(coverage * color.a / 255)));
        }
    }
    return new SFMLTexture(image, true);
}

hb::shared::render::ITexture* SFMLTextRenderer::bake_glow(std::string_view text, const text_run& run,
                                                          const hb::shared::render::Color& color, int dilate, float blur)
{
    const timed_scope timing(*this);
    const sf::Font* font = face_font(run.face);
    if (text.empty() || !font)
        return nullptr;

    sf::Text sf_text = make_text(style_of(*font, run, 1.0f), utf8_string(text));
    sf::Image image;
    if (!rasterize_coverage(sf_text, glow_pad(dilate, blur), image))
        return nullptr;

    const sf::Vector2u size = image.getSize();
    std::vector<float> plane = coverage_plane(image);

    // Dilate by a square window, then blur with a Gaussian; the pad leaves room for both
    const auto maximum = [](float best, float sample, int) { return (std::max)(best, sample); };
    dilate = (std::max)(dilate, 0);
    filter_plane(plane, size.x, size.y, true, dilate, maximum);
    filter_plane(plane, size.x, size.y, false, dilate, maximum);
    if (blur > 0.0f)
    {
        const int radius = static_cast<int>(std::ceil(blur * 3.0f));
        std::vector<float> weights(static_cast<std::size_t>(2 * radius + 1));
        float sum = 0.0f;
        for (int k = -radius; k <= radius; k++)
        {
            const float w = std::exp(-static_cast<float>(k * k) / (2.0f * blur * blur));
            weights[static_cast<std::size_t>(k + radius)] = w;
            sum += w;
        }
        const auto gaussian = [&weights, radius, sum](float total, float sample, int k)
        {
            return total + sample * weights[static_cast<std::size_t>(k + radius)] / sum;
        };
        filter_plane(plane, size.x, size.y, true, radius, gaussian);
        filter_plane(plane, size.x, size.y, false, radius, gaussian);
    }

    for (unsigned int y = 0; y < size.y; y++)
    {
        for (unsigned int x = 0; x < size.x; x++)
        {
            const float coverage = (std::min)(plane[static_cast<std::size_t>(y) * size.x + x], 1.0f);
            image.setPixel({x, y}, sf::Color(color.r, color.g, color.b, static_cast<std::uint8_t>(coverage * static_cast<float>(color.a))));
        }
    }
    return new SFMLTexture(image, true);
}

/// <summary>A width x height plane of coverage sampled bilinearly at (x, y); zero outside it.</summary>
/// <tags>bilinear, coverage, bevel</tags>
float sample_plane(const std::vector<float>& plane, unsigned int width, unsigned int height, float x, float y)
{
    const auto at = [&](int px, int py)
    {
        if (px < 0 || py < 0 || px >= static_cast<int>(width) || py >= static_cast<int>(height))
            return 0.0f;
        return plane[static_cast<std::size_t>(py) * width + static_cast<std::size_t>(px)];
    };
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const int x0 = static_cast<int>(fx);
    const int y0 = static_cast<int>(fy);
    const float tx = x - fx;
    const float ty = y - fy;
    const float top = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * tx;
    const float bottom = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * tx;
    return top + (bottom - top) * ty;
}

hb::shared::render::ITexture* SFMLTextRenderer::bake_bevel(std::string_view text, const text_run& run, const text_bevel& bevel,
                                                           bevel_layer::type layer, int pad)
{
    const timed_scope timing(*this);
    const sf::Font* font = face_font(run.face);
    if (text.empty() || !font)
        return nullptr;

    sf::Text sf_text = make_text(style_of(*font, run, 1.0f), utf8_string(text));
    sf::Image image;
    if (!rasterize_coverage(sf_text, pad, image))
        return nullptr;

    // The fake bold: every pixel takes the most coverage found from itself to embolden px to its left
    const sf::Vector2u thin_size = image.getSize();
    const std::vector<float> thin = coverage_plane(image);
    const float embolden = (std::max)(bevel.embolden, 0.0f);
    const sf::Vector2u size(thin_size.x + static_cast<unsigned int>(std::ceil(embolden)), thin_size.y);
    std::vector<float> plane(static_cast<std::size_t>(size.x) * size.y);
    for (unsigned int y = 0; y < size.y; y++)
    {
        for (unsigned int x = 0; x < size.x; x++)
        {
            const float fx = static_cast<float>(x);
            const float fy = static_cast<float>(y);
            float coverage = sample_plane(thin, thin_size.x, thin_size.y, fx - embolden, fy);
            for (int k = 0; static_cast<float>(k) <= embolden; k++)
                coverage = (std::max)(coverage, sample_plane(thin, thin_size.x, thin_size.y, fx - static_cast<float>(k), fy));
            plane[static_cast<std::size_t>(y) * size.x + x] = coverage;
        }
    }

    image.resize(size);
    for (unsigned int y = 0; y < size.y; y++)
    {
        for (unsigned int x = 0; x < size.x; x++)
        {
            const float coverage = plane[static_cast<std::size_t>(y) * size.x + x];
            const float fx = static_cast<float>(x);
            const float fy = static_cast<float>(y);
            const float lit = std::clamp(bevel.light * (1.0f - sample_plane(plane, size.x, size.y, fx + bevel.offset, fy + bevel.offset)), 0.0f, 1.0f);
            if (layer == bevel_layer::light)
            {
                image.setPixel({x, y}, sf::Color(255, 255, 255, static_cast<std::uint8_t>(std::lround(coverage * lit * 255.0f))));
                continue;
            }
            const float dark = std::clamp(bevel.dark * (1.0f - sample_plane(plane, size.x, size.y, fx - bevel.offset, fy - bevel.offset)), 0.0f, 1.0f);
            const auto shade = static_cast<std::uint8_t>(std::lround((1.0f - dark) * (1.0f - lit) * 255.0f));
            image.setPixel({x, y}, sf::Color(shade, shade, shade, static_cast<std::uint8_t>(std::lround(coverage * 255.0f))));
        }
    }
    return new SFMLTexture(image, true);
}

// Strike glyphs are packed in rows no wider than this
constexpr int pixel_atlas_row = 512;

/// <summary>Two triangles of a textured quad: dest in target units, src in texels.</summary>
void append_quad(sf::VertexArray& quads, sf::FloatRect dest, sf::FloatRect src, sf::Color color)
{
    const sf::Vector2f d0 = dest.position;
    const sf::Vector2f d1 = dest.position + dest.size;
    const sf::Vector2f s0 = src.position;
    const sf::Vector2f s1 = src.position + src.size;
    const sf::Vertex corners[6] = {
        {{d0.x, d0.y}, color, {s0.x, s0.y}}, {{d1.x, d0.y}, color, {s1.x, s0.y}}, {{d0.x, d1.y}, color, {s0.x, s1.y}},
        {{d0.x, d1.y}, color, {s0.x, s1.y}}, {{d1.x, d0.y}, color, {s1.x, s0.y}}, {{d1.x, d1.y}, color, {s1.x, s1.y}},
    };
    for (const sf::Vertex& v : corners)
        quads.append(v);
}

int SFMLTextRenderer::load_pixel_face(const char* path, int pixel_size)
{
    if (!path || pixel_size <= 0)
        return -1;
    for (std::size_t i = 0; i < m_pixel_faces.size(); i++)
    {
        if (m_pixel_faces[i]->path == path && m_pixel_faces[i]->pixel_size == pixel_size)
            return static_cast<int>(i) + 1;
    }

    auto pf = std::make_unique<pixel_face>();
    pf->path = path;
    pf->pixel_size = pixel_size;
    pf->font = std::make_unique<sf::Font>();
    pf->bytes = open_font(*pf->font, path);
    if (!pf->bytes)
        return -1;

    // FreeType reads the same bytes as the sf::Font; the advances are the unhinted design widths, rounded, so the
    // hinting setting never moves the layout
    FT_Face opened = nullptr;
    if (!m_ft)
    {
        FT_Library library = nullptr;
        if (FT_Init_FreeType(&library) != 0)
        {
            hb::logger::error("FreeType did not start: pixel font {} not loaded", path);
            return -1;
        }
        m_ft.reset(library);
    }
    if (FT_New_Memory_Face(m_ft.get(), pf->bytes->data(), static_cast<FT_Long>(pf->bytes->size()), 0, &opened) != 0)
    {
        hb::logger::error("FreeType cannot open pixel font {}", path);
        return -1;
    }
    pf->ft.reset(opened);
    if (FT_Set_Pixel_Sizes(opened, 0, static_cast<FT_UInt>(pixel_size)) != 0)
    {
        hb::logger::error("FreeType cannot size pixel font {} at {} px", path, pixel_size);
        return -1;
    }
    bool advance_logged = false;
    for (std::size_t i = 0; i < pixel_glyph_count; i++)
    {
        const char32_t code = pixel_first_char + static_cast<char32_t>(i);
        pixel_glyph& g = pf->glyphs[i];
        g.present = code != U' ' && FT_Get_Char_Index(opened, code) != 0;
        if (!g.present)
            continue;
        if (FT_Load_Char(opened, code, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) == 0)
            g.advance = static_cast<int>(std::lround(static_cast<double>(opened->glyph->linearHoriAdvance) / 65536.0));
        else if (!advance_logged)
        {
            hb::logger::error("FreeType cannot load glyph {} of pixel font {}: its advance is 0", static_cast<unsigned>(code), path);
            advance_logged = true;
        }
    }
    // The 1:1 strike now, so the first draw does not rasterise it
    if (!strike_of(*pf, static_cast<unsigned int>(pixel_size)))
        return -1;

    m_pixel_faces.push_back(std::move(pf));
    return static_cast<int>(m_pixel_faces.size());
}

const SFMLTextRenderer::pixel_face* SFMLTextRenderer::pixel_face_at(int face_id) const
{
    if (face_id < 1 || face_id > static_cast<int>(m_pixel_faces.size()))
        return nullptr;
    return m_pixel_faces[static_cast<std::size_t>(face_id - 1)].get();
}

void SFMLTextRenderer::ft_library_release::operator()(FT_LibraryRec_* library) const
{
    FT_Done_FreeType(library);
}

void SFMLTextRenderer::ft_face_release::operator()(FT_FaceRec_* face) const
{
    FT_Done_Face(face);
}

const SFMLTextRenderer::pixel_strike* SFMLTextRenderer::strike_of(const pixel_face& face, unsigned int size) const
{
    if (const auto found = face.strikes.find(size); found != face.strikes.end())
        return &found->second;
    pixel_strike made;
    if (!build_strike(face, size, m_font_hinting, made))
    {
        hb::logger::error("Pixel font {} not rasterised at {} px", face.path, size);
        return nullptr;
    }
    return &face.strikes.emplace(size, std::move(made)).first->second;
}

bool SFMLTextRenderer::build_strike(const pixel_face& face, unsigned int size, bool hinted, pixel_strike& out)
{
    FT_Face ft = face.ft.get();
    if (!ft || FT_Set_Pixel_Sizes(ft, 0, size) != 0)
        return false;
    // Hinted is FreeType's default hinter (the face's own instructions, else the auto-hinter), as the user chose (d-143)
    const FT_Int32 flags = FT_LOAD_RENDER | FT_LOAD_NO_BITMAP | (hinted ? FT_LOAD_TARGET_NORMAL : FT_LOAD_NO_HINTING);

    std::array<std::vector<std::uint8_t>, pixel_glyph_count> coverage;
    sf::Vector2i cursor(0, 0);
    int row_height = 0;
    int atlas_width = 1;
    for (std::size_t i = 0; i < pixel_glyph_count; i++)
    {
        if (!face.glyphs[i].present || FT_Load_Char(ft, pixel_first_char + static_cast<FT_ULong>(i), flags) != 0)
            continue;
        const FT_GlyphSlot slot = ft->glyph;
        const FT_Bitmap& bitmap = slot->bitmap;
        const sf::Vector2i bitmap_size(static_cast<int>(bitmap.width), static_cast<int>(bitmap.rows));
        if (bitmap.pixel_mode != FT_PIXEL_MODE_GRAY || bitmap_size.x <= 0 || bitmap_size.y <= 0)
            continue;
        if (cursor.x > 0 && cursor.x + bitmap_size.x > pixel_atlas_row)
        {
            cursor = {0, cursor.y + row_height + 1};
            row_height = 0;
        }
        strike_glyph& g = out.glyphs[i];
        g.rect = sf::IntRect(cursor, bitmap_size);
        g.offset = {slot->bitmap_left, -slot->bitmap_top};
        sf::Vector2i ink_min = bitmap_size;
        sf::Vector2i ink_max(-1, -1);
        std::vector<std::uint8_t>& cells = coverage[i];
        cells.reserve(static_cast<std::size_t>(bitmap_size.x) * static_cast<std::size_t>(bitmap_size.y));
        for (int y = 0; y < bitmap_size.y; y++)
        {
            const unsigned char* row = bitmap.buffer + static_cast<std::ptrdiff_t>(y) * bitmap.pitch;
            for (int x = 0; x < bitmap_size.x; x++)
            {
                cells.push_back(row[x]);
                if (row[x] < 128)
                    continue;
                ink_min = {(std::min)(ink_min.x, x), (std::min)(ink_min.y, y)};
                ink_max = {(std::max)(ink_max.x, x), (std::max)(ink_max.y, y)};
            }
        }
        if (ink_max.x >= 0)
            g.ink = sf::IntRect(ink_min, ink_max - ink_min + sf::Vector2i(1, 1));
        cursor.x += bitmap_size.x + 1;
        row_height = (std::max)(row_height, bitmap_size.y);
        atlas_width = (std::max)(atlas_width, cursor.x);
    }

    sf::Image atlas(sf::Vector2u(static_cast<unsigned int>(atlas_width), static_cast<unsigned int>(cursor.y + row_height + 1)),
                    sf::Color(255, 255, 255, 0));
    for (std::size_t i = 0; i < pixel_glyph_count; i++)
    {
        const sf::IntRect rect = out.glyphs[i].rect;
        for (int y = 0; y < rect.size.y; y++)
        {
            for (int x = 0; x < rect.size.x; x++)
            {
                const std::uint8_t alpha = coverage[i][static_cast<std::size_t>(y) * static_cast<std::size_t>(rect.size.x) + static_cast<std::size_t>(x)];
                atlas.setPixel({static_cast<unsigned int>(rect.position.x + x), static_cast<unsigned int>(rect.position.y + y)},
                               sf::Color(255, 255, 255, alpha));
            }
        }
    }
    if (!out.atlas.loadFromImage(atlas))
        return false;
    out.atlas.setSmooth(false);
    return true;
}

void SFMLTextRenderer::set_font_hinting(bool on)
{
    if (on == m_font_hinting)
        return;
    // Glyphs queued from the strikes dropped here draw first
    if (m_renderer)
        m_renderer->flush_ui_batch();
    m_font_hinting = on;
    for (const auto& face : m_pixel_faces)
    {
        face->strikes.clear();
        (void)strike_of(*face, static_cast<unsigned int>(face->pixel_size));
    }
}

const SFMLTextRenderer::pixel_glyph* SFMLTextRenderer::pixel_glyph_for(const pixel_face& face, char c)
{
    const auto code = static_cast<unsigned char>(c);
    if (code < pixel_first_char || code >= pixel_first_char + pixel_glyph_count)
        return nullptr;
    const pixel_glyph& g = face.glyphs[code - pixel_first_char];
    return g.present ? &g : nullptr;
}

template <typename Visit>
int SFMLTextRenderer::for_each_pixel_glyph(const pixel_face& face, std::string_view text, const pixel_run& run, Visit visit)
{
    int pen = 0;
    for (const char c : text)
    {
        const pixel_glyph* g = pixel_glyph_for(face, c);
        if (!g)
        {
            pen += run.space_advance;
            continue;
        }
        visit(c, *g, pen);
        pen += g->advance;
    }
    return pen;
}

int SFMLTextRenderer::measure_pixel_run(std::string_view text, const pixel_run& run) const
{
    const timed_scope timing(*this);
    const pixel_face* face = pixel_face_at(run.face);
    if (!face)
        return 0;
    return for_each_pixel_glyph(*face, text, run, [](char, const pixel_glyph&, int) {});
}

ink_box SFMLTextRenderer::measure_pixel_ink(std::string_view text, const pixel_run& run) const
{
    const timed_scope timing(*this);
    const pixel_face* face = pixel_face_at(run.face);
    const pixel_strike* strike = face ? strike_of(*face, static_cast<unsigned int>(face->pixel_size)) : nullptr;
    if (!strike)
        return {};
    bool any = false;
    ink_box box;
    for_each_pixel_glyph(*face, text, run, [&](char c, const pixel_glyph&, int pen)
    {
        const strike_glyph& g = strike->glyphs[static_cast<unsigned char>(c) - pixel_first_char];
        if (g.ink.size.x <= 0)
            return;
        const sf::Vector2i origin(pen + g.offset.x + g.ink.position.x, run.baseline + g.offset.y + g.ink.position.y);
        const ink_box glyph{static_cast<float>(origin.x), static_cast<float>(origin.y),
                            static_cast<float>(origin.x + g.ink.size.x), static_cast<float>(origin.y + g.ink.size.y)};
        box = any ? ink_box{(std::min)(box.left, glyph.left), (std::min)(box.top, glyph.top),
                            (std::max)(box.right, glyph.right), (std::max)(box.bottom, glyph.bottom)}
                  : glyph;
        any = true;
    });
    return box;
}

void SFMLTextRenderer::draw_pixel_run(int x, float y, int dx, int dy, std::string_view text, const pixel_run& run,
                                      const hb::shared::render::Color& color, hb::shared::render::BlendMode blend)
{
    const timed_scope timing(*this);
    sf::RenderTarget* target = m_renderer ? m_renderer->get_current_target() : nullptr;
    const pixel_face* face = pixel_face_at(run.face);
    if (!face || !target)
        return;

    const sf::Color fill(color.r, color.g, color.b, color.a);
    sf::RenderStates states(blend == hb::shared::render::BlendMode::Additive ? sf::BlendAdd : sf::BlendAlpha);
    // One array for every call (up to four per shadowed string a frame): clear() keeps its capacity
    sf::VertexArray& quads = m_pixel_quads;
    quads.clear();
    const float scale = m_renderer->text_scale();

    if (std::abs(scale - 1.0f) < 0.001f)
    {
        // 1:1 (and the world pass): the face's own strike on whole logical pixels, as the bitmap glyphs drew
        const pixel_strike* strike = strike_of(*face, static_cast<unsigned int>(face->pixel_size));
        if (!strike)
            return;
        const int whole_y = static_cast<int>(std::floor(y));
        for_each_pixel_glyph(*face, text, run, [&](char c, const pixel_glyph&, int pen)
        {
            const strike_glyph& g = strike->glyphs[static_cast<unsigned char>(c) - pixel_first_char];
            if (g.rect.size.x <= 0)
                return;
            const sf::Vector2f pos(static_cast<float>(x + dx + pen + g.offset.x),
                                   static_cast<float>(whole_y + dy + run.baseline + g.offset.y));
            append_quad(quads, sf::FloatRect(pos, sf::Vector2f(g.rect.size)), sf::FloatRect(g.rect), fill);
        });
        states.texture = &strike->atlas;
    }
    else
    {
        // Scaled: the strike at the output resolution, each glyph drawn at 1/scale (one texel per output pixel), its
        // pen position (whole logical px) snapped to a whole output pixel; the baseline is the same for every glyph.
        // A strike is kept per size: only the few UI scales a session uses (one per window size) reach here
        const unsigned int size = fitted_size(*face->font, static_cast<unsigned int>(face->pixel_size), scale);
        const pixel_strike* strike = strike_of(*face, size);
        if (!strike)
            return;
        const sf::Vector2f shift = output_shift(dx, dy);
        for_each_pixel_glyph(*face, text, run, [&](char c, const pixel_glyph&, int pen)
        {
            const strike_glyph& g = strike->glyphs[static_cast<unsigned char>(c) - pixel_first_char];
            if (g.rect.size.x <= 0)
                return;
            const sf::Vector2f origin = m_renderer->snap_to_output_pixel(
                {static_cast<float>(x + pen), y + static_cast<float>(run.baseline)}) + shift;
            append_quad(quads, sf::FloatRect(origin + sf::Vector2f(g.offset) / scale, sf::Vector2f(g.rect.size) / scale),
                        sf::FloatRect(g.rect), fill);
        });
        states.texture = &strike->atlas;
    }

    if (quads.getVertexCount() > 0)
        m_renderer->queue_triangles(*target, &quads[0], quads.getVertexCount(), states, true);
}

void SFMLTextRenderer::draw_text_aligned(int x, int y, int width, int height, std::string_view text, const hb::shared::render::Color& color,
                                        Align alignment, int fontSize, font_weight::type weight, bool solid_edge)
{
    const timed_scope timing(*this);
    draw_text_aligned_offset(x, y, width, height, 0, 0, text, color, alignment, fontSize, weight, solid_edge);
}

void SFMLTextRenderer::draw_text_aligned_offset(int x, int y, int width, int height, int dx, int dy, std::string_view text,
                                               const hb::shared::render::Color& color, Align alignment, int fontSize,
                                               font_weight::type weight, bool solid_edge)
{
    const timed_scope timing(*this);
    sf::RenderTarget* target = m_renderer ? m_renderer->get_current_target() : nullptr;
    if (!m_fontLoaded || !target)
        return;

    // Placement uses the logical-size metrics, so aligned text lands exactly where it did at 800x600
    const text_run run{0, static_cast<int>(resolve_font_size(fontSize)), 0.0f, weight};
    const sf::String decoded = utf8_string(text);
    const glyph_style layout = style_of(m_font, run, 1.0f);
    sf::FloatRect bounds = ink_of(make_text(layout, decoded), layout);
    const float scale = drawn_scale();
    const glyph_style style = scale == 1.0f ? layout : style_of(m_font, run, scale);
    const sf::FloatRect drawn = scale == 1.0f ? bounds : ink_of(make_text(style, decoded), style);
    // A weight's drawn width is not its 1:1 one scaled: the semi-bold's copy is a whole output pixel at any scale
    if (weight != font_weight::regular)
        bounds.size.x = drawn.size.x / scale;

    uint8_t hAlign = alignment & Align::HMask;
    uint8_t vAlign = alignment & Align::VMask;

    float drawX = static_cast<float>(x) - bounds.position.x;
    if (hAlign == Align::HCenter)
        drawX = static_cast<float>(x) + (static_cast<float>(width) - bounds.size.x) / 2.0f - bounds.position.x;
    else if (hAlign == Align::Right)
        drawX = static_cast<float>(x + width) - bounds.size.x - bounds.position.x;

    // A vertical centre is the capitals', whatever the string's own ink
    float drawY = static_cast<float>(y) - bounds.position.y;
    if (vAlign == Align::VCenter)
        drawY = static_cast<float>(y) + static_cast<float>(height) / 2.0f - cap_middle_of(style) / scale;
    else if (vAlign == Align::Bottom)
        drawY = static_cast<float>(y + height) - bounds.size.y - bounds.position.y;

    int pixelX = static_cast<int>(drawX + 0.5f);
    const float pixelY = vAlign == Align::VCenter && scale != 1.0f ? drawY : static_cast<float>(static_cast<int>(drawY + 0.5f));

    // The ink starts where it does at 1:1: the size drawn can have another first-glyph bearing, and by the 1:1 one the
    // ink started up to a px left of its box
    float draw_x = static_cast<float>(pixelX);
    if (scale != 1.0f)
    {
        draw_x += bounds.position.x - drawn.position.x / scale;
        if (solid_edge && hAlign == Align::Left)
            draw_x -= static_cast<float>(solid_inset_of(make_text(style, decoded), style).left) / scale;
    }

    draw_styled(*target, style, decoded, draw_x, pixelY, output_shift(dx, dy),
                sf::Color(color.r, color.g, color.b), hb::shared::render::BlendMode::Alpha);
}

void SFMLTextRenderer::begin_batch()
{
}

void SFMLTextRenderer::end_batch()
{
}

void SFMLTextRenderer::set_text_timing(bool on)
{
    m_timing = on;
}

ITextRenderer::text_stats SFMLTextRenderer::get_text_stats() const
{
    return m_text_stats;
}

SFMLTextRenderer::timed_scope::timed_scope(const SFMLTextRenderer& owner)
    : m_owner(owner)
{
    if (!owner.m_timing)
        return;
    m_counted = true;
    m_outer = owner.m_call_depth++ == 0;
    if (m_outer)
        m_start = std::chrono::steady_clock::now();
}

SFMLTextRenderer::timed_scope::~timed_scope()
{
    if (!m_counted)
        return;
    --m_owner.m_call_depth;
    if (m_outer)
        m_owner.m_text_stats.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_start).count();
}

} // namespace hb::shared::text
