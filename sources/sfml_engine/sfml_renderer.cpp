// sfml_renderer.cpp: SFML renderer implementation

#include "sfml_renderer.h"
#include "sfml_window.h"
#include "sfml_sprite.h"
#include "renderer_factory.h"
#include "log.h"
#include "precise_sleep.h"
#include <SFML/Graphics/Image.hpp>
#include "text_renderer.h"
#include <SFML/Graphics/Sprite.hpp>
#include <SFML/Graphics/RectangleShape.hpp>
#include <SFML/Graphics/ConvexShape.hpp>
#include <SFML/Graphics/Texture.hpp>
#include <SFML/Graphics/View.hpp>
#include <SFML/OpenGL.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Fragment shader: adds a flat color offset to each pixel before output.
// Matches DDraw PutTransSpriteRGB: dest += clamp(src + (r, g, b))
static constexpr const char* ADDITIVE_OFFSET_FRAG_SRC = R"glsl(
uniform sampler2D texture;
uniform vec3 colorOffset;

void main()
{
    vec4 pixel = texture2D(texture, gl_TexCoord[0].xy);
    if (pixel.a < 0.01) discard;
    pixel.rgb = clamp(pixel.rgb + colorOffset, 0.0, 1.0);
    pixel.a *= gl_Color.a;
    gl_FragColor = pixel;
}
)glsl";

// Fragment shader: the anti-aliased sample (HH-0206), after Helbreath-SDL's banded_sample (HB-0396). Every texel
// seam gets a blend band, eased by smoothstep below full strength: band.x output px plus band.y texels, at most
// max_band texels (one art pixel: 1 for UI art, the world supersample for the world target). The band is a box that
// wide centred on the output pixel, so it treats every seam alike and needs no art-pixel grid: art drawn on any
// texel (the ground at the camera's sub-pixel origin, an entity on whole pixels) is smoothed the same. Every tap is
// premultiplied, so a transparent neighbour never darkens an edge. An axis not magnified starts from a one-texel
// band, not eased (plain linear at 0%). Drawn with each art pixel 1:1 or smaller it is the texture's own sampling;
// it is never nearest (d-050).
static constexpr const char* aa_sample_frag_src = R"glsl(
uniform sampler2D texture;
uniform vec2 texture_size;
uniform vec2 band;
uniform float max_band;
uniform float ease;

const float magnified_below = 0.99;
const float base_level_bias = -16.0;

vec4 premultiplied(vec2 texel)
{
    vec4 c = texture2D(texture, texel / texture_size, base_level_bias);
    return vec4(c.rgb * c.a, c.a);
}

// The shares of the texels before, at and after `position` along one axis under a box `width` texels wide (at most
// 2) centred on it. Each side's share is at most a half; eased, it follows smoothstep, which at a width of one
// texel or less is the eased seam ramp of the one seam the box crosses.
vec3 box_weights(float position, float width, float eased)
{
    float from_edge = fract(position);
    float half_width = 0.5 * width;
    float before = clamp(half_width - from_edge, 0.0, 1.0) / width;
    float after = clamp(from_edge + half_width - 1.0, 0.0, 1.0) / width;
    before = mix(before, smoothstep(0.0, 1.0, before), eased);
    after = mix(after, smoothstep(0.0, 1.0, after), eased);
    return vec3(before, 1.0 - before - after, after);
}

vec4 box_row(vec2 centre, vec3 w)
{
    return w.x * premultiplied(centre - vec2(1.0, 0.0)) + w.y * premultiplied(centre)
         + w.z * premultiplied(centre + vec2(1.0, 0.0));
}

void main()
{
    vec2 uv = gl_TexCoord[0].xy;
    vec4 plain = texture2D(texture, uv);
    vec2 texel = uv * texture_size;

    vec2 per_pixel = max(fwidth(texel), vec2(1.0e-5));
    vec2 magnified = step(per_pixel, vec2(magnified_below));
    vec2 one_pixel = mix(vec2(1.0), per_pixel, magnified);
    vec2 width = min(band.x * one_pixel + band.y, vec2(max_band));
    vec2 eased = magnified * ease;
    vec3 wx = box_weights(texel.x, width.x, eased.x);
    vec3 wy = box_weights(texel.y, width.y, eased.y);
    vec2 centre = floor(texel) + 0.5;
    vec4 result = wy.x * box_row(centre - vec2(0.0, 1.0), wx) + wy.y * box_row(centre, wx)
                + wy.z * box_row(centre + vec2(0.0, 1.0), wx);

    vec4 straight = result.a > 0.0 ? vec4(result.rgb / result.a, result.a) : vec4(0.0);
    bool pass_through = all(greaterThanEqual(per_pixel, vec2(magnified_below * max_band)));
    gl_FragColor = (pass_through ? plain : straight) * gl_Color;
}
)glsl";

#include "platform_headers.h"

#ifdef _WIN32
#include <dxgi.h>
#pragma comment(lib, "dxgi.lib")
#endif

SFMLRenderer::SFMLRenderer()
    : m_render_window(nullptr)
    , m_texturesCreated(false)
    , m_target(&m_world_target)
    , m_in_world(false)
    , m_width(640)  // Default, updated in CreateRenderTextures
    , m_height(480) // Default, updated in CreateRenderTextures
    , m_fullscreen(false)
    , m_fullscreen_stretch(false)
    , m_fps_limit(0.0)
    , m_frame_deadline(std::chrono::steady_clock::now())
    , m_frame_period(std::chrono::steady_clock::duration::zero())
    , m_fps(0)
    , m_framesThisSecond(0)
    , m_delta_time(0.0)
    , m_fps_accumulator(0.0)
    , m_lastPresentedFrameTime(std::chrono::steady_clock::now())
    , m_ambient_light_level(1)
{
    m_world_clip = hb::shared::render::unbounded_clip;
    m_screen_clip = m_world_clip;
    // A texture freed or re-filtered with UI quads still queued from it: draw them first
    SFMLTexture::set_release_hook([this](const sf::Texture& texture)
    {
        const auto first = m_ui_batch.runs.begin();
        const auto last = first + static_cast<std::ptrdiff_t>(m_ui_batch.run_count);
        if (std::any_of(first, last, [&texture](const ui_run& run) { return run.texture == &texture; }))
            flush_ui_batch();
    });
}

SFMLRenderer::~SFMLRenderer()
{
    SFMLTexture::set_release_hook({});
    shutdown();
}

#ifdef _WIN32
/// <summary>Enumerates the GPUs and logs their VRAM; returns the index of the GPU with the most dedicated VRAM.</summary>
/// <tags>gpu, vram, log, startup</tags>
static void LogGPUInfo()
{
    IDXGIFactory* factory = nullptr;
    HRESULT hr = CreateDXGIFactory(__uuidof(IDXGIFactory), (void**)&factory);
    if (FAILED(hr) || !factory)
    {
        printf("[GPU] Failed to create DXGI factory\n");
        return;
    }

    printf("[GPU] Enumerating available graphics adapters:\n");

    IDXGIAdapter* adapter = nullptr;
    UINT adapterIndex = 0;
    UINT bestAdapterIndex = 0;
    SIZE_T maxDedicatedVRAM = 0;

    while (factory->EnumAdapters(adapterIndex, &adapter) != DXGI_ERROR_NOT_FOUND)
    {
        DXGI_ADAPTER_DESC desc;
        if (SUCCEEDED(adapter->GetDesc(&desc)))
        {
            char adapterName[128];
            WideCharToMultiByte(CP_ACP, 0, desc.Description, -1, adapterName, sizeof(adapterName), nullptr, nullptr);

            SIZE_T dedicatedVRAM_MB = desc.DedicatedVideoMemory / (1024 * 1024);
            SIZE_T sharedVRAM_MB = desc.SharedSystemMemory / (1024 * 1024);

            printf("[GPU]   Adapter %u: %s\n", adapterIndex, adapterName);
            printf("[GPU]     Dedicated VRAM: %zu MB\n", dedicatedVRAM_MB);
            printf("[GPU]     Shared Memory:  %zu MB\n", sharedVRAM_MB);

            if (desc.DedicatedVideoMemory > maxDedicatedVRAM)
            {
                maxDedicatedVRAM = desc.DedicatedVideoMemory;
                bestAdapterIndex = adapterIndex;
            }
        }
        adapter->Release();
        adapterIndex++;
    }

    if (adapterIndex > 0 && maxDedicatedVRAM > 0)
    {
        printf("[GPU] Adapter with most VRAM: Adapter %u (%zu MB)\n", bestAdapterIndex, maxDedicatedVRAM / (1024 * 1024));
        printf("[GPU] Note: NvOptimusEnablement and AmdPowerXpressRequestHighPerformance exports are set to prefer discrete GPU\n");
    }

    factory->Release();
}
#endif

bool SFMLRenderer::init(hb::shared::types::NativeWindowHandle hWnd)
{
#ifdef _WIN32
    LogGPUInfo();
#endif

    return true;
}

bool SFMLRenderer::CreateRenderTextures()
{
    if (m_texturesCreated)
        return true;

    m_width = RENDER_LOGICAL_WIDTH();
    m_height = RENDER_LOGICAL_HEIGHT();
    m_world_clip = hb::shared::render::unbounded_clip;
    m_screen_clip = m_world_clip;

    // Create the world render texture at logical size; begin_world grows it for a larger world rect
    // A new context gets another try at a supersampled target
    m_world_supersample = 1;
    m_world_supersample_limit = max_world_supersample;
    if (!m_world_target.resize({static_cast<unsigned int>(m_width + world_margin), static_cast<unsigned int>(m_height + world_margin)}))
    {
        printf("[ERROR] SFMLRenderer::CreateRenderTextures - Failed to create world target\n");
        return false;
    }

    m_world_target.setSmooth(false);

    m_world_target.setRepeated(false);

    // Set explicit views to ensure 1:1 pixel mapping and prevent edge artifacts The view must match exactly the
    // surface dimensions.
    sf::View world_view(sf::FloatRect({0.f, 0.f}, {static_cast<float>(m_width), static_cast<float>(m_height)}));
    m_world_target.setView(world_view);

    m_world_target.clear(sf::Color::Transparent);
    m_world_target.display();

    m_additive_offset_shader_loaded = m_additive_offset_shader.loadFromMemory(
        ADDITIVE_OFFSET_FRAG_SRC, sf::Shader::Type::Fragment);
    if (m_additive_offset_shader_loaded)
    {
        m_additive_offset_shader.setUniform("texture", sf::Shader::CurrentTexture);
        printf("[Shader] Additive offset shader loaded successfully\n");
    }
    else
    {
        printf("[Shader] WARNING: Failed to load additive offset shader (glare will degrade to plain additive)\n");
    }

    load_aa_shaders();

    m_texturesCreated = true;
    return true;
}

const sf::Shader* SFMLRenderer::get_additive_offset_shader() const
{
    return m_additive_offset_shader_loaded ? &m_additive_offset_shader : nullptr;
}

void SFMLRenderer::load_aa_shaders()
{
    m_aa_shaders_loaded = sf::Shader::isAvailable()
        && m_world_aa_shader.loadFromMemory(aa_sample_frag_src, sf::Shader::Type::Fragment)
        && m_ui_aa_shader.loadFromMemory(aa_sample_frag_src, sf::Shader::Type::Fragment);
    if (!m_aa_shaders_loaded)
    {
        // The closest choice left at every strength: the plain bilinear world composite and UI draws (d-050).
        hb::logger::warn("Anti-aliasing shader unavailable: the world and UI draw plain bilinear at every strength");
        return;
    }
    for (sf::Shader* shader : {&m_world_aa_shader, &m_ui_aa_shader})
        shader->setUniform("texture", sf::Shader::CurrentTexture);
    // UI art: one texel per art pixel, always eased (its 100% draws without the shader).
    m_ui_aa_shader.setUniform("ease", 1.0f);
    m_ui_aa_shader.setUniform("max_band", 1.0f);
    m_ui_aa_texture_size = {};
    update_aa_uniforms();
}

sf::Glsl::Vec2 SFMLRenderer::aa_band(int strength, float art_pixel_texels)
{
    // (1 - s) output px plus s of an art pixel: 0% the one-px seam, 100% a whole art pixel
    constexpr float percent_per_unit = 100.0f;
    const float s = static_cast<float>(strength) / percent_per_unit;
    return {1.0f - s, s * art_pixel_texels};
}

void SFMLRenderer::update_aa_uniforms()
{
    if (!m_aa_shaders_loaded)
        return;
    // The world's 100% blends linearly over one game pixel at every seam: for art on the game-pixel grid that is
    // plain bilinear of the logical-size world.
    // Its band waits for end_world, which knows the supersample.
    m_world_aa_shader.setUniform("ease", m_anti_aliasing.world >= hb::shared::render::aa_strength_full ? 0.0f : 1.0f);
    m_ui_aa_shader.setUniform("band", aa_band(m_anti_aliasing.ui, 1.0f));
}

void SFMLRenderer::set_anti_aliasing(const hb::shared::render::anti_aliasing& strengths)
{
    m_anti_aliasing = {hb::shared::render::snap_aa_strength(strengths.world),
                       hb::shared::render::snap_aa_strength(strengths.ui)};
    update_aa_uniforms();
}

const sf::Shader* SFMLRenderer::ui_aa_shader(const sf::Texture& texture)
{
    if (!m_aa_shaders_loaded || m_anti_aliasing.ui >= hb::shared::render::aa_strength_full)
        return nullptr;
    if (texture.getSize() != m_ui_aa_texture_size)
    {
        m_ui_aa_texture_size = texture.getSize();
        m_ui_aa_shader.setUniform("texture_size", sf::Glsl::Vec2(sf::Vector2f(m_ui_aa_texture_size)));
    }
    return &m_ui_aa_shader;
}

sf::FloatRect SFMLRenderer::inset_source(sf::FloatRect src, sf::Vector2u texture_size)
{
    // Pull in by half a texel each edge that lies inside the texture (an edge on the texture's border is
    // already clamped to it), keeping a mirrored rect's sign; an edge pair closer than a texel meets in the middle
    const auto inset_axis = [](float& start, float& length, float limit)
    {
        const bool mirrored = length < 0.0f;
        const float lo = mirrored ? start + length : start;
        const float hi = mirrored ? start : start + length;
        float lo_in = lo > 0.0f ? lo + 0.5f : lo;
        float hi_in = hi < limit ? hi - 0.5f : hi;
        if (lo_in > hi_in)
            lo_in = hi_in = (lo + hi) / 2.0f;
        start = mirrored ? hi_in : lo_in;
        length = mirrored ? lo_in - hi_in : hi_in - lo_in;
    };
    inset_axis(src.position.x, src.size.x, static_cast<float>(texture_size.x));
    inset_axis(src.position.y, src.size.y, static_cast<float>(texture_size.y));
    return src;
}

void SFMLRenderer::SetRenderWindow(sf::RenderWindow* window)
{
    // The old window may be gone already: a batch queued for it is dropped, never drawn
    discard_ui_batch();
    m_render_window = window;
    m_vsync_window_changed = true;  // a new context: the next set_vsync_watch judges vsync afresh
    if (!window)
        m_in_world = false;  // No window to composite onto; route_to_screen falls back to the world target

    // A recreated window (display mode change) can leave the render textures invalid: rebuild them
    if (window && m_texturesCreated)
    {
        const sf::Vector2u world_size = m_world_target.getSize();
        if (world_size.x == 0 || world_size.y == 0)
            m_texturesCreated = false;
    }

    // Create render textures now that we have an OpenGL context
    if (window && !m_texturesCreated)
    {
        CreateRenderTextures();
    }

    refresh_routing();
}

/// <summary>Recomputes the output rects and re-points screen-space draws at the (new) window.</summary>
/// <tags>window resize, letterbox, mouse mapping</tags>
/// <remarks>The window or its size may have changed. An open world pass keeps its target; end_world uses the new rects.</remarks>
void SFMLRenderer::refresh_routing()
{
    update_output_rects();
    if (!m_in_world)
        route_to_screen();
}

void SFMLRenderer::shutdown()
{
}

void SFMLRenderer::set_fullscreen(bool fullscreen)
{
    m_fullscreen = fullscreen;
}

bool SFMLRenderer::is_fullscreen() const
{
    return m_fullscreen;
}

void SFMLRenderer::set_fullscreen_stretch(bool stretch)
{
    m_fullscreen_stretch = stretch;
}

bool SFMLRenderer::is_fullscreen_stretch() const
{
    return m_fullscreen_stretch;
}

void SFMLRenderer::SetFramerateLimit(double rate_hz, bool background)
{
    m_requested_fps_limit = rate_hz > 0.0 ? rate_hz : 0.0;
    m_background_cap = background && m_requested_fps_limit > 0.0;
    apply_frame_cap();
}

/// <summary>Starts or restarts the vsync watch for a vsync state, monitor refresh rate or new window.</summary>
/// <tags>vsync, frame pacing, refresh rate</tags>
/// <remarks>A re-push of the same state (every screen transition re-applies the display settings) keeps what the
/// watch found; vsync toggled, another refresh rate or a new window (its own context) starts it again.</remarks>
void SFMLRenderer::set_vsync_watch(bool vsync, double monitor_hz)
{
    const double rate = monitor_hz > 0.0 ? monitor_hz : 0.0;
    const bool unchanged = !m_vsync_window_changed && vsync == m_vsync_watch
        && std::abs(rate - m_vsync_monitor_hz) < vsync_rate_tolerance_hz;
    m_vsync_watch = vsync;
    m_vsync_monitor_hz = rate;
    m_vsync_window_changed = false;
    if (!unchanged)
    {
        m_vsync_fallback_hz = 0.0;
        m_vsync_unpaced_windows = 0;
        m_vsync_recovered_windows = 0;
        m_vsync_lifts = 0;
        m_vsync_blocking_seen = false;
        m_vsync_samples.clear();
        m_vsync_call_samples.clear();
    }
    apply_frame_cap();
}

namespace hb::shared::render
{
    /// <summary>The gap at fraction p of one sorted watch window (SFMLRenderer::watch_vsync).</summary>
    /// <tags>vsync, frame pacing, gaps</tags>
    double sorted_percentile(const std::vector<double>& sorted, double p)
    {
        return sorted[static_cast<std::size_t>(p * static_cast<double>(sorted.size() - 1))];
    }

    /// <summary>Share of gaps within tolerance of a whole multiple of period: a paced display that misses a refresh presents
    /// after two or three periods, never between them.</summary>
    /// <tags>vsync, frame pacing, judder detection</tags>
    double share_on_period_grid(const std::vector<double>& gaps, double period_ms, double tolerance)
    {
        std::size_t on_grid = 0;
        for (const double gap : gaps)
        {
            const double multiple = (std::max)(1.0, std::round(gap / period_ms));
            on_grid += std::abs(gap - multiple * period_ms) <= period_ms * tolerance;
        }
        return static_cast<double>(on_grid) / static_cast<double>(gaps.size());
    }
}

using hb::shared::render::share_on_period_grid;
using hb::shared::render::sorted_percentile;

/// <summary>Judges from present timings whether the driver honours the swap interval, and lifts or applies the fallback frame cap.</summary>
/// <tags>vsync, frame pacing, frame cap, present</tags>
/// <remarks>Only while vsync paces, or the fallback cap stands in for it; a requested software cap paces by itself.
/// Once presents have blocked in this context the swap interval is known to be honoured: nothing to watch.</remarks>
void SFMLRenderer::watch_vsync(double present_ms, double call_ms)
{
    if (!m_vsync_watch || m_requested_fps_limit > 0.0 || m_vsync_blocking_seen)
        return;
    m_vsync_samples.push_back(present_ms);
    m_vsync_call_samples.push_back(call_ms);
    if (m_vsync_samples.size() < vsync_watch_frames)
        return;
    std::sort(m_vsync_samples.begin(), m_vsync_samples.end());
    std::sort(m_vsync_call_samples.begin(), m_vsync_call_samples.end());
    const double median_ms = sorted_percentile(m_vsync_samples, 0.5);
    const double low_spread_ms = median_ms - sorted_percentile(m_vsync_samples, 0.1);
    const double quartile_spread_ms = sorted_percentile(m_vsync_samples, 0.75) - sorted_percentile(m_vsync_samples, 0.25);
    const double grid_share = share_on_period_grid(m_vsync_samples, median_ms, vsync_grid_tolerance);
    const double median_call_ms = sorted_percentile(m_vsync_call_samples, 0.5);
    m_vsync_samples.clear();
    m_vsync_call_samples.clear();

    // The present call itself waiting for the display is direct evidence the swap interval is honoured (an ignored
    // one returns at once). Its absence proves nothing: some drivers wait in the next frame's first GL call, and
    // a variable-refresh display below its top rate presents without waiting. So blocking only ever vetoes the
    // cap, and it latches for this context: a VRR display that blocked once at its top rate (cheap menu frames)
    // is never capped later when the world runs below that rate and the gaps stop sitting on any grid.
    // At a known rate the gaps must also be refresh-length: a GPU-bound loop with vsync forced off can block in
    // present too, but faster than the display, and must not latch.
    const bool refresh_length = m_vsync_monitor_hz <= 0.0 || median_ms >= (1000.0 / m_vsync_monitor_hz) * vsync_ignored_ratio;
    if (refresh_length && median_call_ms >= vsync_blocking_floor_ms && median_call_ms >= median_ms * vsync_blocking_share)
    {
        m_vsync_blocking_seen = true;  // the watch stops until set_vsync_watch resets it, counters with it
        if (m_vsync_fallback_hz > 0.0)
        {
            hb::logger::log("VSync is pacing frames again (present call median {:.2f} ms under the {:.2f} Hz cap): cap lifted",
                median_call_ms, m_vsync_fallback_hz);
            m_vsync_fallback_hz = 0.0;
            apply_frame_cap();
        }
        return;
    }

    if (m_vsync_fallback_hz > 0.0)
    {
        // Under the fallback cap an ignored swap interval presents on the cap's own steady period; gaps spread
        // over whole refreshes instead mean the display paces after all (the driver honours vsync again, or
        // the verdict was wrong). Under the cap the gaps still spread by the render work's own variation (the
        // cap sleeps after the present), a millisecond or two, a large share of a 144 Hz period, hence the
        // floor. Several such windows in a row lift it, twice as many after each lift that had to be undone;
        // after the last allowed spread lift is undone the cap stays for this context (something other than the display fakes the spread) and only a blocking present lifts it.
        if (m_vsync_lifts >= vsync_max_spread_lifts)
            return;
        const double period_ms = 1000.0 / m_vsync_fallback_hz;
        const bool recovered = quartile_spread_ms > (std::max)(period_ms * vsync_recovered_spread_ratio, vsync_recovered_spread_floor_ms);
        if (!recovered)
        {
            m_vsync_recovered_windows = 0;
            return;
        }
        if (++m_vsync_recovered_windows < lift_windows_needed())
            return;
        hb::logger::log("VSync is pacing frames again (p25-p75 spread {:.2f} ms under the {:.2f} Hz cap, {} windows): cap lifted",
            quartile_spread_ms, m_vsync_fallback_hz, m_vsync_recovered_windows);
        m_vsync_fallback_hz = 0.0;
        m_vsync_unpaced_windows = 0;
        m_vsync_recovered_windows = 0;
        ++m_vsync_lifts;
        apply_frame_cap();
        return;
    }

    // Several unpaced windows in a row, at a known rate or not, so a hitch or a burst of missed refreshes
    // does not cap
    bool paced = false;
    if (m_vsync_monitor_hz > 0.0)
    {
        // Against the known refresh period
        paced = median_ms >= (1000.0 / m_vsync_monitor_hz) * vsync_ignored_ratio;
    }
    else
    {
        // The platform cannot tell the rate (Linux): vsync-paced gaps sit on whole multiples of one period (a
        // missed refresh is two) with little spread below the median, at a period no display beats.
        // A steady CPU-bound rate with vsync ignored also sits on a grid, so it is not caught here.
        paced = median_ms >= 1000.0 / vsync_fastest_plausible_hz
            && grid_share >= vsync_paced_grid_share
            && low_spread_ms <= median_ms * vsync_paced_spread_ratio;
    }
    if (paced)
    {
        m_vsync_unpaced_windows = 0;
        return;
    }
    if (++m_vsync_unpaced_windows < vsync_unpaced_windows_needed)
        return;

    // The window may have moved to a faster monitor since the rate was read: judge again at the new rate
    if (m_render_window && m_vsync_monitor_hz > 0.0)
    {
        const double current_hz = hb::platform::get_window_refresh_rate(m_render_window->getNativeHandle());
        if (current_hz > 0.0 && std::abs(current_hz - m_vsync_monitor_hz) >= vsync_rate_tolerance_hz)
        {
            m_vsync_monitor_hz = current_hz;
            m_vsync_unpaced_windows = 0;
            return;
        }
    }

    // The driver does not honour the swap interval (forced off): cap at the display's own rate instead
    m_vsync_fallback_hz = m_vsync_monitor_hz > 0.0 ? m_vsync_monitor_hz : vsync_assumed_hz;
    apply_frame_cap();
    m_vsync_unpaced_windows = 0;
    m_vsync_recovered_windows = 0;
    hb::logger::warn("VSync is not pacing frames (median {:.2f} ms, p10-p50 spread {:.2f} ms, {:.0f}% on its grid, present call {:.2f} ms, monitor {:.2f} Hz): capping at {:.2f} Hz, {} of {} spread lifts used",
        median_ms, low_spread_ms, grid_share * 100.0, median_call_ms, m_vsync_monitor_hz, m_vsync_fallback_hz, m_vsync_lifts, vsync_max_spread_lifts);
}

void SFMLRenderer::apply_frame_cap()
{
    m_fps_limit = m_requested_fps_limit > 0.0 ? m_requested_fps_limit : m_vsync_fallback_hz;
    const auto period = m_fps_limit > 0.0
        ? std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(1.0 / m_fps_limit))
        : std::chrono::steady_clock::duration::zero();
    if (period != m_frame_period)
    {
        // A new cap starts its grid from now
        m_frame_period = period;
        m_frame_deadline = std::chrono::steady_clock::now();
    }
}

void SFMLRenderer::wait_frame()
{
    const auto now = std::chrono::steady_clock::now();
    const bool presented = m_presented;
    m_presented = false;
    m_frame_due = true;
    if (m_frame_period == std::chrono::steady_clock::duration::zero())
    {
        m_frame_deadline = now;
        return;
    }
    if (presented)
    {
        m_frame_deadline += m_frame_period;
        if (m_frame_deadline <= now)
        {
            // The frame overran its deadline: start the next one now, no catch-up burst and no extra wait
            m_frame_deadline = now;
            return;
        }
    }
    else if (m_frame_deadline <= now)
    {
        return;  // a throttled loop reached the frame it is waiting for
    }
    // Foreground: sleep to the deadline. Under the background throttle wake at least every update tick (a plain
    // sleep: the tick needs no precision, and spinning would cost the CPU the throttle saves) and draw only once
    // the deadline is reached
    if (m_background_cap && m_frame_deadline - now > background_update_tick)
    {
        std::this_thread::sleep_for(background_update_tick);
        m_frame_due = false;
        return;
    }
    pace_until(m_frame_deadline);
}

void SFMLRenderer::pace_until(std::chrono::steady_clock::time_point deadline)
{
    const auto spun = hb::shared::util::precise_sleep_until(deadline);
    m_pacing_spin_ms += std::chrono::duration<double, std::milli>(spun).count();
}

void SFMLRenderer::wait_for_refresh()
{
    // The swap just queued lands on the refresh after the last one: sleep (no spin) until shortly before it, then
    // glFinish waits out the rest, and its return marks that refresh for the next frame. When the present itself
    // blocked, the refresh has already passed: no sleep, and glFinish returns at once
    if (!m_vsync_watch || m_fps_limit > 0.0 || m_vsync_monitor_hz <= 0.0)
        return;
    const auto now = std::chrono::steady_clock::now();
    // The window may have moved to another monitor: a stale faster or slower rate would cap the frames or lengthen
    // the driver's wait, so the rate is read again about once a second
    if (m_render_window && now - m_refresh_rate_checked >= refresh_rate_check_interval)
    {
        m_refresh_rate_checked = now;
        const double current_hz = hb::platform::get_window_refresh_rate(m_render_window->getNativeHandle());
        if (current_hz > 0.0 && std::abs(current_hz - m_vsync_monitor_hz) >= vsync_rate_tolerance_hz)
            set_vsync_watch(m_vsync_watch, current_hz);
    }
    const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::duration<double>(1.0 / m_vsync_monitor_hz));
    const auto wake = m_last_refresh + period - vsync_present_margin;
    if (wake > now && wake - now < period)
        std::this_thread::sleep_until(wake);
    glFinish();
    m_last_refresh = std::chrono::steady_clock::now();
}

hb::shared::render::frame_pacing SFMLRenderer::get_frame_pacing() const
{
    hb::shared::render::frame_pacing pacing;
    if (m_fps_limit > 0.0)
        pacing.period_ms = 1000.0 / m_fps_limit;
    else if (m_vsync_watch && m_vsync_monitor_hz > 0.0)
    {
        pacing.period_ms = 1000.0 / m_vsync_monitor_hz;
        pacing.display_paced = true;
    }
    pacing.frame_age_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_frame_deadline).count();
    return pacing;
}

uint64_t SFMLRenderer::get_resident_gpu_bytes() const
{
    return SFMLSprite::resident_gpu_bytes();
}

uint64_t SFMLRenderer::get_resident_cpu_bytes() const
{
    return SFMLSprite::resident_cpu_bytes();
}

double SFMLRenderer::GetFramerateLimit() const
{
    return m_fps_limit;
}

void SFMLRenderer::begin_frame()
{
    flush_ui_batch();
    if (m_render_window)
    {
        (void)m_render_window->setActive(true);
    }

    update_output_rects();

    m_world_clip = hb::shared::render::unbounded_clip;
    m_screen_clip = m_world_clip;
    m_world_rect_view_depth = 0;

    // Clear the whole window, letterbox bars included; an unscissored view so nothing is left stale
    if (m_render_window)
    {
        m_render_window->setView(output_view());
        m_render_window->clear(sf::Color::Black);
    }

    route_to_screen();
}

sf::Vector2f SFMLRenderer::get_output_size() const
{
    if (m_render_window)
    {
        // When DPI aware, the native client rect gives accurate physical pixel dimensions
        int client_w = 0;
        int client_h = 0;
        if (hb::platform::get_client_size(m_render_window->getNativeHandle(), client_w, client_h)
            && client_w > 0 && client_h > 0)
        {
            return {static_cast<float>(client_w), static_cast<float>(client_h)};
        }

        sf::Vector2u size = m_render_window->getSize();
        if (size.x > 0 && size.y > 0)
            return {static_cast<float>(size.x), static_cast<float>(size.y)};
    }

    // No window, or minimised to zero size: a 1:1 logical output keeps every view finite
    return {static_cast<float>(m_width), static_cast<float>(m_height)};
}

void SFMLRenderer::update_output_rects()
{
    m_output_size = get_output_size();

    // Letterbox: both rects are the uniform centred rect. Stretch: the world fills the window, the UI
    // stays uniform and centred (the same rects the window maps the mouse through)
    const output_rects rects = compute_output_rects(m_output_size,
        {static_cast<float>(m_width), static_cast<float>(m_height)}, m_fullscreen && !m_fullscreen_stretch);
    m_world_rect = rects.world.rect;
    m_ui_rect = rects.ui.rect;
}

SFMLRenderer::screen_mapping SFMLRenderer::current_screen_mapping() const
{
    return screen_mapping_for(screen_rect());
}

SFMLRenderer::screen_mapping SFMLRenderer::screen_mapping_for(const sf::FloatRect& rect) const
{
    const sf::Vector2f logical(static_cast<float>(m_width), static_cast<float>(m_height));
    if (rect == m_world_rect)
        return {sf::FloatRect({0.0f, 0.0f}, logical), rect};

    // The UI rect is narrower than the world: widen the view to the whole world rect at UI scale, so UI-unit draws
    // outside 0..logical (cursor, names at the world's edges) still reach the window.
    const sf::Vector2f scale(rect.size.x / logical.x, rect.size.y / logical.y);
    return {sf::FloatRect({(m_world_rect.position.x - rect.position.x) / scale.x,
                           (m_world_rect.position.y - rect.position.y) / scale.y},
                          {m_world_rect.size.x / scale.x, m_world_rect.size.y / scale.y}),
            m_world_rect};
}

hb::shared::geometry::GamePoint SFMLRenderer::map_between(const sf::FloatRect& from, const sf::FloatRect& to,
    hb::shared::geometry::GamePoint point) const
{
    if (from == to || from.size.x <= 0.0f || from.size.y <= 0.0f || to.size.x <= 0.0f || to.size.y <= 0.0f)
        return point;

    // Map the centre of the unit, so a whole unit lands on the unit it covers most.
    const sf::Vector2f logical(static_cast<float>(m_width), static_cast<float>(m_height));
    float pixel_x = from.position.x + (static_cast<float>(point.x) + 0.5f) * from.size.x / logical.x;
    float pixel_y = from.position.y + (static_cast<float>(point.y) + 0.5f) * from.size.y / logical.y;
    return {static_cast<int>(std::floor((pixel_x - to.position.x) * logical.x / to.size.x)),
            static_cast<int>(std::floor((pixel_y - to.position.y) * logical.y / to.size.y))};
}

hb::shared::geometry::GamePoint SFMLRenderer::ui_to_world(hb::shared::geometry::GamePoint ui) const
{
    return map_between(m_ui_rect, m_world_rect, ui);
}

hb::shared::geometry::GamePoint SFMLRenderer::world_to_ui(hb::shared::geometry::GamePoint world) const
{
    return map_between(m_world_rect, m_ui_rect, world);
}

/// <summary>The window-pixel (1:1) view for output draws.</summary>
/// <tags>output draws, fades, window pixels</tags>
/// <remarks>SFML's default view changes with setSize(), so it is always set explicitly.</remarks>
sf::View SFMLRenderer::output_view() const
{
    return sf::View(sf::FloatRect({0.f, 0.f}, m_output_size));
}

hb::shared::geometry::GameRectangle& SFMLRenderer::active_clip()
{
    return m_in_world ? m_world_clip : m_screen_clip;
}

const hb::shared::geometry::GameRectangle& SFMLRenderer::active_clip() const
{
    return m_in_world ? m_world_clip : m_screen_clip;
}

void SFMLRenderer::route_to_screen()
{
    m_in_world = false;
    m_target = m_render_window ? static_cast<sf::RenderTarget*>(m_render_window) : &m_world_target;
    apply_target_view();
}

void SFMLRenderer::apply_target_view()
{
    // Queued UI quads draw under the view and scissor they were queued under
    flush_ui_batch();

    // Before the first frame the output rects are unset; compute them so the views stay finite
    if (m_output_size.x <= 0.0f || m_output_size.y <= 0.0f)
        update_output_rects();

    const sf::Vector2f logical(static_cast<float>(m_width), static_cast<float>(m_height));

    // The logical region the view shows and where it lands on the current target, in target pixels.
    // The world view shows the logical area and its margin on whole pixels over the whole (possibly supersampled)
    // world target.
    const sf::Vector2f target_size = m_in_world ? world_target_size() : m_output_size;
    const sf::Vector2f margin(static_cast<float>(world_margin), static_cast<float>(world_margin));
    const screen_mapping mapping = m_in_world
        ? screen_mapping{sf::FloatRect({0.f, 0.f}, logical + margin), sf::FloatRect({0.f, 0.f}, target_size)}
        : current_screen_mapping();
    const sf::FloatRect& area = mapping.viewport;
    sf::View view(mapping.view);
    if (!m_in_world)
    {
        view.setViewport(sf::FloatRect(
            {area.position.x / target_size.x, area.position.y / target_size.y},
            {area.size.x / target_size.x, area.size.y / target_size.y}));
    }

    // Clip (logical units, clamped to the viewed region) -> target pixels, rounded outward. Every edge is
    // only clamped into the view: the unbounded clip (begin_frame's) opens to the viewed region's edges.
    const hb::shared::geometry::GameRectangle& clip = active_clip();
    const sf::FloatRect& shown = mapping.view;
    const float shown_right = shown.position.x + shown.size.x;
    const float shown_bottom = shown.position.y + shown.size.y;
    float scale_x = area.size.x / shown.size.x;
    float scale_y = area.size.y / shown.size.y;
    float clip_left = std::clamp(static_cast<float>(clip.Left()), shown.position.x, shown_right);
    float clip_top = std::clamp(static_cast<float>(clip.Top()), shown.position.y, shown_bottom);
    float clip_right = std::clamp(static_cast<float>(clip.Right()), clip_left, shown_right);
    float clip_bottom = std::clamp(static_cast<float>(clip.Bottom()), clip_top, shown_bottom);
    float left = std::floor(area.position.x + (clip_left - shown.position.x) * scale_x);
    float top = std::floor(area.position.y + (clip_top - shown.position.y) * scale_y);
    float right = std::ceil(area.position.x + (clip_right - shown.position.x) * scale_x);
    float bottom = std::ceil(area.position.y + (clip_bottom - shown.position.y) * scale_y);
    left = std::clamp(left, 0.0f, target_size.x);
    top = std::clamp(top, 0.0f, target_size.y);
    right = std::clamp(right, left, target_size.x);
    bottom = std::clamp(bottom, top, target_size.y);
    // An empty clip shows nothing: rounding outward would leave a 1 px sliver
    if (clip_right <= clip_left || clip_bottom <= clip_top)
    {
        right = left;
        bottom = top;
    }

    // Scissor is a factor of the whole target; keep position + size within [0, 1]
    float sx = left / target_size.x;
    float sy = top / target_size.y;
    float sw = (std::min)((right - left) / target_size.x, 1.0f - sx);
    float sh = (std::min)((bottom - top) / target_size.y, 1.0f - sy);
    view.setScissor(sf::FloatRect({sx, sy}, {sw, sh}));

    m_target->setView(view);
}

SFMLRenderer::tile_bucket& SFMLRenderer::tile_bucket_for(const sf::Texture& texture)
{
    if (m_tile_bucket_last < m_tile_bucket_count && m_tile_buckets[m_tile_bucket_last].texture == &texture)
        return m_tile_buckets[m_tile_bucket_last];
    for (std::size_t i = 0; i < m_tile_bucket_count; ++i)
    {
        if (m_tile_buckets[i].texture == &texture)
        {
            m_tile_bucket_last = i;
            return m_tile_buckets[i];
        }
    }
    if (m_tile_bucket_count == m_tile_buckets.size())
        m_tile_buckets.emplace_back();
    m_tile_bucket_last = m_tile_bucket_count++;
    tile_bucket& bucket = m_tile_buckets[m_tile_bucket_last];
    bucket.texture = &texture;  // count is already 0: flush_tile_batch resets every bucket it releases
    return bucket;
}

void SFMLRenderer::draw_tile(hb::shared::sprite::ISprite& sheet, int x, int y, int frame)
{
    // Every sprite this backend creates is an SFMLSprite; anything else (the missing-sprite NullSprite) draws nothing
    auto* sprite = dynamic_cast<SFMLSprite*>(&sheet);
    if (!sprite)
        return;

    // The bucket keys on the texture, which a sheet sprite only has once loaded
    const sf::Texture* texture = sprite->loaded_texture();
    if (!texture)
        return;
    tile_bucket& bucket = tile_bucket_for(*texture);
    // Grown by doubling and written by index, so a frame's ~500 tiles do not push_back vertex by vertex
    if (bucket.count + SFMLSprite::tile_vertex_count > bucket.vertices.size())
        bucket.vertices.resize((std::max)(bucket.vertices.size() * 2, std::size_t{64} * SFMLSprite::tile_vertex_count));
    if (sprite->tile_vertices(x, y, frame, &bucket.vertices[bucket.count]))
        bucket.count += SFMLSprite::tile_vertex_count;
}

void SFMLRenderer::flush_tile_batch()
{
    for (std::size_t i = 0; i < m_tile_bucket_count; ++i)
    {
        tile_bucket& bucket = m_tile_buckets[i];
        if (bucket.count > 0 && m_target)
        {
            sf::RenderStates states(sf::BlendAlpha);
            states.texture = bucket.texture;
            submit(*m_target, bucket.vertices.data(), bucket.count, sf::PrimitiveType::Triangles, states);
        }
        bucket.texture = nullptr;
        bucket.count = 0;
    }
    m_tile_bucket_count = 0;
    m_tile_bucket_last = 0;
}

void SFMLRenderer::count_draw(const sf::Texture* texture)
{
    ++m_draw_stats.draws;
    if (texture != m_last_draw_texture)
    {
        ++m_draw_stats.texture_switches;
        m_last_draw_texture = texture;
    }
}

void SFMLRenderer::submit(sf::RenderTarget& target, const sf::Drawable& drawable, const sf::Texture* texture,
                          const sf::RenderStates& states)
{
    flush_ui_batch();
    count_draw(texture);
    target.draw(drawable, states);
}

void SFMLRenderer::submit(sf::RenderTarget& target, const sf::Vertex* vertices, std::size_t count, sf::PrimitiveType type,
                          const sf::RenderStates& states)
{
    flush_ui_batch();
    count_draw(states.texture);
    target.draw(vertices, count, type, states);
}

void SFMLRenderer::flush_ui_batch()
{
    // Taken first, so a draw below that reaches back here (it never should) finds the batch empty
    const std::size_t count = m_ui_batch.run_count;
    m_ui_batch.run_count = 0;
    for (std::size_t i = 0; i < count; i++)
    {
        ui_run& run = m_ui_batch.runs[i];
        sf::RenderStates states(run.blend);
        states.texture = run.texture;
        count_draw(run.texture);
        if (run.text)
            ++m_draw_stats.text_draws;
        // Queued textures are never const objects (sheets, pages, render textures); only their sampling is touched here
        auto* const refiltered = run.texture && run.texture->isSmooth() != run.smooth ? const_cast<sf::Texture*>(run.texture) : nullptr;
        if (refiltered)
            refiltered->setSmooth(run.smooth);
        m_ui_batch.target->draw(run.vertices.data(), run.vertices.size(), run.primitive, states);
        if (refiltered)
            refiltered->setSmooth(!run.smooth);
        run.vertices.clear();
        run.pieces.clear();
    }
}

void SFMLRenderer::discard_ui_batch()
{
    for (std::size_t i = 0; i < m_ui_batch.run_count; i++)
    {
        m_ui_batch.runs[i].vertices.clear();
        m_ui_batch.runs[i].pieces.clear();
    }
    m_ui_batch.run_count = 0;
}

bool SFMLRenderer::overlaps(const ui_run& run, const sf::FloatRect& rect)
{
    const auto shares_area = [&rect](const sf::FloatRect& other)
    {
        return rect.position.x < other.position.x + other.size.x && other.position.x < rect.position.x + rect.size.x
            && rect.position.y < other.position.y + other.size.y && other.position.y < rect.position.y + rect.size.y;
    };
    return shares_area(run.bounds) && std::any_of(run.pieces.begin(), run.pieces.end(), shares_area);
}

SFMLRenderer::ui_run& SFMLRenderer::ui_run_for(const sf::Texture* texture, bool smooth, const sf::BlendMode& blend,
                                               sf::PrimitiveType primitive, const sf::FloatRect& piece)
{
    // Back from the newest run: the first with these states that nothing after it overlaps
    const std::size_t oldest = m_ui_batch.run_count > ui_run_lookback ? m_ui_batch.run_count - ui_run_lookback : 0;
    for (std::size_t i = m_ui_batch.run_count; i > oldest; i--)
    {
        ui_run& run = m_ui_batch.runs[i - 1];
        if (run.texture == texture && run.smooth == smooth && run.blend == blend && run.primitive == primitive)
            return run;
        if (overlaps(run, piece))
            break;
    }
    if (m_ui_batch.run_count == m_ui_batch.runs.size())
        m_ui_batch.runs.emplace_back();
    ui_run& made = m_ui_batch.runs[m_ui_batch.run_count++];
    made.texture = texture;
    made.smooth = smooth;
    made.blend = blend;
    made.primitive = primitive;
    made.text = false;
    made.bounds = {};
    return made;
}

void SFMLRenderer::begin_world()
{
    if (m_in_world || !m_texturesCreated)
        return;

    flush_ui_batch();
    flush_tile_batch();
    fit_world_target();

    m_in_world = true;
    m_target = &m_world_target;
    m_world_clip = hb::shared::render::unbounded_clip;
    m_world_draw_offset = {0.0f, 0.0f};
    apply_target_view();

    // Clear to TRANSPARENT black (alpha=0) so that sprite alpha compositing works correctly; the composite in
    // end_world draws it over the window's black clear.
    m_world_target.clear(sf::Color::Transparent);
}

/// <summary>Picks the world target's supersample factor: the smallest whole factor that puts at least one target pixel on each window pixel, capped.</summary>
/// <tags>world target, supersample, resolution</tags>
/// <remarks>The bilinear composite (always smooth, d-050) filters any minification.</remarks>
void SFMLRenderer::fit_world_target()
{
    const int whole = static_cast<int>(std::ceil((std::max)(m_world_rect.size.x / static_cast<float>(m_width),
                                                            m_world_rect.size.y / static_cast<float>(m_height)) - 0.01f));
    const int wanted = std::clamp(whole, 1, m_world_supersample_limit);
    if (wanted == m_world_supersample)
        return;

    const auto resize_to = [this](int factor)
    {
        return m_world_target.resize({static_cast<unsigned int>((m_width + world_margin) * factor),
                                      static_cast<unsigned int>((m_height + world_margin) * factor)});
    };
    if (resize_to(wanted))
    {
        m_world_supersample = wanted;
    }
    else
    {
        // Keep drawing at logical size (whole-pixel camera) for the session rather than lose the world pass.
        hb::logger::warn("World target {}x supersample failed to create; staying at logical size", wanted);
        m_world_supersample_limit = 1;
        m_world_supersample = 1;
        if (!resize_to(1))
            hb::logger::error("World target failed to recreate at logical size");
    }
    m_world_target.setSmooth(false);
    m_world_target.setRepeated(false);
}

void SFMLRenderer::set_world_draw_offset(float x, float y)
{
    if (!m_in_world)
        return;

    // Snap to whole target pixels: vertices then land on pixel edges and nearest sampling stays exact. Sprites add
    // it to their position as they draw (SFMLSprite::draw); the view stays put.
    const float factor = static_cast<float>(m_world_supersample);
    m_world_draw_offset = {std::round(x * factor) / factor, std::round(y * factor) / factor};
}

/// <summary>Ends the world pass: draws the queued tile batch, then composites the world target onto the window.</summary>
/// <tags>world pass, composite, tile batch</tags>
/// <remarks>Also reached from end_frame and fill_output, so a batch left queued on either target is drawn before they go on.</remarks>
void SFMLRenderer::end_world(float offset_x, float offset_y)
{
    flush_ui_batch();
    flush_tile_batch();
    if (!m_in_world)
        return;

    m_world_target.display();
    m_in_world = false;

    if (m_render_window)
    {
        m_render_window->setView(output_view());

        // The logical area's texels, from the camera's sub-pixel remainder into the margin, onto the world rect: the
        // source moves, not the destination, so nothing bleeds past the world rect. Texture coordinates are in
        // target pixels, which also keeps out any padding SFML gives the texture past the requested size.
        const float factor = static_cast<float>(m_world_supersample);
        const float margin = static_cast<float>(world_margin);
        const sf::Vector2f from{std::clamp(offset_x, 0.0f, margin) * factor, std::clamp(offset_y, 0.0f, margin) * factor};
        const sf::Vector2f texels{static_cast<float>(m_width) * factor, static_cast<float>(m_height) * factor};
        const sf::Vector2f at = m_world_rect.position;
        const sf::Vector2f size = m_world_rect.size;
        const sf::Vertex world_quad[4] = {
            {at, sf::Color::White, from},
            {{at.x + size.x, at.y}, sf::Color::White, {from.x + texels.x, from.y}},
            {{at.x, at.y + size.y}, sf::Color::White, {from.x, from.y + texels.y}},
            {at + size, sf::Color::White, from + texels},
        };

        // The final upscale is always bilinear (d-050); applied only during the composite so internal
        // logical rendering remains unchanged. The anti-aliasing shader's pass-through reads through it.
        const_cast<sf::Texture&>(m_world_target.getTexture()).setSmooth(true);

        sf::RenderStates states(sf::BlendAlpha);
        states.texture = &m_world_target.getTexture();
        if (m_aa_shaders_loaded)
        {
            // A game pixel is m_world_supersample target texels; the band is centred on every texel seam, so the
            // camera's sub-pixel shift and each entity's draw offset are smoothed alike (no grid to align)
            const float art_pixel_texels = static_cast<float>(m_world_supersample);
            m_world_aa_shader.setUniform("texture_size", sf::Glsl::Vec2(sf::Vector2f(m_world_target.getSize())));
            m_world_aa_shader.setUniform("max_band", art_pixel_texels);
            m_world_aa_shader.setUniform("band", aa_band(m_anti_aliasing.world, art_pixel_texels));
            states.shader = &m_world_aa_shader;
        }
        submit(*m_render_window, world_quad, 4, sf::PrimitiveType::TriangleStrip, states);

        const_cast<sf::Texture&>(m_world_target.getTexture()).setSmooth(false);
    }

    route_to_screen();
}

/// <summary>Fills the whole output with a color; output fills are screen space, so an open world pass ends here.</summary>
/// <tags>fill, output, screen space, world pass</tags>
void SFMLRenderer::fill_output(const hb::shared::render::Color& color)
{
    end_world();

    if (color.a == 0 || !m_render_window)
        return;

    m_render_window->setView(output_view());
    sf::RectangleShape rect(m_output_size);
    rect.setFillColor(sf::Color(color.r, color.g, color.b, color.a));
    submit(*m_render_window, rect, nullptr);

    apply_target_view();
}

/// <summary>Snaps a logical position to the nearest output pixel.</summary>
/// <tags>pixel snapping, crisp rendering, ui scale</tags>
/// <remarks>SFML rounds the view's viewport to whole pixels (RenderTarget::getViewport), so it maps through
/// the rounded rect: pixel = vp.pos + (logical - view.pos) * vp.size / view.size.</remarks>
sf::Vector2f SFMLRenderer::snap_to_output_pixel(sf::Vector2f logical) const
{
    const screen_mapping mapping = current_screen_mapping();
    const sf::FloatRect& shown = mapping.view;
    float vp_x = std::round(mapping.viewport.position.x);
    float vp_y = std::round(mapping.viewport.position.y);
    const sf::Vector2f scale = output_pixels_per_unit();
    const float scale_x = scale.x;
    const float scale_y = scale.y;
    if (scale_x <= 0.0f || scale_y <= 0.0f)
        return logical;

    return {(std::round(vp_x + (logical.x - shown.position.x) * scale_x) - vp_x) / scale_x + shown.position.x,
            (std::round(vp_y + (logical.y - shown.position.y) * scale_y) - vp_y) / scale_y + shown.position.y};
}

sf::Vector2f SFMLRenderer::output_pixels_per_unit() const
{
    const screen_mapping mapping = current_screen_mapping();
    if (mapping.view.size.x <= 0.0f || mapping.view.size.y <= 0.0f)
        return {0.0f, 0.0f};
    return {std::round(mapping.viewport.size.x) / mapping.view.size.x,
            std::round(mapping.viewport.size.y) / mapping.view.size.y};
}

/// <summary>Window pixels per logical unit on the smaller axis (the rect stretches per axis in the world view).</summary>
/// <tags>ui scale, letterbox, stretch</tags>
float SFMLRenderer::rect_scale(const sf::FloatRect& rect) const
{
    float scale_x = rect.size.x / static_cast<float>(m_width);
    float scale_y = rect.size.y / static_cast<float>(m_height);
    float scale = (std::min)(scale_x, scale_y);
    return (scale > 0.0f) ? scale : 1.0f;
}

float SFMLRenderer::ui_scale() const
{
    return rect_scale(m_ui_rect);
}

hb::shared::render::pixel_origin SFMLRenderer::ui_origin() const
{
    return {m_ui_rect.position.x, m_ui_rect.position.y};
}

hb::shared::render::pixel_grid SFMLRenderer::ui_pixel_grid() const
{
    const sf::View& view = m_target->getView();
    const sf::IntRect viewport = m_target->getViewport(view);
    const sf::Vector2f corner = view.getCenter() - view.getSize() / 2.0f;
    return {corner.x, corner.y, view.getSize().x / static_cast<float>(std::max(viewport.size.x, 1)),
            view.getSize().y / static_cast<float>(std::max(viewport.size.y, 1)), ui_scale()};
}

/// <summary>The UI view widened to the whole window: the same region screen-space draws reach.</summary>
/// <tags>widescreen, ui view, screen space</tags>
hb::shared::render::screen_extent SFMLRenderer::get_screen_extent() const
{
    const sf::FloatRect view = screen_mapping_for(m_ui_rect).view;
    return {view.position.x, view.position.y, view.size.x, view.size.y};
}

void SFMLRenderer::push_world_rect_view()
{
    ++m_world_rect_view_depth;
    if (!m_in_world)
        apply_target_view();
}

void SFMLRenderer::pop_world_rect_view()
{
    if (m_world_rect_view_depth > 0)
        --m_world_rect_view_depth;
    if (!m_in_world)
        apply_target_view();
}

void SFMLRenderer::end_frame()
{
    // A world pass a screen left open still reaches the window.
    end_world();

    if (m_render_window && m_render_window->isOpen())
    {
        const auto present_start = std::chrono::steady_clock::now();
        m_render_window->display();
        m_presented = true;
        // The present call alone: the watch takes its blocking as evidence the driver honours vsync, and the sleep
        // and glFinish of wait_for_refresh would fake it
        const double call_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - present_start).count();
        wait_for_refresh();

        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration<double>(now - m_lastPresentedFrameTime);
        m_delta_time = elapsed.count();
        m_lastPresentedFrameTime = now;
        watch_vsync(m_delta_time * 1000.0, call_ms);

        m_framesThisSecond++;
        m_fps_accumulator += m_delta_time;
        if (m_fps_accumulator >= 1.0)
        {
            m_fps = m_framesThisSecond;
            m_framesThisSecond = 0;
            m_fps_accumulator -= 1.0;
        }
    }
}

bool SFMLRenderer::end_frame_check_lost_surface()
{
    end_frame();
    // SFML doesn't have surface loss like DirectDraw
    return false;
}

uint32_t SFMLRenderer::get_fps() const
{
    return m_fps;
}

double SFMLRenderer::get_delta_time() const
{
    return m_delta_time;
}

double SFMLRenderer::get_delta_time_ms() const
{
    return m_delta_time * 1000.0;
}

void SFMLRenderer::draw_pixel(int x, int y, const hb::shared::render::Color& color)
{
    const hb::shared::geometry::GameRectangle& clip = active_clip();
    if (x < clip.Left() || x >= clip.Right() ||
        y < clip.Top() || y >= clip.Bottom())
        return;

    queue_rect(static_cast<float>(x), static_cast<float>(y), 1.0f, 1.0f, sf::Color(color.r, color.g, color.b, color.a));
}

void SFMLRenderer::draw_line(int x0, int y0, int x1, int y1, const hb::shared::render::Color& color, hb::shared::render::BlendMode blend)
{
    if ((x0 == x1) && (y0 == y1)) return;

    sf::Color lineColor(color.r, color.g, color.b, color.a);
    const sf::BlendMode line_blend = (blend == hb::shared::render::BlendMode::Additive) ? sf::BlendAdd : sf::BlendAlpha;

    // A line primitive stays one target pixel wide however far the view scales: in screen space, and in a
    // supersampled world target. Axis-aligned lines become filled rects one unit thick, covering
    // [min, max) like the line primitive does, so they scale with the view.
    const bool scaled_view = !m_in_world || m_world_supersample > 1;
    if (scaled_view && (x0 == x1 || y0 == y1))
    {
        float left = static_cast<float>((std::min)(x0, x1));
        float top = static_cast<float>((std::min)(y0, y1));
        float width = (x0 == x1) ? 1.0f : static_cast<float>(std::abs(x1 - x0));
        float height = (y0 == y1) ? 1.0f : static_cast<float>(std::abs(y1 - y0));
        queue_rect(left, top, width, height, lineColor, line_blend);
        return;
    }

    // World diagonals in a supersampled target: a quad one logical unit across the minor axis, from x0 to x1
    // (or y0 to y1) on the major axis like the line primitive, so each step of the major axis covers one
    // logical pixel as at logical size.
    // Screen-space diagonals keep the line primitive.
    if (m_in_world && m_world_supersample > 1)
    {
        const bool x_major = std::abs(x1 - x0) >= std::abs(y1 - y0);
        // One logical unit along the minor axis: the band spans [y, y + 1) (or [x, x + 1)) at each step
        const sf::Vector2f across = x_major ? sf::Vector2f{0.0f, 1.0f} : sf::Vector2f{1.0f, 0.0f};
        const sf::Vector2f start(static_cast<float>(x0), static_cast<float>(y0));
        const sf::Vector2f end(static_cast<float>(x1), static_cast<float>(y1));
        const sf::Vertex band[4] = {{start, lineColor}, {start + across, lineColor}, {end, lineColor},
                                    {end + across, lineColor}};
        queue_untextured(band, 4, sf::PrimitiveType::TriangleStrip, line_blend);
        return;
    }

    const sf::Vertex line[2] = {{{static_cast<float>(x0), static_cast<float>(y0)}, lineColor},
                                {{static_cast<float>(x1), static_cast<float>(y1)}, lineColor}};
    queue_vertices(*m_target, line, 2, sf::PrimitiveType::Lines, sf::RenderStates(line_blend));
}

void SFMLRenderer::draw_rect_filled(int x, int y, int w, int h, const hb::shared::render::Color& color)
{
    if (color.a == 0 || w <= 0 || h <= 0) return;

    queue_rect(static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h),
               sf::Color(color.r, color.g, color.b, color.a));
}

void SFMLRenderer::draw_rect_filled_to_edges(int x, int y, int w, int h, const hb::shared::render::Color& color)
{
    // The UI area is all of the visible game here (letterbox, logical-aspect window, world pass)
    if (m_in_world || screen_rect() == m_world_rect)
    {
        draw_rect_filled(x, y, w, h, color);
        return;
    }
    if (color.a == 0 || w <= 0 || h <= 0) return;

    // Edges on the UI area's edge reach the widened view's edge (the window); callers pass either the
    // logical size or LOGICAL_MAX (one less) as the far edge, so both count
    const sf::FloatRect shown = current_screen_mapping().view;
    float left = (x <= 0) ? shown.position.x : static_cast<float>(x);
    float top = (y <= 0) ? shown.position.y : static_cast<float>(y);
    float right = (x + w >= m_width - 1) ? shown.position.x + shown.size.x : static_cast<float>(x + w);
    float bottom = (y + h >= m_height - 1) ? shown.position.y + shown.size.y : static_cast<float>(y + h);

    queue_rect(left, top, right - left, bottom - top, sf::Color(color.r, color.g, color.b, color.a));
}

void SFMLRenderer::draw_gradient_rect(float x, float y, float w, float h, const hb::shared::render::Color& left,
                                      const hb::shared::render::Color& right)
{
    if (w <= 0.0f || h <= 0.0f) return;

    const sf::Color from(left.r, left.g, left.b, left.a);
    const sf::Color to(right.r, right.g, right.b, right.a);
    const sf::Vertex quad[4] = {{{x, y}, from}, {{x + w, y}, to}, {{x, y + h}, from}, {{x + w, y + h}, to}};
    queue_untextured(quad, 4, sf::PrimitiveType::TriangleStrip);
}

void SFMLRenderer::draw_rect_outline(int x, int y, int w, int h, const hb::shared::render::Color& color, int thickness)
{
    if (color.a == 0 || w <= 0 || h <= 0 || thickness <= 0) return;

    sf::Color c(color.r, color.g, color.b, color.a);
    float fx = static_cast<float>(x);
    float fy = static_cast<float>(y);
    float fw = static_cast<float>(w);
    float fh = static_cast<float>(h);
    float ft = static_cast<float>(thickness);

    queue_rect(fx, fy, fw, ft, c);
    queue_rect(fx, fy + fh - ft, fw, ft, c);
    queue_rect(fx, fy + ft, ft, fh - 2.0f * ft, c);
    queue_rect(fx + fw - ft, fy + ft, ft, fh - 2.0f * ft, c);
}

/// <summary>Generates rounded rect corner points into an array, deduplicating coincident points.</summary>
/// <tags>rounded rect, corners, geometry</tags>
/// <returns>The number of unique points written.</returns>
static int GenerateRoundedRectPoints(sf::Vector2f* out, int maxVerts,
                                     float fx, float fy, float fw, float fh, float fr)
{
    constexpr int kSegments = 8;
    constexpr float kPi = 3.14159265f;
    constexpr float kHalfPi = kPi * 0.5f;
    constexpr float kEpsilon = 0.01f;

    sf::Vector2f pts[kSegments * 4];
    int idx = 0;
    float cornerAngles[4] = { kPi, kHalfPi, 0.0f, -kHalfPi };
    float centerX[4] = { fx + fr, fx + fw - fr, fx + fw - fr, fx + fr };
    float centerY[4] = { fy + fr, fy + fr, fy + fh - fr, fy + fh - fr };

    for (int c = 0; c < 4; ++c)
    {
        for (int i = 0; i < kSegments; ++i)
        {
            float angle = cornerAngles[c] - kHalfPi * i / (kSegments - 1);
            pts[idx++] = { centerX[c] + fr * std::cos(angle),
                           centerY[c] - fr * std::sin(angle) };
        }
    }

    int count = 0;
    for (int i = 0; i < idx && count < maxVerts; ++i)
    {
        if (count == 0 ||
            std::abs(pts[i].x - out[count - 1].x) > kEpsilon ||
            std::abs(pts[i].y - out[count - 1].y) > kEpsilon)
        {
            out[count++] = pts[i];
        }
    }
    if (count > 1 &&
        std::abs(out[count - 1].x - out[0].x) <= kEpsilon &&
        std::abs(out[count - 1].y - out[0].y) <= kEpsilon)
    {
        --count;
    }
    return count;
}

void SFMLRenderer::draw_rounded_rect_filled(int x, int y, int w, int h, int radius, const hb::shared::render::Color& color)
{
    if (color.a == 0 || w <= 0 || h <= 0) return;

    float fx = static_cast<float>(x);
    float fy = static_cast<float>(y);
    float fw = static_cast<float>(w);
    float fh = static_cast<float>(h);

    float maxRadius = (std::min)(fw, fh) * 0.5f;
    float fr = (std::min)(static_cast<float>(radius), maxRadius);

    if (fr <= 0.0f)
    {
        draw_rect_filled(x, y, w, h, color);
        return;
    }

    sf::Vector2f pts[32];
    int count = GenerateRoundedRectPoints(pts, 32, fx, fy, fw, fh, fr);
    if (count < 3) { draw_rect_filled(x, y, w, h, color); return; }

    // Use TriangleFan — avoids ConvexShape's edge-normal computation entirely.
    sf::VertexArray fan(sf::PrimitiveType::TriangleFan, count + 2);
    sf::Color c(color.r, color.g, color.b, color.a);

    fan[0].position = { fx + fw * 0.5f, fy + fh * 0.5f };
    fan[0].color = c;
    for (int i = 0; i < count; ++i)
    {
        fan[i + 1].position = pts[i];
        fan[i + 1].color = c;
    }
    fan[count + 1].position = pts[0];
    fan[count + 1].color = c;

    queue_untextured(&fan[0], fan.getVertexCount(), sf::PrimitiveType::TriangleFan);
}

void SFMLRenderer::draw_rounded_rect_outline(int x, int y, int w, int h, int radius,
                                          const hb::shared::render::Color& color, int thickness)
{
    if (color.a == 0 || w <= 0 || h <= 0 || thickness <= 0) return;

    float fx = static_cast<float>(x);
    float fy = static_cast<float>(y);
    float fw = static_cast<float>(w);
    float fh = static_cast<float>(h);

    float maxRadius = (std::min)(fw, fh) * 0.5f;
    float fr = (std::min)(static_cast<float>(radius), maxRadius);

    if (fr <= 0.0f)
    {
        draw_rect_outline(x, y, w, h, color, thickness);
        return;
    }

    float ft = static_cast<float>(thickness);

    float ifx = fx + ft;
    float ify = fy + ft;
    float ifw = fw - 2.0f * ft;
    float ifh = fh - 2.0f * ft;
    float ifr = (std::max)(0.0f, fr - ft);

    if (ifw <= 0.0f || ifh <= 0.0f)
    {
        draw_rounded_rect_filled(x, y, w, h, radius, color);
        return;
    }

    constexpr int kSegments = 8;
    constexpr float kPi = 3.14159265f;
    constexpr float kHalfPi = kPi * 0.5f;
    constexpr int totalPts = kSegments * 4;

    sf::Color sfColor(color.r, color.g, color.b, color.a);

    float cornerAngles[4] = { kPi, kHalfPi, 0.0f, -kHalfPi };

    float oCX[4] = { fx + fr, fx + fw - fr, fx + fw - fr, fx + fr };
    float oCY[4] = { fy + fr, fy + fr, fy + fh - fr, fy + fh - fr };

    float cx[4] = { ifx + ifr, ifx + ifw - ifr, ifx + ifw - ifr, ifx + ifr };
    float cy[4] = { ify + ifr, ify + ifr, ify + ifh - ifr, ify + ifh - ifr };

    sf::VertexArray strip(sf::PrimitiveType::TriangleStrip, (totalPts + 1) * 2);

    for (int corner = 0; corner < 4; ++corner)
    {
        for (int i = 0; i < kSegments; ++i)
        {
            int pi = corner * kSegments + i;
            float angle = cornerAngles[corner] - kHalfPi * i / (kSegments - 1);
            float ca = std::cos(angle);
            float sa = std::sin(angle);

            strip[pi * 2].position = { oCX[corner] + fr * ca, oCY[corner] - fr * sa };
            strip[pi * 2].color = sfColor;

            strip[pi * 2 + 1].position = { cx[corner] + ifr * ca, cy[corner] - ifr * sa };
            strip[pi * 2 + 1].color = sfColor;
        }
    }

    strip[totalPts * 2].position = strip[0].position;
    strip[totalPts * 2].color = sfColor;
    strip[totalPts * 2 + 1].position = strip[1].position;
    strip[totalPts * 2 + 1].color = sfColor;

    queue_untextured(&strip[0], strip.getVertexCount(), sf::PrimitiveType::TriangleStrip);
}

void SFMLRenderer::begin_text_batch()
{
    hb::shared::text::ITextRenderer* text_renderer = hb::shared::text::GetTextRenderer();
    if (text_renderer)
        text_renderer->begin_batch();
}

void SFMLRenderer::end_text_batch()
{
    hb::shared::text::ITextRenderer* text_renderer = hb::shared::text::GetTextRenderer();
    if (text_renderer)
        text_renderer->end_batch();
}

void SFMLRenderer::draw_text(int x, int y, std::string_view text, const hb::shared::render::Color& color)
{
    if (!m_texturesCreated)
        return;

    hb::shared::text::ITextRenderer* text_renderer = hb::shared::text::GetTextRenderer();
    if (text_renderer)
        text_renderer->draw_text(x, y, text, color);
}

void SFMLRenderer::draw_text_rect(const hb::shared::geometry::GameRectangle& rect, std::string_view text, const hb::shared::render::Color& color)
{
    if (!m_texturesCreated)
        return;

    hb::shared::text::ITextRenderer* text_renderer = hb::shared::text::GetTextRenderer();
    if (text_renderer)
    {
        text_renderer->draw_text_aligned(rect.x, rect.y, rect.width, rect.height, text, color,
                                        hb::shared::text::Align::TopCenter);
    }
}

hb::shared::render::ITexture* SFMLRenderer::create_texture(uint16_t width, uint16_t height)
{
    return new SFMLTexture(width, height);
}

/// <summary>Box-filter downscale of an sf::Image by half (2:1 in each dimension): averages 2x2 pixel blocks.</summary>
/// <tags>mipmaps, texture quality, box filter</tags>
static sf::Image downsample_half(const sf::Image& src)
{
    auto [sw, sh] = src.getSize();
    unsigned int dw = sw / 2;
    unsigned int dh = sh / 2;
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;

    sf::Image dst({dw, dh}, sf::Color::Black);

    for (unsigned int dy = 0; dy < dh; ++dy)
    {
        for (unsigned int dx = 0; dx < dw; ++dx)
        {
            unsigned int sx = dx * 2;
            unsigned int sy = dy * 2;
            // Clamp neighbours so a 1-pixel-wide or -tall source never reads out of bounds
            unsigned int sx1 = std::min(sx + 1, sw - 1);
            unsigned int sy1 = std::min(sy + 1, sh - 1);

            auto p00 = src.getPixel({sx, sy});
            auto p10 = src.getPixel({sx1, sy});
            auto p01 = src.getPixel({sx, sy1});
            auto p11 = src.getPixel({sx1, sy1});

            sf::Color avg;
            avg.r = static_cast<uint8_t>((p00.r + p10.r + p01.r + p11.r) / 4);
            avg.g = static_cast<uint8_t>((p00.g + p10.g + p01.g + p11.g) / 4);
            avg.b = static_cast<uint8_t>((p00.b + p10.b + p01.b + p11.b) / 4);
            avg.a = static_cast<uint8_t>((p00.a + p10.a + p01.a + p11.a) / 4);

            dst.setPixel({dx, dy}, avg);
        }
    }

    return dst;
}

/// <summary>A display texture of a decoded image: transparent texels bled, halved until it fits the GPU limit, filtered
/// as asked (create_texture_from_file and its in-memory forms); nullptr when the upload fails.</summary>
/// <tags>ui art, texture upload, downsample, bleed</tags>
static hb::shared::render::ITexture* make_display_texture(sf::Image image, hb::shared::render::texture_filter filter)
{
    unsigned int max_size = sf::Texture::getMaximumSize();
    auto [w, h] = image.getSize();

    // Kit sheets key transparent texels black or white: bleed them before the downsample and the upload so
    // scaled draws get no dark or light fringe (HH-0203). Each 2x2 box-filter halving below doubles how far
    // from the art a sampled texel reaches in the source image.
    const bool smooth = filter == hb::shared::render::texture_filter::smooth;
    unsigned int halvings = 0;
    for (unsigned int tw = w, th = h; tw > max_size || th > max_size; ++halvings)
    {
        tw = std::max(1u, tw / 2);
        th = std::max(1u, th / 2);
    }
    bleed_transparent_rgb(image, (smooth ? bleed_mipmap_rings : bleed_bilinear_rings) << halvings);

    while (w > max_size || h > max_size)
    {
        image = downsample_half(image);
        auto [nw, nh] = image.getSize();
        w = nw;
        h = nh;
    }

    // sf::Texture(image) throws on GPU upload failure; honour the nullptr-on-failure contract
    try
    {
        return new SFMLTexture(image, smooth);
    }
    catch (const std::exception&)
    {
        return nullptr;
    }
}

hb::shared::render::ITexture* SFMLRenderer::create_texture_from_file(const char* path, hb::shared::render::texture_filter filter)
{
    sf::Image image;
    if (!path || !image.loadFromFile(path))
        return nullptr;
    return make_display_texture(std::move(image), filter);
}

hb::shared::render::ITexture* SFMLRenderer::create_texture_from_memory(std::span<const std::uint8_t> encoded,
                                                                       hb::shared::render::texture_filter filter)
{
    sf::Image image;
    if (encoded.empty() || !image.loadFromMemory(encoded.data(), encoded.size()))
        return nullptr;
    return make_display_texture(std::move(image), filter);
}

hb::shared::render::ITexture* SFMLRenderer::create_texture_from_rgba(const hb::shared::render::image_pixels& pixels,
                                                                     hb::shared::render::texture_filter filter)
{
    if (pixels.width <= 0 || pixels.height <= 0
        || pixels.rgba.size() != static_cast<std::size_t>(pixels.width) * static_cast<std::size_t>(pixels.height) * 4)
        return nullptr;
    sf::Image image({static_cast<unsigned int>(pixels.width), static_cast<unsigned int>(pixels.height)}, pixels.rgba.data());
    return make_display_texture(std::move(image), filter);
}

hb::shared::render::image_pixels SFMLRenderer::load_image_pixels(const std::string& path)
{
    sf::Image image;
    if (!image.loadFromFile(path))
        return {};
    const sf::Vector2u size = image.getSize();
    const std::uint8_t* const data = image.getPixelsPtr();
    return {static_cast<int>(size.x), static_cast<int>(size.y),
            std::vector<std::uint8_t>(data, data + static_cast<std::size_t>(size.x) * size.y * 4)};
}

hb::shared::render::ITexture* SFMLRenderer::create_texture_from_pixels(const hb::shared::render::image_pixels& pixels)
{
    if (pixels.width <= 0 || pixels.height <= 0
        || pixels.rgba.size() != static_cast<std::size_t>(pixels.width) * static_cast<std::size_t>(pixels.height) * 4)
        return nullptr;
    // sf::Texture(image) throws on GPU upload failure; honour the nullptr-on-failure contract
    try
    {
        const sf::Image image({static_cast<unsigned int>(pixels.width), static_cast<unsigned int>(pixels.height)},
                              pixels.rgba.data());
        return new SFMLTexture(image, false);
    }
    catch (const std::exception&)
    {
        return nullptr;
    }
}

void SFMLRenderer::destroy_texture(hb::shared::render::ITexture* texture)
{
    delete texture;
}

void SFMLRenderer::draw_texture_region(hb::shared::render::ITexture* texture, float src_x, float src_y, float src_w, float src_h,
                                       float dst_x, float dst_y, float dst_w, float dst_h, float alpha)
{
    draw_texture_region(texture, src_x, src_y, src_w, src_h, dst_x, dst_y, dst_w, dst_h, alpha,
                        hb::shared::render::draw_tint{});
}

void SFMLRenderer::draw_texture_region(hb::shared::render::ITexture* texture, float src_x, float src_y, float src_w, float src_h,
                                       float dst_x, float dst_y, float dst_w, float dst_h, float alpha,
                                       const hb::shared::render::draw_tint& tint)
{
    if (!texture || src_w == 0.0f || src_h == 0.0f || dst_w <= 0.0f || dst_h <= 0.0f)
        return;
    const float opacity = std::clamp(alpha, 0.0f, 1.0f) * (static_cast<float>(tint.color.a) / 255.0f);
    const sf::Color vertex_color(tint.color.r, tint.color.g, tint.color.b,
                                 static_cast<std::uint8_t>(opacity * 255.0f));

    // A smooth image drawn scaled in screen space samples half a texel past its source rect, blending in the
    // atlas neighbour or gap beside it: its interior edges are pulled in half a texel (1:1 stays texel-exact)
    const SFMLTexture* sfml_texture = static_cast<SFMLTexture*>(texture);
    const sf::Texture& display = sfml_texture->get_display_texture();
    if (sfml_texture->is_image_mode() && display.isSmooth() && wants_ui_smoothing())
    {
        const sf::FloatRect src = inset_source(sf::FloatRect({src_x, src_y}, {src_w, src_h}), display.getSize());
        src_x = src.position.x;
        src_y = src.position.y;
        src_w = src.size.x;
        src_h = src.size.y;
    }

    // A quad with float texture coordinates, so the destination can be fractional and the texture's
    // smoothing/mipmaps do the resampling.
    const sf::Vertex top_left{{dst_x, dst_y}, vertex_color, {src_x, src_y}};
    const sf::Vertex top_right{{dst_x + dst_w, dst_y}, vertex_color, {src_x + src_w, src_y}};
    const sf::Vertex bottom_left{{dst_x, dst_y + dst_h}, vertex_color, {src_x, src_y + src_h}};
    const sf::Vertex bottom_right{{dst_x + dst_w, dst_y + dst_h}, vertex_color, {src_x + src_w, src_y + src_h}};

    // BlendAdd is dst + src * src_alpha: the kit's additive rule (dst + tint * mask * opacity).
    const sf::BlendMode blend = tint.blend == hb::shared::render::BlendMode::Additive ? sf::BlendAdd : sf::BlendAlpha;

    // A render target's texture can be drawn into again before a flush: it draws at once
    if (!sfml_texture->is_image_mode())
    {
        const sf::Vertex strip[4] = {top_left, top_right, bottom_left, bottom_right};
        sf::RenderStates states(blend);
        states.texture = &display;
        submit(*m_target, strip, 4, sf::PrimitiveType::TriangleStrip, states);
        return;
    }

    const sf::Vertex triangles[6] = {top_left, top_right, bottom_left, top_right, bottom_right, bottom_left};
    sf::RenderStates states(blend);
    states.texture = &display;
    queue_triangles(*m_target, triangles, 6, states);
}

void SFMLRenderer::draw_texture_quad(hb::shared::render::ITexture* texture, float src_x, float src_y, float src_w, float src_h,
                                     const std::array<float, 4>& xs, const std::array<float, 4>& ys,
                                     const hb::shared::render::draw_tint& tint)
{
    if (!texture)
        return;
    const auto* sfml_texture = static_cast<SFMLTexture*>(texture);
    const sf::Color color(tint.color.r, tint.color.g, tint.color.b, tint.color.a);
    const sf::Vector2f source[4] = {{src_x, src_y}, {src_x + src_w, src_y}, {src_x + src_w, src_y + src_h}, {src_x, src_y + src_h}};
    sf::Vertex corners[4];
    for (std::size_t i = 0; i < 4; i++)
        corners[i] = {{xs[i], ys[i]}, color, source[i]};
    sf::RenderStates states(tint.blend == hb::shared::render::BlendMode::Additive ? sf::BlendAdd : sf::BlendAlpha);
    states.texture = &sfml_texture->get_display_texture();
    const sf::Vertex triangles[6] = {corners[0], corners[1], corners[2], corners[0], corners[2], corners[3]};
    // A render target's texture can be drawn into again before a flush: it draws at once
    if (!sfml_texture->is_image_mode())
        submit(*m_target, triangles, 6, sf::PrimitiveType::Triangles, states);
    else
        queue_triangles(*m_target, triangles, 6, states);
}

void SFMLRenderer::queue_triangles(sf::RenderTarget& target, const sf::Vertex* vertices, std::size_t count,
                                   const sf::RenderStates& states, bool text)
{
    queue_vertices(target, vertices, count, sf::PrimitiveType::Triangles, states, text);
}

void SFMLRenderer::draw_sprite(sf::RenderTarget& target, const sf::Sprite& sprite, sf::RenderStates states)
{
    if (&target != m_target || states.shader)
    {
        submit(target, sprite, &sprite.getTexture(), states);
        return;
    }
    // sf::Sprite's strip: local corners at the rect's absolute size, texture coordinates over the rect (a negative size mirrors)
    const sf::FloatRect rect(sprite.getTextureRect());
    const sf::Vector2f size(std::abs(rect.size.x), std::abs(rect.size.y));
    const float left = rect.position.x;
    const float top = rect.position.y;
    const float right = left + rect.size.x;
    const float bottom = top + rect.size.y;
    const sf::Color color = sprite.getColor();
    const sf::Vertex top_left{{0.0f, 0.0f}, color, {left, top}};
    const sf::Vertex bottom_left{{0.0f, size.y}, color, {left, bottom}};
    const sf::Vertex top_right{{size.x, 0.0f}, color, {right, top}};
    const sf::Vertex bottom_right{size, color, {right, bottom}};
    // The strip's two triangles, sharing its bottom-left to top-right diagonal
    const sf::Vertex triangles[6] = {top_left, bottom_left, top_right, top_right, bottom_left, bottom_right};
    states.transform *= sprite.getTransform();
    states.texture = &sprite.getTexture();
    queue_triangles(target, triangles, 6, states);
}

void SFMLRenderer::queue_vertices(sf::RenderTarget& target, const sf::Vertex* vertices, std::size_t count,
                                  sf::PrimitiveType type, const sf::RenderStates& states, bool text)
{
    if (count == 0)
        return;
    // States a run does not key on draw on their own
    if (states.shader || states.coordinateType != sf::CoordinateType::Pixels || states.stencilMode != sf::StencilMode{})
    {
        submit(target, vertices, count, type, states);
        return;
    }
    if (m_ui_batch.run_count > 0 && m_ui_batch.target != &target)
        flush_ui_batch();
    m_ui_batch.target = &target;

    // Placed first, so the piece's bounds pick its run
    m_ui_placed.clear();
    const bool moved = states.transform != sf::Transform::Identity;
    sf::Vector2f low = moved ? states.transform.transformPoint(vertices[0].position) : vertices[0].position;
    sf::Vector2f high = low;
    for (std::size_t i = 0; i < count; i++)
    {
        sf::Vertex vertex = vertices[i];
        if (moved)
            vertex.position = states.transform.transformPoint(vertex.position);
        low = {(std::min)(low.x, vertex.position.x), (std::min)(low.y, vertex.position.y)};
        high = {(std::max)(high.x, vertex.position.x), (std::max)(high.y, vertex.position.y)};
        m_ui_placed.push_back(vertex);
    }
    if (type == sf::PrimitiveType::Lines)
    {
        low -= {ui_line_reach, ui_line_reach};
        high += {ui_line_reach, ui_line_reach};
    }

    const sf::FloatRect piece(low, high - low);
    ui_run& run = ui_run_for(states.texture, states.texture && states.texture->isSmooth(), states.blendMode, type, piece);
    run.text = run.text || text;
    run.vertices.insert(run.vertices.end(), m_ui_placed.begin(), m_ui_placed.end());
    if (run.pieces.empty())
    {
        run.bounds = piece;
    }
    else
    {
        const sf::Vector2f from{(std::min)(run.bounds.position.x, low.x), (std::min)(run.bounds.position.y, low.y)};
        const sf::Vector2f to{(std::max)(run.bounds.position.x + run.bounds.size.x, high.x),
                              (std::max)(run.bounds.position.y + run.bounds.size.y, high.y)};
        run.bounds = {from, to - from};
    }
    run.pieces.push_back(piece);
}

void SFMLRenderer::queue_rect(float left, float top, float width, float height, sf::Color color, const sf::BlendMode& blend)
{
    // sf::RectangleShape's fan: its local corners moved by the position, so the edges round the same way
    const sf::Vertex top_left{{left, top}, color};
    const sf::Vertex top_right{{width + left, top}, color};
    const sf::Vertex bottom_right{{width + left, height + top}, color};
    const sf::Vertex bottom_left{{left, height + top}, color};
    const sf::Vertex triangles[6] = {top_left, top_right, bottom_right, top_left, bottom_right, bottom_left};
    queue_triangles(*m_target, triangles, 6, sf::RenderStates(blend));
}

void SFMLRenderer::queue_untextured(const sf::Vertex* vertices, std::size_t count, sf::PrimitiveType type,
                                    const sf::BlendMode& blend)
{
    if (count < 3)
        return;
    m_ui_unrolled.clear();
    for (std::size_t i = 2; i < count; i++)
    {
        m_ui_unrolled.push_back(type == sf::PrimitiveType::TriangleFan ? vertices[0] : vertices[i - 2]);
        m_ui_unrolled.push_back(vertices[i - 1]);
        m_ui_unrolled.push_back(vertices[i]);
    }
    queue_triangles(*m_target, m_ui_unrolled.data(), m_ui_unrolled.size(), sf::RenderStates(blend));
}

bool SFMLRenderer::update_texture(hb::shared::render::ITexture* texture, int x, int y,
                                  const hb::shared::render::image_pixels& pixels)
{
    if (!texture || pixels.width <= 0 || pixels.height <= 0
        || pixels.rgba.size() != static_cast<std::size_t>(pixels.width) * static_cast<std::size_t>(pixels.height) * 4)
        return false;
    return static_cast<SFMLTexture*>(texture)->write_pixels(x, y, pixels.width, pixels.height, pixels.rgba.data());
}

void SFMLRenderer::set_clip_area(int x, int y, int w, int h)
{
    // Clip belongs to the current target; applied to every draw as the view's scissor.
    active_clip() = hb::shared::geometry::GameRectangle(x, y, w, h);
    apply_target_view();
}

hb::shared::geometry::GameRectangle SFMLRenderer::get_clip_area() const
{
    return active_clip();
}

bool SFMLRenderer::screenshot(const char* filename, const std::function<void()>& overlay)
{
    if (!filename || !m_render_window)
        return false;

    end_world();

    sf::Texture capture;
    if (!capture.resize(m_render_window->getSize()))
        return false;
    capture.update(*m_render_window);

    if (!overlay)
        return capture.copyToImage().saveToFile(filename);

    // Draw the overlay onto a copy of the capture, never the live frame: route screen-space draws to an
    // off-screen target of the window's size, with the same UI view, then put the window back
    sf::RenderTexture stamped;
    if (!stamped.resize(capture.getSize()))
        return false;
    stamped.clear(sf::Color::Black);
    stamped.draw(sf::Sprite(capture), sf::RenderStates(sf::BlendNone));

    m_target = &stamped;
    apply_target_view();
    overlay();
    flush_ui_batch();
    stamped.display();
    route_to_screen();

    return stamped.getTexture().copyToImage().saveToFile(filename);
}

int SFMLRenderer::get_width() const
{
    return m_width;
}

int SFMLRenderer::get_height() const
{
    return m_height;
}

int SFMLRenderer::get_width_mid() const
{
    return m_width / 2;
}

int SFMLRenderer::get_height_mid() const
{
    return m_height / 2;
}

/// <summary>Intentionally a no-op: the back buffer always stays at 640x480 (logical resolution).</summary>
/// <tags>logical resolution, fixed 640x480, window resize</tags>
/// <remarks>Window scaling is handled in end_frame() when presenting to the window.</remarks>
void SFMLRenderer::resize_back_buffer(int width, int height)
{
}

char SFMLRenderer::get_ambient_light_level() const
{
    return m_ambient_light_level;
}

void SFMLRenderer::set_ambient_light_level(char level)
{
    m_ambient_light_level = level;
}

void SFMLRenderer::color_transfer_rgb(uint32_t rgb, int* outR, int* outG, int* outB)
{
    // Extract RGB from COLORREF format (0x00BBGGRR) - keep full 8-bit values
    // SFML uses RGBA8888 natively so no conversion needed
    if (outR) *outR = static_cast<int>(rgb & 0xFF);
    if (outG) *outG = static_cast<int>((rgb >> 8) & 0xFF);
    if (outB) *outB = static_cast<int>((rgb >> 16) & 0xFF);
}

int SFMLRenderer::get_text_length(std::string_view text, int maxWidth)
{
    hb::shared::text::ITextRenderer* text_renderer = hb::shared::text::GetTextRenderer();
    if (text_renderer)
        return text_renderer->get_fitting_char_count(text, maxWidth);

    return 0;
}

int SFMLRenderer::get_text_width(std::string_view text)
{
    hb::shared::text::ITextRenderer* text_renderer = hb::shared::text::GetTextRenderer();
    if (text_renderer)
    {
        hb::shared::text::TextMetrics metrics = text_renderer->measure_text(text);
        return metrics.width;
    }

    return 0;
}

void* SFMLRenderer::get_back_buffer_native()
{
    return &m_world_target;
}

void* SFMLRenderer::get_native_renderer()
{
    // Legacy code expecting DXC_ddraw* should check renderer type first
    return this;
}
