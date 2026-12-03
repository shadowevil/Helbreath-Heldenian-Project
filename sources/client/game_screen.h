// Base class of every game screen: lifecycle methods, SCREEN_TYPE identification and helpers that delegate to CGame.

#pragma once

#include "common_types.h"
#include "game_mode.h"
#include "claude_testing.h"
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

enum class KeyCode : int;
class CGame;
class GameModeManager;
namespace cc { class control_collection; }

/// <summary>Defines a screen's type id from its class name; add SCREEN_TYPE(ClassName) in the public section of the screen class.</summary>
#define SCREEN_TYPE(ClassName) \
    static constexpr ScreenTypeId screen_type_id = #ClassName; \
    ScreenTypeId get_type_id() const override { return screen_type_id; }

class IGameScreen
{
public:
    using ScreenTypeId = const char*;

    explicit IGameScreen(CGame* game);
    virtual ~IGameScreen() = default;

    // Prevent copying/moving - screens own state and should not be copied
    IGameScreen(const IGameScreen&) = delete;
    IGameScreen& operator=(const IGameScreen&) = delete;
    IGameScreen(IGameScreen&&) = delete;
    IGameScreen& operator=(IGameScreen&&) = delete;

    // ============== Core Lifecycle (pure virtual) ==============
    /// <summary>Called once when the screen becomes active, after the previous screen's on_uninitialize.</summary>
    virtual void on_initialize() = 0;

    /// <summary>Called once when the screen is about to be replaced, before the new screen's on_initialize.</summary>
    virtual void on_uninitialize() {}

    /// <summary>Called each frame to update logic, handle input and process state changes.</summary>
    virtual void on_update() = 0;

    /// <summary>Called each frame to render the screen, after begin_frame and before end_frame.</summary>
    virtual void on_render() = 0;

    virtual ScreenTypeId get_type_id() const = 0;

    /// <summary>Returns the GameMode this screen represents, for auto-registration.</summary>
    /// <remarks>Override in screen classes; overlays keep the default GameMode::Null.</remarks>
    virtual GameMode get_game_mode() const;

    /// <summary>Whether the overlay system draws a full-screen dim behind this overlay.</summary>
    /// <tags>overlay, dim</tags>
    /// <remarks>Override to false for overlays that draw their own background (the dev console).</remarks>
    virtual bool wants_background_dim() const { return true; }

    /// <summary>Called when a text character is entered (WM_CHAR, SFML TextEntered); returns true if handled, for example auto-activated chat input.</summary>
    /// <tags>chat input, typing</tags>
    /// <remarks>The universal on_text_char forwarding happens regardless of the return value.</remarks>
    virtual bool on_text_input(uint32_t codepoint) { return false; }

    /// <summary>Called on key press or release events routed from CGame::on_key_event; returns true if handled, false to fall through.</summary>
    virtual bool on_key_down(KeyCode key) { return false; }
    virtual bool on_key_up(KeyCode key) { return false; }

    /// <summary>Called when a server response arrives in log_response_handler; returns true if this screen handled it, which stops further processing.</summary>
    /// <tags>login server, response</tags>
    /// <remarks>Optional: not all screens need it.</remarks>
    virtual bool on_net_response(uint16_t response_type, char* data, uint32_t msg_size) { return false; }

    /// <summary>Called when a game server message arrives in game_recv_msg_handler; returns true if this screen handled it, which stops further processing.</summary>
    /// <tags>game server, message</tags>
    /// <remarks>Optional: not all screens need it.</remarks>
    virtual bool on_game_msg(uint32_t msg_id, uint16_t msg_type, char* data, uint32_t msg_size) { return false; }

    /// <summary>Per-screen fade timing, overridable; defaults to DEFAULT_FADE_DURATION.</summary>
    /// <tags>screen transition, fade</tags>
    virtual float get_fade_in_duration() const;
    virtual float get_fade_out_duration() const;

    /// <summary>Called just before fade-out begins when this screen is being replaced; use it for cleanup or state saving that must happen before the transition starts.</summary>
    /// <tags>screen transition, fade</tags>
    virtual void on_transition_out() {}

#ifdef DEF_CLAUDE_TESTING
    /// <summary>Agent bridge: the screen's CControls, so get_state can report focus (never field text) and `widgets` can list them; nullptr where a screen has no CControls.</summary>
    /// <tags>agent bridge, testing, widgets</tags>
    /// <remarks>The bridge only reads them; the method is non-const because control_collection::find is.</remarks>
    virtual cc::control_collection* agent_controls() { return nullptr; }

    /// <summary>The stable agent name of each interactive control, "&lt;screen&gt;.&lt;control&gt;" in snake_case.</summary>
    /// <tags>agent bridge, testing, widgets</tags>
    /// <remarks>A control with no entry is still listed, as "&lt;screen&gt;.#&lt;id&gt;", so a missed entry shows up in `widgets`. A toggle_button lists one entry per half (part_w &gt; 0: a strip of the control starting part_x from its left edge), because a click at the toggle's centre lands on neither half.</remarks>
    struct agent_control_name
    {
        int id;
        std::string_view name;
        int part_x = 0;
        int part_w = 0;
    };
    virtual std::span<const agent_control_name> agent_control_names() const { return {}; }
#endif

protected:
    // ============== Helper Methods (delegate to CGame) ==============
    void draw_new_dialog_box(char type, int sX, int sY, int frame,
                          bool is_no_color_key = false, bool is_trans = false);
    void draw_text_button(int sX, int sY, int frame, bool is_trans = false);   // hb::client::draw_text_button
    /// <summary>The top-left that centres a width x height box within the logical resolution.</summary>
    void get_centered_pos(int width, int height, int& out_x, int& out_y);
    /// <summary>The centred notice box's top-left (kit_layout::notice_size, the old Game4 frame 2's size).</summary>
    void get_centered_notice_pos(int& out_x, int& out_y);
    /// <summary>Draws the notice box at the old Game4 frame 2's place as the plain kit frame; the title, if any, is the kit title, centred with its ink middle title_y px below the frame top.</summary>
    /// <tags>notice frame, kit</tags>
    /// <remarks>HH-0066.</remarks>
    void draw_centered_notice_frame(int& out_x, int& out_y, std::string_view title = {}, int title_y = 0);
    void put_string(int iX, int iY, std::string_view string, const hb::shared::render::Color& color);
    void put_aligned_string(int x1, int x2, int iY, std::string_view string,
                          const hb::shared::render::Color& color = GameColors::UIBlack);
    /// <summary>Draws a text line by line (split at its line breaks), each line centred between x1 and x2 and step px below the last.</summary>
    void put_aligned_lines(int x1, int x2, int iY, std::string_view text, int step = 15,
                          const hb::shared::render::Color& color = GameColors::UIBlack);
    /// <summary>Draws text in the Bitmap1 font; r, g, b are a 3.82 PutString_SprFont tint.</summary>
    /// <remarks>d-048.</remarks>
    void put_string_spr_font(int iX, int iY, std::string_view str, uint8_t r, uint8_t g, uint8_t b);
    void draw_version();
    /// <summary>Draws the copyright lines bottom-centre of the visible area; each front-end screen calls it once in on_render.</summary>
    /// <tags>copyright, front end</tags>
    /// <param name="show_company">False draws only the recreation line, for a screen whose art already carries the company's notice.</param>
    /// <remarks>HH-0088. The lines are baked sprites (the copyright sign needs UTF-8, which the text path does not read); CGame owns them.</remarks>
    void draw_copyright(bool show_company = true);

    void add_event_list(std::string_view txt, char color = 0, bool dup_allow = true);

    /// <summary>Requests a transition to a new screen by delegating to GameModeManager::set_screen&lt;T&gt;().</summary>
    /// <tags>screen transition</tags>
    template<typename T, typename... Args>
    void set_screen(Args&&... args);

    /// <summary>Shows or hides an overlay screen on top of the base screen; an overlay blocks input to the base screen.</summary>
    /// <tags>overlay, input suppression</tags>
    template<typename T, typename... Args>
    void set_overlay(Args&&... args);

    void clear_overlay();

    void update_controls(cc::control_collection& controls);
    void discard_pending_controls_input(cc::control_collection& controls);

    /// <summary>Milliseconds since this screen or overlay was initialized.</summary>
    uint32_t get_elapsed_ms() const;

    CGame* m_game;
};

// Template implementation - defined inline since it just forwards to GameModeManager
// The actual implementation requires game_mode_manager.h, so screens must include both headers
