// Singleton that owns the current screen and overlay and runs the fade-out, switch, fade-in transition between screens.

#pragma once

#include <cstdint>
#include <memory>
#include <functional>
#include <type_traits>
#include <tuple>

#include "game_screen.h"

class CGame;

enum class TransitionState : uint8_t {
    None,       // No transition in progress - normal rendering
    FadeOut,    // Fading current screen to black
    Switching,  // At full black - switching screens
    FadeIn      // Fading from black to new screen
};

class GameModeManager {
public:
    // Fade duration constants (in seconds). transition_speed scales every screen transition:
    // 1.5 = 50% faster than the original 0.15 / 0.25 / 0.5 s timings.
    static constexpr float transition_speed = 1.5f;
    static constexpr float FAST_FADE_DURATION = 0.15f / transition_speed;
    static constexpr float DEFAULT_FADE_DURATION = 0.25f / transition_speed;
    static constexpr float SLOW_FADE_DURATION = 0.5f / transition_speed;

    struct TransitionConfig {
        float fade_out_duration = DEFAULT_FADE_DURATION;
        float fade_in_duration = DEFAULT_FADE_DURATION;
    };

    using ScreenTypeId = const char*;

    // ============== Singleton Access ==============

    static GameModeManager& get();

    // ============== Initialization ==============

    static void initialize(CGame* game) { get().initialize_impl(game); }
    static void shutdown() { get().shutdown_impl(); }

    // ============== Template-Based Screen Creation (Static API) ==============

    template<typename T, typename... Args>
    static void set_screen(Args&&... args) {
        get().set_screen_impl<T>(std::forward<Args>(args)...);
    }

    // ============== Overlay System (Static API) ==============

    template<typename T, typename... Args>
    static void set_overlay(Args&&... args) {
        get().set_overlay_impl<T>(std::forward<Args>(args)...);
    }

    static void clear_overlay() { get().clear_overlay_impl(); }
    static bool has_overlay() { return get().m_pActiveOverlay != nullptr; }
    static IGameScreen* get_active_overlay() { return get().m_pActiveOverlay.get(); }

    template<typename T>
    static T* get_active_overlay_as() { return dynamic_cast<T*>(get().m_pActiveOverlay.get()); }

    template<typename T>
    static bool overlay_is() {
        static_assert(std::is_base_of_v<IGameScreen, T>, "T must derive from IGameScreen");
        auto& inst = get();
        if (!inst.m_pActiveOverlay) return false;
        return inst.m_pActiveOverlay->get_type_id() == T::screen_type_id;
    }

    // ============== Mode Tracking (Static API) ==============

    static GameMode get_mode() { return get().m_currentMode; }
    static int8_t get_mode_value() { return static_cast<int8_t>(get().m_currentMode); }
    /// <summary>Overrides the current mode, which screen transitions otherwise set from IGameScreen::get_game_mode().</summary>
    /// <remarks>For special cases such as change_game_mode's quit path.</remarks>
    static void set_current_mode(GameMode mode) { get().m_currentMode = mode; }

    // ============== Frame update (Static API) ==============

    static void update() { get().update_impl(); }
    static void update_screens() { get().update_screens_impl(); }
    /// <summary>While set, the screens and overlay see no input.</summary>
    /// <tags>alt enter, fullscreen toggle, input suppression</tags>
    /// <remarks>Alt+Enter uses it to swallow the Enter that goes with it.</remarks>
    static void set_input_swallowed(bool swallowed) { get().m_input_swallowed = swallowed; }
    static void render() { get().render_impl(); }

    // ============== Transition State Queries (Static API) ==============

    static bool is_transitioning() { return get().m_transitionState != TransitionState::None; }
    static TransitionState get_transition_state() { return get().m_transitionState; }
    static float get_fade_alpha() { return get().get_fade_alpha_impl(); }
    /// <summary>Fades the current screen in from black once more, over its own fade-in time; a change to another screen already running goes on instead.</summary>
    /// <tags>fade, screen transition</tags>
    static void restart_fade_in() { get().restart_fade_in_impl(); }

    // ============== Active Screen Access (Static API) ==============

    static IGameScreen* get_active_screen() { return get().m_pCurrentScreen.get(); }

    template<typename T>
    static T* get_active_screen_as() { return dynamic_cast<T*>(get().m_pCurrentScreen.get()); }

    // ============== Type Checking (Static API) ==============

    static ScreenTypeId get_previous_screen_type() { return get().m_previousScreenType; }
    static ScreenTypeId get_current_screen_type() { return get().get_current_screen_type_impl(); }

    template<typename T>
    static bool previous_screen_is() {
        static_assert(std::is_base_of_v<IGameScreen, T>, "T must derive from IGameScreen");
        auto& inst = get();
        return inst.m_previousScreenType != nullptr && inst.m_previousScreenType == T::screen_type_id;
    }

    template<typename T>
    static bool current_screen_is() {
        static_assert(std::is_base_of_v<IGameScreen, T>, "T must derive from IGameScreen");
        auto& inst = get();
        if (!inst.m_pCurrentScreen) return false;
        return inst.m_pCurrentScreen->get_type_id() == T::screen_type_id;
    }

    // ============== Configuration (Static API) ==============

    static void set_transition_config(const TransitionConfig& config) { get().m_config = config; }
    static const TransitionConfig& get_transition_config() { return get().m_config; }

    // ============== Timing (Static API) ==============

    static uint32_t get_mode_start_time() { return get().m_modeStartTime; }

    // ============== CGame Access (for screens) ==============

    static CGame* get_game() { return get().m_game; }

private:
    GameModeManager();
    ~GameModeManager();
    GameModeManager(const GameModeManager&) = delete;
    GameModeManager& operator=(const GameModeManager&) = delete;

    // ============== Implementation Methods ==============

    void initialize_impl(CGame* game);
    void shutdown_impl();
    void update_impl();
    /// <summary>Updates the base screen and the overlay: input is suppressed for the base screen while a transition runs or an overlay is open, and the overlay gets input only outside a transition.</summary>
    /// <tags>overlay, screen transition, input suppression</tags>
    void update_screens_impl();
    bool m_input_swallowed = false;
    void render_impl();
    void restart_fade_in_impl();
    bool m_screen_active_noted = false; // "screen_active" was journaled for the current screen
    float get_fade_alpha_impl() const;
    ScreenTypeId get_current_screen_type_impl() const;

    template<typename T, typename... Args>
    void set_screen_impl(Args&&... args) {
        static_assert(std::is_base_of_v<IGameScreen, T>, "T must derive from IGameScreen");

        if (m_pendingScreenType == T::screen_type_id)
            return;

        if (m_pCurrentScreen)
            m_pCurrentScreen->on_transition_out();

        clear_overlay_impl();

        m_pendingScreenType = T::screen_type_id;

        // The factory runs in the Switching phase; the args are captured in a tuple.
        auto argsTuple = std::make_tuple(std::forward<Args>(args)...);
        m_pendingScreenFactory = [this, argsTuple = std::move(argsTuple)]() mutable {
            return std::apply([this](auto&&... capturedArgs) {
                return std::make_unique<T>(m_game, std::forward<decltype(capturedArgs)>(capturedArgs)...);
            }, std::move(argsTuple));
        };

        m_transitionState = TransitionState::FadeOut;
        m_transitionTime = 0.0f;
    }

    template<typename T, typename... Args>
    void set_overlay_impl(Args&&... args) {
        static_assert(std::is_base_of_v<IGameScreen, T>, "T must derive from IGameScreen");

        clear_overlay_impl();

        // Overlays appear at once, with no fade transition.
        m_pActiveOverlay = std::make_unique<T>(m_game, std::forward<Args>(args)...);
        m_pActiveOverlay->on_initialize();
#ifdef DEF_CLAUDE_TESTING
        agent_note_overlay(true);
#endif
    }

    void clear_overlay_impl();
#ifdef DEF_CLAUDE_TESTING
    /// <summary>Journals ui.window overlay_opened or overlay_closed for the active overlay; observes only.</summary>
    /// <tags>agent bridge, journal, overlay</tags>
    void agent_note_overlay(bool opened);
#endif

    /// <summary>Swaps in the pending screen at full black: uninitializes the old one, builds the new one from the factory, registers its game mode and takes its fade-in timing.</summary>
    /// <tags>screen transition, fade</tags>
    void apply_screen_change();

    // ============== State ==============

    CGame* m_game = nullptr;

    std::unique_ptr<IGameScreen> m_pCurrentScreen;

    // Drawn on top of the current screen with a shadow box; the base screen keeps updating but gets no input.
    std::unique_ptr<IGameScreen> m_pActiveOverlay;

    // Holds overlay being destroyed — defers destruction until update_screens_impl() finishes,
    // preventing use-after-free when clear_overlay() is called from within m_controls.update().
    std::unique_ptr<IGameScreen> m_dying_overlay;

    std::function<std::unique_ptr<IGameScreen>()> m_pendingScreenFactory;

    ScreenTypeId m_previousScreenType = nullptr;
    ScreenTypeId m_pendingScreenType = nullptr;  // Type of screen being transitioned to

    GameMode m_currentMode = GameMode::Loading;

    TransitionState m_transitionState = TransitionState::None;
    TransitionConfig m_config;
    float m_transitionTime = 0.0f;

    uint32_t m_modeStartTime = 0;
};

// ============== IGameScreen Template Implementations ==============

#include "game_screen.h"

template<typename T, typename... Args>
void IGameScreen::set_screen(Args&&... args)
{
    GameModeManager::set_screen<T>(std::forward<Args>(args)...);
}

template<typename T, typename... Args>
void IGameScreen::set_overlay(Args&&... args)
{
    GameModeManager::set_overlay<T>(std::forward<Args>(args)...);
}

inline void IGameScreen::clear_overlay()
{
    GameModeManager::clear_overlay();
}

namespace hb::client
{
	/// <summary>Switches the game to a mode: picks the screen or overlay for it, with or without a fade-out of the current one.</summary>
	/// <tags>game mode, screen transition, fade, overlay</tags>
	/// <remarks>The change is instant, with no fade-out, when the target is an error or notice state that needs immediate feedback, or when the current mode is a loading or waiting state that needs no fade. The manager's current mode is the source of truth.</remarks>
	void change_game_mode(CGame* game, GameMode mode);
}
