// sfml_window.h: Pure SFML window implementing hb::shared::render::IWindow interface
//
// Supports two-phase initialization:
//   1. Allocate (constructor) — store default params
//   2. Configure via setters — write to staged params (no OS window yet)
//   3. realize() — create the OS window from staged params
// After realize(), setters modify the live OS window directly.

#pragma once

#include "window.h"
#include "input.h"  // For KeyCode enum
#include "output_rects.h"
#include <SFML/Graphics/RenderWindow.hpp>
#include <SFML/Window/Keyboard.hpp>
#include <chrono>
#include <string>
#include <vector>

class SFMLWindow : public hb::shared::render::IWindow
{
public:
    SFMLWindow();
    virtual ~SFMLWindow();

    // ============== hb::shared::render::IWindow Implementation ==============

    bool realize() override;
    void destroy() override;
    bool is_open() const override;
    void close() override;

    hb::shared::types::NativeWindowHandle get_handle() const override;
    int get_width() const override;
    int get_height() const override;
    bool is_fullscreen() const override;
    bool is_active() const override;

    bool apply_display_settings(const hb::shared::render::display_settings& settings) override;
    const hb::shared::render::display_settings& get_display_settings() const override;
    bool is_window_mode_supported(hb::shared::render::window_mode::type mode) const override;
    hb::shared::render::display_mode get_desktop_mode() const override;
    double get_refresh_rate() const override;
    std::vector<hb::shared::render::resolution_option> get_resolution_options() const override;
    std::vector<hb::shared::render::refresh_option> get_refresh_options() const override;

    void show() override;
    void hide() override;
    void set_title(const char* title) override;

    void set_background_fps_limit(int limit) override;
    int get_background_fps_limit() const override;
    void set_fps_ceiling(int limit) override;
    int get_fps_ceiling() const override;

    void set_native_instance(hb::shared::types::NativeInstance instance) override;
    void set_icon_resource_id(int id) override;

    void set_icon(unsigned int width, unsigned int height, const unsigned char* rgba_pixels) override;

    void set_mouse_cursor_visible(bool visible) override;
    void set_mouse_capture_enabled(bool enabled) override;

    void show_message_box(const char* title, const char* message) override;

    bool process_messages() override;
    void wait_for_message() override;

    void window_to_ui(int window_x, int window_y, int& ui_x, int& ui_y) const override;
    void ui_to_window(int ui_x, int ui_y, int& window_x, int& window_y) const override;
    void clamp_ui(int& ui_x, int& ui_y) const override;

    void set_event_handler(hb::shared::render::IWindowEventHandler* handler) override;
    hb::shared::render::IWindowEventHandler* get_event_handler() const override;

    // ============== SFML-Specific Access ==============

    sf::RenderWindow* GetRenderWindow() { return &m_renderWindow; }
    const sf::RenderWindow* GetRenderWindow() const { return &m_renderWindow; }

    /// <summary>Push the display state the renderer mirrors (letterbox, stretch, vsync, frame cap); called by apply and when a
    /// renderer is linked after realize().</summary>
    /// <tags>display state, vsync, letterbox sync</tags>
    void push_display_state();

private:
    /// <summary>Create (or recreate) the OS window for m_display; false when the result differs from the request.</summary>
    /// <tags>window recreate, display settings, fullscreen switch</tags>
    bool create_native_window();
    /// <summary>Exclusive only: switch the monitor to m_display.refresh_rate; false when the driver refuses.</summary>
    /// <tags>exclusive fullscreen, monitor mode, refresh switch</tags>
    bool apply_exclusive_refresh_rate();
    /// <summary>Re-point input and the renderer at the recreated window.</summary>
    /// <tags>window recreate, input rebind</tags>
    void relink_window();
    /// <summary>The software frame cap in Hz for the current state: the lowest of the background throttle, the screen's
    /// ceiling and the refresh setting (0 = unlimited; none under vsync, the present paces), at the monitor's exact
    /// rate when it rounds to the cap.</summary>
    /// <tags>fps cap, background throttle, software frame limit</tags>
    double current_frame_cap() const;
    /// <summary>Unfocused with the background throttle on: the cap limits the drawn frames only, the loop keeps updating.</summary>
    /// <tags>background throttle, unfocused, fps cap</tags>
    bool background_throttled() const;

    static KeyCode SfmlKeyToKeyCode(sf::Keyboard::Key key);

    /// <summary>Converts a key event's key and scancode to a KeyCode; Print Screen has no sf::Keyboard::Key, so it maps from the scancode.</summary>
    /// <tags>keyboard, scancode, print screen, input</tags>
    static KeyCode EventToKeyCode(sf::Keyboard::Key key, sf::Keyboard::Scancode scancode);

    /// <summary>Transform window coordinates to logical game coordinates (640x480).</summary>
    /// <tags>mouse mapping, logical coordinates, letterbox</tags>
    void TransformMouseCoords(int windowX, int windowY, int& logicalX, int& logicalY) const;

    /// <summary>The world and UI rects for the current client size: the one copy both mapping directions use.</summary>
    /// <tags>letterbox, mouse mapping, ui rect</tags>
    output_rects current_output_rects() const;
    /// <summary>The range the mouse can reach in UI units for these rects (TransformMouseCoords clamps to it).</summary>
    /// <tags>mouse clamp, ui coordinates, letterbox</tags>
    static void clamp_ui(const output_rects& rects, int& ui_x, int& ui_y);

    /// <summary>Apply cursor grab based on mode: skip in fullscreen (cursor already confined), apply user preference in
    /// windowed mode.</summary>
    /// <tags>mouse capture, cursor grab, fullscreen</tags>
    void apply_cursor_grab();

    /// <summary>Center the window on the monitor it currently occupies.</summary>
    /// <tags>window placement, monitor</tags>
    /// <remarks>Fullscreen: position at monitor origin. Windowed: center in work area.</remarks>
    void center_on_current_monitor();

    void move_window(int x, int y, int width, int height);

    /// <summary>Notice a desktop resolution change (polled, about once a second) and fit the window to it.</summary>
    /// <tags>desktop resolution, polling, window fit</tags>
    void watch_desktop_mode();
    /// <summary>Borderless: rebuild at the new desktop.</summary>
    /// <tags>borderless, desktop resize</tags>
    /// <remarks>Windowed: shrink to the largest offered size that fits the monitor's work area, for this session only (the
    /// saved size is untouched), else re-centre.</remarks>
    void fit_to_desktop();
    /// <summary>Shrink a windowed client size that no longer fits to the largest offered size that does; true when it changed.
    /// work_area: fit the monitor's work area less the title bar (the desktop watcher), else the desktop (an applied
    /// request, as the offered list and the start-up snap cap it).</summary>
    /// <tags>windowed mode, work area, shrink to fit</tags>
    bool fit_windowed_size(int& width, int& height, bool work_area) const;

    /// <summary>On Windows, clip the OS cursor to the rendered area (letterbox region) in fullscreen non-stretch mode.</summary>
    /// <tags>cursor clip, letterbox, mouse confinement, fullscreen</tags>
    /// <remarks>No-op on Linux and in windowed mode.</remarks>
    void update_cursor_clip();

    sf::RenderWindow m_renderWindow;
    hb::shared::types::NativeWindowHandle m_handle;  // Native handle for compatibility
    hb::shared::render::IWindowEventHandler* m_event_handler;
    bool m_realized;
    bool m_open;
    bool m_active;

    // Staged/live params
    std::string m_title;
    hb::shared::render::display_settings m_display;  // staged before realize, in effect after
    int m_width;   // live client size (m_display holds the configured size)
    int m_height;
    bool m_in_exclusive;  // the monitor is switched to an exclusive mode right now
    mutable hb::shared::render::display_mode m_desktop_cache;  // the desktop mode, kept while exclusive hides it
    bool m_mouse_capture_enabled;
    int m_background_fps_limit;  // 0 = disabled, >0 = throttle to this FPS on focus loss
    int m_fps_ceiling;  // 0 = none, >0 = the screen's own frame-rate ceiling (set_fps_ceiling)
    hb::shared::types::NativeInstance m_nativeInstance;
    int m_icon_resource_id;
    sf::Vector2u m_watched_desktop{};  // the desktop size last seen by watch_desktop_mode (0 until first look)
    std::chrono::steady_clock::time_point m_desktop_checked_at{};
};
