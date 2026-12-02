// sfml_renderer.h: SFML renderer implementing hb::shared::render::IRenderer interface
//
// World pass draws into an sf::RenderTexture; screen pass draws straight to the sf::RenderWindow

#pragma once

#include "renderer.h"
#include "sfml_texture.h"
#include "output_rects.h"
#include <SFML/Graphics/RenderWindow.hpp>
#include <SFML/Graphics/RenderTexture.hpp>
#include <SFML/Graphics/Shader.hpp>
#include <SFML/Graphics/Sprite.hpp>
#include <SFML/Graphics/Vertex.hpp>
#include <cstddef>
#include <vector>
#include <string>
#include <string_view>
#include <chrono>

class SFMLRenderer : public hb::shared::render::IRenderer
{
public:
    SFMLRenderer();
    virtual ~SFMLRenderer();

    // ============== hb::shared::render::IRenderer Implementation ==============

    bool init(hb::shared::types::NativeWindowHandle hWnd) override;
    void shutdown() override;

    bool is_fullscreen() const override;
    bool is_fullscreen_stretch() const override;

    /// <summary>Anti-aliasing (HH-0206): the world composite and magnified UI art through the banded-sample shader.</summary>
    /// <tags>banded sampling, shader, pixel art smoothing</tags>
    void set_anti_aliasing(const hb::shared::render::anti_aliasing& strengths) override;
    hb::shared::render::anti_aliasing get_anti_aliasing() const override { return m_anti_aliasing; }

    void begin_frame() override;
    void end_frame() override;
    bool end_frame_check_lost_surface() override;
    bool frame_due() const override { return m_frame_due; }
    void wait_frame() override;
    hb::shared::render::frame_pacing get_frame_pacing() const override;

    void begin_world() override;
    using IRenderer::end_world;
    void end_world(float offset_x, float offset_y) override;
    void set_world_draw_offset(float x, float y) override;
    hb::shared::render::world_offset get_world_draw_offset() const override
    {
        return m_in_world ? hb::shared::render::world_offset{m_world_draw_offset.x, m_world_draw_offset.y}
                          : hb::shared::render::world_offset{};
    }
    void fill_output(const hb::shared::render::Color& color) override;
    float ui_scale() const override;
    hb::shared::render::pixel_origin ui_origin() const override;
    hb::shared::render::pixel_grid ui_pixel_grid() const override;
    hb::shared::render::screen_extent get_screen_extent() const override;
    void push_world_rect_view() override;
    void pop_world_rect_view() override;
    hb::shared::geometry::GamePoint ui_to_world(hb::shared::geometry::GamePoint ui) const override;
    hb::shared::geometry::GamePoint world_to_ui(hb::shared::geometry::GamePoint world) const override;

    uint32_t get_fps() const override;
    double get_delta_time() const override;
    double get_delta_time_ms() const override;
    uint64_t get_texture_load_count() const override { return m_texture_load_count; }
    double get_texture_load_ms() const override { return m_texture_load_ms; }
    uint64_t get_resident_gpu_bytes() const override;
    uint64_t get_resident_cpu_bytes() const override;
    /// <summary>Called by SFMLSprite after each on-demand texture load.</summary>
    /// <tags>texture load stats, debug overlay</tags>
    void note_texture_load(double ms)
    {
        ++m_texture_load_count;
        m_texture_load_ms += ms;
    }
    hb::shared::render::draw_stats get_draw_stats() const override { return m_draw_stats; }
    void flush_ui_batch() override;
    double get_pacing_spin_ms() const override { return m_pacing_spin_ms; }

    /// <summary>The one way anything of this backend draws onto a target (the renderer, sprites, text): flushes the UI
    /// batch so its quads stay underneath, counts the draw, and counts a texture switch when texture differs from the
    /// last draw's.</summary>
    /// <tags>draw calls, texture switches, ui batch, profiler</tags>
    /// <remarks>texture is what the draw binds (nullptr for none): an sf::Sprite's or sf::Text's own texture is not in
    /// states, so callers name it. Off-screen bakes (a glyph raster, a screenshot copy) do not come through here.</remarks>
    void submit(sf::RenderTarget& target, const sf::Drawable& drawable, const sf::Texture* texture,
                const sf::RenderStates& states = sf::RenderStates::Default);
    void submit(sf::RenderTarget& target, const sf::Vertex* vertices, std::size_t count, sf::PrimitiveType type,
                const sf::RenderStates& states);
    /// <summary>Adds triangles (count a multiple of 3) to the UI batch in order, their positions moved through
    /// states.transform; the batch runs on while target, texture and blend stay the same (see draw_texture_region).</summary>
    /// <tags>ui batch, triangles, text glyphs</tags>
    /// <remarks>Runs key on texture (and its filtering when queued), blend and primitive only: a draw with a shader, a
    /// stencil or pixel texture coordinates cannot share them and is submitted on its own. The caller must flush (flush_ui_batch) before it
    /// changes the pixels the queued vertices read, such as re-laying a glyph page. text: the triangles are text glyphs,
    /// so the draws of their runs also count as text draws (draw_stats::text_draws).</remarks>
    void queue_triangles(sf::RenderTarget& target, const sf::Vertex* vertices, std::size_t count, const sf::RenderStates& states,
                         bool text = false);
    /// <summary>Draws an sf::Sprite (HH-0618 world batch): queued into the batch as the two triangles of its strip when it
    /// goes to the current target with no shader, else submitted on its own.</summary>
    /// <tags>world batch, sprite, draw calls</tags>
    /// <remarks>Another target (a texture surface, SFMLSprite::DrawToSurface) is displayed and read right after without a
    /// flush, so it draws at once. The queued corners go through the same CPU transform SFML gives a 4-vertex draw.</remarks>
    void draw_sprite(sf::RenderTarget& target, const sf::Sprite& sprite, sf::RenderStates states);
    /// <summary>Drops whatever is queued without drawing it: for an owner of textures the batch may read that is going
    /// away when its target may be gone too (the text renderer's destructor, SetRenderWindow).</summary>
    void discard_ui_batch();

    void draw_pixel(int x, int y, const hb::shared::render::Color& color) override;
    void draw_line(int x0, int y0, int x1, int y1, const hb::shared::render::Color& color,
                  hb::shared::render::BlendMode blend = hb::shared::render::BlendMode::Alpha) override;
    void draw_rect_filled(int x, int y, int w, int h, const hb::shared::render::Color& color) override;
    void draw_rect_filled_to_edges(int x, int y, int w, int h, const hb::shared::render::Color& color) override;
    void draw_gradient_rect(float x, float y, float w, float h, const hb::shared::render::Color& left,
                            const hb::shared::render::Color& right) override;
    void draw_rect_outline(int x, int y, int w, int h, const hb::shared::render::Color& color,
                         int thickness = 1) override;
    void draw_rounded_rect_filled(int x, int y, int w, int h, int radius,
                               const hb::shared::render::Color& color) override;
    void draw_rounded_rect_outline(int x, int y, int w, int h, int radius,
                                const hb::shared::render::Color& color, int thickness = 1) override;

    /// <summary>Tile Batch (HH-0239): a vertex array per sheet texture, rebuilt every frame.</summary>
    /// <tags>tile batch, ground layer, hh-0239</tags>
    void draw_tile(hb::shared::sprite::ISprite& sheet, int x, int y, int frame) override;
    void flush_tile_batch() override;

    void begin_text_batch() override;
    void end_text_batch() override;
    void draw_text(int x, int y, std::string_view text, const hb::shared::render::Color& color) override;
    void draw_text_rect(const hb::shared::geometry::GameRectangle& rect, std::string_view text, const hb::shared::render::Color& color) override;

    hb::shared::render::ITexture* create_texture(uint16_t width, uint16_t height) override;
    hb::shared::render::ITexture* create_texture_from_file(const char* path, hb::shared::render::texture_filter filter) override;
    hb::shared::render::image_pixels load_image_pixels(const std::string& path) override;
    hb::shared::render::ITexture* create_texture_from_pixels(const hb::shared::render::image_pixels& pixels) override;
    hb::shared::render::ITexture* create_texture_from_memory(std::span<const std::uint8_t> encoded,
                                                             hb::shared::render::texture_filter filter) override;
    hb::shared::render::ITexture* create_texture_from_rgba(const hb::shared::render::image_pixels& pixels,
                                                           hb::shared::render::texture_filter filter) override;
    void destroy_texture(hb::shared::render::ITexture* texture) override;
    bool update_texture(hb::shared::render::ITexture* texture, int x, int y,
                        const hb::shared::render::image_pixels& pixels) override;
    void draw_texture_region(hb::shared::render::ITexture* texture, float src_x, float src_y, float src_w, float src_h,
                             float dst_x, float dst_y, float dst_w, float dst_h, float alpha) override;
    void draw_texture_region(hb::shared::render::ITexture* texture, float src_x, float src_y, float src_w, float src_h,
                             float dst_x, float dst_y, float dst_w, float dst_h, float alpha,
                             const hb::shared::render::draw_tint& tint) override;
    void draw_texture_quad(hb::shared::render::ITexture* texture, float src_x, float src_y, float src_w, float src_h,
                           const std::array<float, 4>& xs, const std::array<float, 4>& ys,
                           const hb::shared::render::draw_tint& tint) override;

    void set_clip_area(int x, int y, int w, int h) override;
    hb::shared::geometry::GameRectangle get_clip_area() const override;

    bool screenshot(const char* filename, const std::function<void()>& overlay = {}) override;

    int get_width() const override;
    int get_height() const override;
    int get_width_mid() const override;
    int get_height_mid() const override;
    void resize_back_buffer(int width, int height) override;

    char get_ambient_light_level() const override;
    void set_ambient_light_level(char level) override;

    void color_transfer_rgb(uint32_t rgb, int* outR, int* outG, int* outB) override;

    int get_text_length(std::string_view text, int maxWidth) override;
    int get_text_width(std::string_view text) override;

    void* get_back_buffer_native() override;

    void* get_native_renderer() override;

    // ============== SFML-Specific Access ==============

    /// <summary>The target every draw goes to: the world target inside begin_world/end_world, else the window through the UI
    /// view.</summary>
    /// <remarks>Sprites, text and primitives must draw here, never to a fixed target.</remarks>
    sf::RenderTarget* get_current_target() { return m_target; }

    /// <summary>Window pixels per logical unit for text drawn now: the screen-space rect in force (the UI rect, or the world
    /// rect inside push/pop_world_rect_view), 1 in the world pass.</summary>
    /// <tags>text scale, ui scale, crisp text</tags>
    float text_scale() const { return m_in_world ? 1.0f : rect_scale(screen_rect()); }

    /// <summary>Screen space: move a logical (UI-unit) point so it lands on a whole window pixel through the UI view, using
    /// the same integer viewport SFML rasterises with.</summary>
    /// <tags>pixel snapping, screen space, crisp</tags>
    /// <remarks>Identity when the UI is 1:1.</remarks>
    sf::Vector2f snap_to_output_pixel(sf::Vector2f logical) const;
    /// <summary>Screen space: window pixels per logical unit on each axis through that same integer viewport (the axes differ
    /// when the UI is stretched); (0, 0) when the viewport is empty.</summary>
    /// <tags>ui scale, per-axis stretch, screen space</tags>
    sf::Vector2f output_pixels_per_unit() const;

    /// <summary>True inside a world pass drawn into a supersampled target (HH-0141): a sprite drawn here magnifies, so
    /// bilinear sampling would blur it and bleed neighbouring frames where at logical size it was exact.</summary>
    /// <tags>supersampling, hh-0141, world pass, sprite smoothing</tags>
    bool in_supersampled_world() const { return m_in_world && m_world_supersample > 1; }

    /// <summary>True when a draw now goes to screen space and the UI is scaled away from 1:1: sprites should sample bilinear
    /// for that draw, like the world composite.</summary>
    /// <tags>ui smoothing, bilinear, pixel art, scaled ui</tags>
    bool wants_ui_smoothing() const
    {
        return !m_in_world
            && (screen_rect().size.x != static_cast<float>(m_width) || screen_rect().size.y != static_cast<float>(m_height));
    }

    /// <summary>Set the window to render to (called from SFMLWindow).</summary>
    /// <remarks>This also creates the render textures since they need an OpenGL context.</remarks>
    void SetRenderWindow(sf::RenderWindow* window);

    /// <summary>Additive offset shader for PutTransSpriteRGB emulation.</summary>
    /// <tags>additive blend, tint shader, legacy putTransSpriteRGB</tags>
    const sf::Shader* get_additive_offset_shader() const;

    /// <summary>The UI anti-aliasing shader for one alpha-blended screen-space draw of texture under wants_ui_smoothing, its
    /// uniforms set for that texture; nullptr at UI strength 100 (the texture's plain bilinear) or without shaders.</summary>
    /// <tags>anti-aliasing, ui art, shader, alpha blend</tags>
    /// <remarks>A draw at 1:1 or minified passes through the shader unchanged.</remarks>
    const sf::Shader* ui_aa_shader(const sf::Texture& texture);

    /// <summary>src (texels, a negative size mirrors) with each edge that lies inside the texture pulled in half a texel: a
    /// smooth draw of an atlas piece that is scaled then never samples its neighbours or the gap beside it.</summary>
    /// <tags>texture bleed, atlas seams, edge inset</tags>
    /// <remarks>The destination is not shrunk to match, so the piece is stretched by one texel over its width (about 3% on a
    /// 32 px piece) and loses half its outer texel ring; accepted, as only scaled UI draws take this path.</remarks>
    static sf::FloatRect inset_source(sf::FloatRect src, sf::Vector2u texture_size);

    /// <summary>The display state SFMLWindow mirrors here (SFMLWindow::push_display_state).</summary>
    /// <tags>display state, window mirror</tags>
    void set_fullscreen(bool fullscreen);
    void set_fullscreen_stretch(bool stretch);

    /// <summary>Engine-owned frame rate control (called from SFMLWindow): the software cap in Hz, fractional so it can match
    /// the display's exact period; 0 = no cap (unlimited, or vsync pacing). background: the cap is the unfocused
    /// throttle, which limits drawn frames only; the loop still ticks every background_update_tick.</summary>
    /// <tags>frame cap, fps limit, background throttle</tags>
    void SetFramerateLimit(double rate_hz, bool background);
    double GetFramerateLimit() const;
    /// <summary>Vsync on (SFMLWindow::push_display_state, after every apply and window create): watch the present gaps, and if
    /// the driver ignores the swap interval (the median gap well under the refresh period) cap at the monitor's exact
    /// rate.</summary>
    /// <tags>vsync, frame pacing, display state</tags>
    /// <remarks>A call with the same vsync, rate and window keeps an earlier verdict; any change clears it. monitor_hz 0 = the
    /// platform cannot tell (Linux): several windows in a row whose gaps do not sit on one plausible refresh period
    /// count as unpaced, and the fallback caps at 60 Hz. The watch keeps running under the fallback and lifts it when
    /// gaps spread over whole refreshes again. A present call that blocks (the display wait) vetoes and lifts the cap
    /// and ends the watch for this context.</remarks>
    void set_vsync_watch(bool vsync, double monitor_hz);

private:
    bool CreateRenderTextures();

    sf::Vector2f get_output_size() const;
    void update_output_rects();
    /// <summary>Screen space: the logical region the view shows (0..logical, or wider when the UI rect is narrower than the
    /// world rect) and the window rect it lands in.</summary>
    /// <tags>widescreen, screen space, view mapping</tags>
    struct screen_mapping
    {
        sf::FloatRect view;
        sf::FloatRect viewport;
    };
    screen_mapping current_screen_mapping() const;
    /// <summary>The same for a given screen rect (the UI rect, or the world rect inside push_world_rect_view).</summary>
    /// <tags>screen space, world rect, hud</tags>
    screen_mapping screen_mapping_for(const sf::FloatRect& rect) const;
    // Logical units of one rect -> logical units of another, through window pixels; identity when equal
    hb::shared::geometry::GamePoint map_between(const sf::FloatRect& from, const sf::FloatRect& to,
        hb::shared::geometry::GamePoint point) const;
    /// <summary>Window pixels per logical unit of rect, on the smaller axis.</summary>
    float rect_scale(const sf::FloatRect& rect) const;
    /// <summary>1:1 view over the window in output pixels, no scissor.</summary>
    /// <tags>output pixels, fades, 1:1 view</tags>
    sf::View output_view() const;
    /// <summary>Make the window the current target, drawing through the UI view.</summary>
    void route_to_screen();
    /// <summary>After the window is set or recreated: recompute rects and re-route screen-space draws.</summary>
    void refresh_routing();
    /// <summary>Apply the current target's view and clip (as a view scissor, rounded outward to whole pixels).</summary>
    /// <tags>scissor, clip, render target</tags>
    void apply_target_view();
    hb::shared::geometry::GameRectangle& active_clip();
    const hb::shared::geometry::GameRectangle& active_clip() const;

    sf::RenderWindow* m_render_window;  // Not owned, set by SFMLWindow
    bool m_texturesCreated;
    sf::RenderTexture m_world_target;   // World pass at logical size x m_world_supersample, composited in end_world

    // The world target is the logical size times a whole factor (nearest sprites stay uniform), so an entity's
    // draw offset can sit between logical pixels; the composite then scales the larger target onto the world rect.
    // 1 when the world rect is no larger than the logical size.
    static constexpr int max_world_supersample = 2;
    int m_world_supersample_limit = max_world_supersample;  // lowered to 1 for the session if a larger target fails
    int m_world_supersample = 1;
    // Logical units the world target extends past the logical size on the right and bottom: what the composite's
    // sub-pixel shift (end_world's offset, under one unit) reveals (HH-0239 C3)
    static constexpr int world_margin = 1;
    sf::Vector2f m_world_draw_offset;   // set_world_draw_offset, logical units, a multiple of 1/m_world_supersample
    /// <summary>Size the world target for this frame's world rect (begin_world).</summary>
    /// <tags>supersampling, world pass, render target</tags>
    void fit_world_target();
    /// <summary>The world target's drawn area, margin included, in target pixels.</summary>
    /// <tags>supersampling, margin, world render target</tags>
    sf::Vector2f world_target_size() const
    {
        return {static_cast<float>((m_width + world_margin) * m_world_supersample),
                static_cast<float>((m_height + world_margin) * m_world_supersample)};
    }

    // Draw routing
    sf::RenderTarget* m_target;         // Current target: &m_world_target or m_render_window
    bool m_in_world;
    sf::Vector2f m_output_size;         // Window client size in pixels, for this frame
    sf::FloatRect m_world_rect;         // Where the world target lands in the window (pixels)
    sf::FloatRect m_ui_rect;            // Where the 800x600 UI space lands in the window (pixels)
    int m_world_rect_view_depth = 0;    // >0: screen-space draws map 800x600 onto m_world_rect (HUD)
    /// <summary>Where screen-space draws land now: the world rect inside push/pop_world_rect_view, else the UI rect.</summary>
    /// <tags>screen space, hud, world rect</tags>
    const sf::FloatRect& screen_rect() const { return m_world_rect_view_depth > 0 ? m_world_rect : m_ui_rect; }

    // Display properties
    int m_width;
    int m_height;
    bool m_fullscreen;
    bool m_fullscreen_stretch;
    hb::shared::geometry::GameRectangle m_world_clip;   // Logical units, world target
    hb::shared::geometry::GameRectangle m_screen_clip;  // Logical units, UI space on the window

    /// <summary>Engine-owned frame timing m_fps_limit is the cap in effect: the requested one, else the vsync fallback.</summary>
    /// <tags>frame cap, fps limit, background throttle</tags>
    void apply_frame_cap();
    /// <summary>present_ms: present-to-present gap; call_ms: time inside the present call (a vsync wait shows here).</summary>
    /// <tags>vsync, frame pacing, present timing</tags>
    void watch_vsync(double present_ms, double call_ms);
    static constexpr std::size_t vsync_watch_frames = 120;
    static constexpr double vsync_ignored_ratio = 0.75;  // median gap under 3/4 of the period: not pacing
    static constexpr double vsync_assumed_hz = 60.0;     // the fallback cap where the platform cannot tell the rate
    // Unknown rate (Linux): a window is paced when its median gap is no shorter than the fastest plausible
    // display's period, most gaps sit on whole multiples of the median and p10-p50 spread is small; the fallback
    // needs that many unpaced windows in a row
    static constexpr double vsync_fastest_plausible_hz = 500.0;
    static constexpr double vsync_grid_tolerance = 0.15;         // of the period, around each whole multiple
    static constexpr double vsync_paced_grid_share = 0.75;
    static constexpr double vsync_paced_spread_ratio = 0.2;      // p10-p50 spread within a fifth of the median
    static constexpr int vsync_unpaced_windows_needed = 3;       // unpaced windows in a row before the cap (any rate)
    // Under the fallback cap: p25-p75 spread over a quarter of the cap's period, and over the floor (the cap's
    // own pacing jitter plus the render work's), means a display paces; that many recovered windows in a row
    // lift it, doubling after each lift (2, 4, 8); once the last allowed spread lift is undone the cap stays
    // until set_vsync_watch resets
    static constexpr double vsync_recovered_spread_ratio = 0.25;
    static constexpr double vsync_recovered_spread_floor_ms = 2.5;
    static constexpr int vsync_lift_windows_needed = 2;
    static constexpr int vsync_max_spread_lifts = 3;
    int lift_windows_needed() const { return vsync_lift_windows_needed << m_vsync_lifts; }  // m_vsync_lifts < max here
    // A median present call this long, and this share of the median gap, means the swap interval is honoured
    static constexpr double vsync_blocking_floor_ms = 1.0;
    static constexpr double vsync_blocking_share = 0.25;
    static constexpr double vsync_rate_tolerance_hz = 0.5;       // rates closer than this are the same display rate
    double m_fps_limit;
    double m_requested_fps_limit = 0.0;
    bool m_vsync_watch = false;
    bool m_vsync_window_changed = true;  // SetRenderWindow since the last set_vsync_watch
    double m_vsync_monitor_hz = 0.0;     // the window's monitor rate; 0 = unknown
    double m_vsync_fallback_hz = 0.0;
    int m_vsync_unpaced_windows = 0;     // unpaced windows in a row
    int m_vsync_recovered_windows = 0;   // under the fallback: recovered windows in a row
    int m_vsync_lifts = 0;               // fallback lifts by spread since the last watch reset
    bool m_vsync_blocking_seen = false;  // presents blocked in this context: vsync honoured, the watch stops
    std::vector<double> m_vsync_samples;
    std::vector<double> m_vsync_call_samples;
    // wait_frame's grid: the deadline the current frame started at, advanced one m_frame_period per presented frame
    std::chrono::steady_clock::time_point m_frame_deadline;
    std::chrono::steady_clock::duration m_frame_period;
    bool m_background_cap = false;  // the cap is the unfocused throttle (SetFramerateLimit)
    bool m_presented = false;       // end_frame presented since the last wait_frame
    bool m_frame_due = true;        // frame_due: the deadline was reached
    // Under the background throttle the loop wakes at least this often, so updates keep running at about 100 Hz
    static constexpr std::chrono::milliseconds background_update_tick{10};

    // Frame metrics (tracked at actual present)
    uint32_t m_fps;
    uint32_t m_framesThisSecond;
    double m_delta_time;
    double m_fps_accumulator;
    std::chrono::steady_clock::time_point m_lastPresentedFrameTime;
    uint64_t m_texture_load_count = 0;
    double m_texture_load_ms = 0.0;
    hb::shared::render::draw_stats m_draw_stats;
    const sf::Texture* m_last_draw_texture = nullptr;   // compared, never dereferenced
    /// <summary>Counts one submitted draw and its texture switch (submit, the batch flushes).</summary>
    void count_draw(const sf::Texture* texture);
    double m_pacing_spin_ms = 0.0;
    void pace_until(std::chrono::steady_clock::time_point deadline);  // precise_sleep_until, its spin counted
    /// <summary>Under vsync with no software cap, after the present: sleeps until vsync_present_margin before the queued swap's
    /// refresh, then glFinish waits for it, so the driver's wait is short instead of a whole frame spent spinning a
    /// core in the kernel in the next frame's first GL call (NVIDIA's GL driver, HH-0628).</summary>
    void wait_for_refresh();
    // Wake this long before the refresh is due: the 1 ms timer can wake a millisecond late
    static constexpr std::chrono::microseconds vsync_present_margin{3000};
    std::chrono::steady_clock::time_point m_last_refresh;  // when the last wait_for_refresh saw its swap land
    std::chrono::steady_clock::time_point m_refresh_rate_checked;  // wait_for_refresh's last monitor rate read
    static constexpr std::chrono::seconds refresh_rate_check_interval{1};

    /// <summary>Tile batch: one bucket per sheet texture queued since the last flush, first m_tile_bucket_count in use.</summary>
    /// <tags>tile batch, vertex array, texture sheet</tags>
    /// <remarks>A bucket keeps its vertex storage across frames (vertices past count are stale); textures are never held past
    /// a flush, as a sheet can be unloaded or swapped between frames.</remarks>
    struct tile_bucket
    {
        const sf::Texture* texture = nullptr;
        std::vector<sf::Vertex> vertices;
        std::size_t count = 0;
    };
    /// <summary>The UI batch (HH-0618): queued triangles and lines on one target, kept as runs that each share a texture,
    /// a blend and a primitive and draw as one call each, in order, at flush_ui_batch.</summary>
    /// <tags>ui batch, vertex array, draw order, run merging</tags>
    /// <remarks>A queued piece joins the last run with its texture and blend when nothing queued after that run overlaps
    /// it: pieces that share no pixel give the same picture in either order, and overlapping ones keep theirs. So a
    /// dialog's kit art and labels, alternating but side by side, fall into a few runs. The storage is kept across
    /// flushes. Flushed before every other draw (submit), before any view, clip or target change, and when a texture it
    /// reads is destroyed or re-filtered (SFMLTexture's release hook).</remarks>
    struct ui_run
    {
        const sf::Texture* texture = nullptr;
        sf::BlendMode blend = sf::BlendAlpha;
        sf::PrimitiveType primitive = sf::PrimitiveType::Triangles;   // or Lines
        bool text = false;                  // it holds text glyphs (queue_triangles)
        bool smooth = false;                // the texture's filtering when queued, put back for the draw (a sprite smooths its sheet for one draw)
        std::vector<sf::Vertex> vertices;
        std::vector<sf::FloatRect> pieces;  // the bounds of each queued piece, in target view units
        sf::FloatRect bounds;               // all of them
    };
    struct ui_batch
    {
        sf::RenderTarget* target = nullptr;
        std::vector<ui_run> runs;   // the first run_count are in use
        std::size_t run_count = 0;
    };
    ui_batch m_ui_batch;
    std::vector<sf::Vertex> m_ui_placed;   // queue_vertices' piece, transformed, before it joins a run (storage kept)
    std::vector<sf::Vertex> m_ui_unrolled; // queue_untextured's triangles (storage kept)
    // How many runs back a piece may move: past that the overlap tests cost more than the draw calls they save
    static constexpr std::size_t ui_run_lookback = 32;
    // A line's piece is its end points' box widened by this, in view units, to hold every pixel the line lights at any
    // view scale down to a quarter
    static constexpr float ui_line_reach = 2.0f;
    /// <summary>Adds Triangles or Lines to the UI batch in order (queue_triangles); a Lines piece's bounds are widened by
    /// ui_line_reach.</summary>
    void queue_vertices(sf::RenderTarget& target, const sf::Vertex* vertices, std::size_t count, sf::PrimitiveType type,
                        const sf::RenderStates& states, bool text = false);
    /// <summary>The run a piece with these states and bounds joins: an earlier one when nothing after it overlaps, else a
    /// new run at the end.</summary>
    ui_run& ui_run_for(const sf::Texture* texture, bool smooth, const sf::BlendMode& blend, sf::PrimitiveType primitive,
                       const sf::FloatRect& piece);
    /// <summary>True when any piece of the run shares area with rect (edges that only touch do not).</summary>
    static bool overlaps(const ui_run& run, const sf::FloatRect& rect);
    /// <summary>Queues an untextured rect on the current target, its corners placed as sf::RectangleShape places them, so
    /// it covers the same pixels as the shape drawn on its own.</summary>
    /// <tags>ui batch, rect fill, lines</tags>
    void queue_rect(float left, float top, float width, float height, sf::Color color, const sf::BlendMode& blend = sf::BlendAlpha);
    /// <summary>Queues untextured vertices given as a triangle strip or fan, as the triangles the GPU would draw from them.</summary>
    void queue_untextured(const sf::Vertex* vertices, std::size_t count, sf::PrimitiveType type,
                          const sf::BlendMode& blend = sf::BlendAlpha);

    std::vector<tile_bucket> m_tile_buckets;
    std::size_t m_tile_bucket_count = 0;
    std::size_t m_tile_bucket_last = 0;  // the bucket the last tile went to: neighbouring tiles mostly share a sheet
    tile_bucket& tile_bucket_for(const sf::Texture& texture);

    // Ambient light level
    char m_ambient_light_level;

    // Additive offset shader (PutTransSpriteRGB emulation)
    sf::Shader m_additive_offset_shader;
    bool m_additive_offset_shader_loaded = false;

    /// <summary>Anti-aliasing (HH-0206): one banded-sample program, an instance each for the world composite and the UI so
    /// neither re-sets the other's uniforms.</summary>
    /// <tags>anti-aliasing, shader loading, banded sampling</tags>
    /// <remarks>Without them every strength draws plain bilinear.</remarks>
    void load_aa_shaders();
    void update_aa_uniforms();
    /// <summary>The shader's band uniform for a strength: output px and texels, for an art pixel art_pixel_texels wide.</summary>
    /// <tags>anti-aliasing, band width, shader uniform</tags>
    static sf::Glsl::Vec2 aa_band(int strength, float art_pixel_texels);
    hb::shared::render::anti_aliasing m_anti_aliasing;
    sf::Shader m_world_aa_shader;
    sf::Shader m_ui_aa_shader;
    bool m_aa_shaders_loaded = false;
    sf::Vector2u m_ui_aa_texture_size;   // the texture_size the UI instance holds, so a run of draws sets it once

};
