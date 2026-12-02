#include "sfml_texture.h"
#include <SFML/Graphics/Image.hpp>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

void bleed_transparent_rgb(sf::Image& image, unsigned int rings)
{
    const sf::Vector2u size = image.getSize();
    const std::uint8_t* const source = image.getPixelsPtr();
    if (rings == 0 || size.x == 0 || size.y == 0 || !source)
        return;
    const std::size_t width = size.x;
    const std::size_t height = size.y;
    const std::size_t count = width * height;

    // A fully opaque or fully transparent image has nothing to bleed: settle that before allocating anything
    std::size_t visible_count = 0;
    for (std::size_t i = 0; i < count; ++i)
        visible_count += source[i * 4 + 3] > 0;
    if (visible_count == 0 || visible_count == count)
        return;

    // Work on a copy framed by a one-texel border: neighbour lookups are a fixed index step with no bounds checks,
    // and one index addresses a texel's state and its pixel. Raw pointers in the loops keep a Debug build's checked
    // vector access out of a load that runs on the game thread.
    enum : std::uint8_t { empty, known, queued, border };  // known: visible or filled; queued: in the ring being filled
    const std::size_t stride = width + 2;
    std::vector<std::uint8_t> state_buffer(stride * (height + 2), border);
    std::vector<std::uint8_t> pixel_buffer(state_buffer.size() * 4);
    std::uint8_t* const state = state_buffer.data();
    std::uint8_t* const pixels = pixel_buffer.data();
    static_assert(empty == 0 && known == 1, "a texel's first state is its visibility");
    for (std::size_t y = 0; y < height; ++y)
    {
        const std::uint8_t* row = source + y * width * 4;
        const std::size_t first = (y + 1) * stride + 1;
        std::copy(row, row + width * 4, pixels + first * 4);
        for (std::size_t x = 0; x < width; ++x)
            state[first + x] = row[x * 4 + 3] > 0;
    }

    // The first ring: empty texels with a known 8-neighbour. A row's column flags (known in the row above, at or
    // below) make the test three loads per texel, and one rarely taken branch
    std::vector<std::uint32_t> ring;
    std::vector<std::uint8_t> column_known_buffer(stride);
    std::uint8_t* const column_known = column_known_buffer.data();
    for (std::size_t y = 1; y <= height; ++y)
    {
        const std::uint8_t* above = state + (y - 1) * stride;
        std::uint8_t* row_state = state + y * stride;
        const std::uint8_t* below = row_state + stride;
        for (std::size_t x = 0; x < stride; ++x)
            column_known[x] = (above[x] == known) | (row_state[x] == known) | (below[x] == known);
        for (std::size_t x = 1; x <= width; ++x)
        {
            if ((row_state[x] == empty) & (column_known[x - 1] | column_known[x] | column_known[x + 1]))
            {
                row_state[x] = queued;
                ring.push_back(static_cast<std::uint32_t>(y * stride + x));
            }
        }
    }

    const std::ptrdiff_t row_step = static_cast<std::ptrdiff_t>(stride);
    const std::array<std::ptrdiff_t, 8> neighbours = {
        -row_step - 1, -row_step, -row_step + 1, -1, 1, row_step - 1, row_step, row_step + 1};
    std::vector<std::uint32_t> next_ring;
    for (unsigned int filled = 1; !ring.empty(); ++filled)
    {
        // Means read only known texels and the ring is marked known only once all of it is written, so the fill
        // order within a ring does not matter
        for (const std::uint32_t p : ring)
        {
            unsigned int sum[3] = {};
            unsigned int known_count = 0;
            for (const std::ptrdiff_t step : neighbours)
            {
                const std::size_t n = p + step;
                if (state[n] != known)
                    continue;
                sum[0] += pixels[n * 4];
                sum[1] += pixels[n * 4 + 1];
                sum[2] += pixels[n * 4 + 2];
                ++known_count;
            }
            for (std::size_t c = 0; c < 3; ++c)
                pixels[p * 4 + c] = static_cast<std::uint8_t>((sum[c] + known_count / 2) / known_count);
        }
        for (const std::uint32_t p : ring)
            state[p] = known;
        if (filled == rings)
            break;

        next_ring.clear();
        for (const std::uint32_t p : ring)
        {
            for (const std::ptrdiff_t step : neighbours)
            {
                const std::size_t n = p + step;
                if (state[n] == empty)
                {
                    state[n] = queued;
                    next_ring.push_back(static_cast<std::uint32_t>(n));
                }
            }
        }
        ring.swap(next_ring);
    }

    // Drop the border in place: each row moves to a lower address, so a forward pass never overwrites a row it has
    // yet to move
    for (std::size_t y = 0; y < height; ++y)
    {
        const std::uint8_t* row = pixels + ((y + 1) * stride + 1) * 4;
        std::copy(row, row + width * 4, pixels + y * width * 4);
    }
    image.resize(size, pixels);
}

SFMLTexture::SFMLTexture(uint16_t width, uint16_t height)
    : m_width(width)
    , m_height(height)
    , m_image_mode(false)
{
    if (!m_texture.resize({width, height}))
    {
    }

    if (!m_renderTexture.resize({width, height}))
    {
    }

    // Initialize render texture to black
    m_renderTexture.clear(sf::Color::Black);
    m_renderTexture.display();
}

/// <summary>Image mode constructor: loaded from a pre-existing image; smooth adds bilinear filtering and mipmaps.</summary>
/// <tags>texture mipmaps, image upload</tags>
SFMLTexture::SFMLTexture(const sf::Image& image, bool smooth)
    : m_width(static_cast<uint16_t>(image.getSize().x))
    , m_height(static_cast<uint16_t>(image.getSize().y))
    , m_image_mode(true)
{
    m_texture = sf::Texture(image);
    m_texture.setSmooth(smooth);
    // Mipmaps are a quality improvement only; without them the texture still draws.
    // A nearest texture has none, so minified draws never blend atlas neighbours in.
    if (smooth)
    {
        [[maybe_unused]] const bool mipmapped = m_texture.generateMipmap();
    }
}

/// <summary>The one release hook (set_release_hook).</summary>
static std::function<void(const sf::Texture&)>& release_hook()
{
    static std::function<void(const sf::Texture&)> hook;
    return hook;
}

void SFMLTexture::set_release_hook(std::function<void(const sf::Texture&)> hook)
{
    release_hook() = std::move(hook);
}

void SFMLTexture::release(const sf::Texture& texture)
{
    if (release_hook())
        release_hook()(texture);
}

SFMLTexture::~SFMLTexture()
{
    release(get_display_texture());
}

bool SFMLTexture::write_pixels(int x, int y, int w, int h, const std::uint8_t* rgba)
{
    if (!m_image_mode || !rgba || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > m_width || y + h > m_height)
        return false;
    m_texture.update(rgba, {static_cast<unsigned int>(w), static_cast<unsigned int>(h)},
                     {static_cast<unsigned int>(x), static_cast<unsigned int>(y)});
    return true;
}

uint16_t SFMLTexture::get_width() const
{
    return m_width;
}

uint16_t SFMLTexture::get_height() const
{
    return m_height;
}

const sf::Texture& SFMLTexture::get_display_texture() const
{
    if (m_image_mode)
    {
        return m_texture;
    }
    return m_renderTexture.getTexture();
}

void SFMLTexture::begin_render()
{
}

void SFMLTexture::end_render()
{
    if (m_image_mode)
    {
        return;
    }
    m_renderTexture.display();
}

void SFMLTexture::set_view(float origin_x, float origin_y, float width, float height)
{
    if (m_image_mode)
    {
        return;
    }
    sf::View view(sf::FloatRect({origin_x, origin_y}, {width, height}));
    m_renderTexture.setView(view);
}

void SFMLTexture::reset_view()
{
    if (m_image_mode)
    {
        return;
    }
    m_renderTexture.setView(m_renderTexture.getDefaultView());
}

void* SFMLTexture::get_render_surface()
{
    if (m_image_mode)
    {
        return nullptr;
    }
    return &m_renderTexture;
}

void SFMLTexture::clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    if (m_image_mode)
    {
        return;
    }
    m_renderTexture.clear(sf::Color(r, g, b, a));
}

void SFMLTexture::set_smooth(bool smooth)
{
    // Quads already queued from it keep the sampling they were queued with
    if (release_hook())
        release_hook()(get_display_texture());
    if (m_image_mode)
    {
        m_texture.setSmooth(smooth);
    }
    else
    {
        m_renderTexture.setSmooth(smooth);
    }
}
