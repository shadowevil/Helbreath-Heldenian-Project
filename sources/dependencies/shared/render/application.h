// application.h: Base class for the game application
//
// Owns the main loop, routes IWindowEventHandler callbacks:
//   - Input (keyboard/mouse) → IInput transparently
//   - Window lifecycle (close/resize/focus) → on_event() as discrete events
//   - Text input / platform messages → protected virtual hooks
//
// CGame derives from this. Entry point creates, attaches window, runs.

#pragma once

#include "window.h"
#include "event.h"
#include "native_types.h"
#include <memory>
#include <string_view>

namespace hb::shared::render {

class application : public IWindowEventHandler
{
public:
	virtual ~application();

	template<typename T, typename... Args>
	static std::unique_ptr<T> create(Args&&... args)
	{
		static_assert(std::is_base_of_v<application, T>,
			"T must derive from application");
		return std::make_unique<T>(std::forward<Args>(args)...);
	}

	/// <summary>Attach a window (must be called before initialize).</summary>
	void attach_window(IWindow* window);

	bool initialize();

	/// <summary>Run the main loop.</summary>
	/// <tags>main loop, game loop</tags>
	/// <remarks>Returns exit code. Realizes the OS window, calls on_start(), shows the window, polls messages each iteration,
	/// calls on_run(). Calls on_uninitialize() when loop exits.</remarks>
	int run();

	IWindow* get_window() const { return m_window; }

protected:
	// --- Derived class overrides (5 required + 3 optional) ---

	/// <summary>Called once during initialize(), BEFORE the OS window is realized.</summary>
	/// <tags>startup order, init, os window</tags>
	/// <remarks>Configure window params (set_title, set_size, etc.), load config files.</remarks>
	virtual bool on_initialize() = 0;

	/// <summary>Reports failure to realize the native window. A thrown exception supplies its detail.</summary>
	virtual void on_window_realization_failed(std::string_view detail) = 0;

	/// <summary>Called once during run(), AFTER the OS window is realized.</summary>
	/// <tags>startup order, os window, post-realize</tags>
	/// <remarks>Create renderer, load resources, set display settings.</remarks>
	virtual bool on_start() = 0;

	/// <summary>Called once when run() exits.</summary>
	/// <tags>shutdown, cleanup</tags>
	/// <remarks>Explicit cleanup.</remarks>
	virtual void on_uninitialize() = 0;

	/// <summary>Called every loop iteration after messages are processed.</summary>
	/// <tags>game loop, per-frame tick</tags>
	/// <remarks>The application has full control: frame timing, update/render split.</remarks>
	virtual void on_run() = 0;

	/// <summary>Discrete event handler.</summary>
	/// <tags>engine events, dispatch</tags>
	/// <remarks>Receives window lifecycle events and game events. Input (keyboard/mouse) is NOT routed here — it goes to IInput.</remarks>
	virtual void on_event(const event& e) = 0;

	/// <summary>Called for platform-specific messages (Win32, etc.).</summary>
	/// <tags>win32, wndproc, platform messages</tags>
	/// <remarks>Return true if handled. Default returns false.</remarks>
	virtual bool on_native_message(uint32_t message, uintptr_t wparam, intptr_t lparam);

	/// <summary>Called for key down/up events alongside IInput routing.</summary>
	/// <tags>keyboard, hotkeys, input routing</tags>
	/// <remarks>Override in derived class for game-specific key handling (hotkeys, etc.). Default does nothing.</remarks>
	virtual void on_key_event(KeyCode key, bool pressed);

	/// <summary>Called for text input / IME events.</summary>
	/// <tags>ime, text entry, unicode</tags>
	/// <remarks>Return true if handled. Default returns false.</remarks>
	bool on_text_input(hb::shared::types::NativeWindowHandle hwnd,
	                   uint32_t message, uintptr_t wparam, intptr_t lparam) override;

	/// <summary>Post a game-defined event.</summary>
	/// <remarks>Dispatches to on_event() immediately (synchronous).</remarks>
	void post_event(const event& e) { on_event(e); }

	/// <summary>Request the run loop to stop (run() will return after the current iteration).</summary>
	/// <tags>quit, shutdown, exit</tags>
	void request_quit() { m_running = false; }

private:
	/// <summary>IWindowEventHandler implementation: input callbacks route into IInput and the game key hook.</summary>
	/// <tags>window events, input routing</tags>
	/// <remarks>Window lifecycle callbacks create event structs and call on_event().</remarks>
	void on_close() override;
	void on_destroy() override;
	void on_activate(bool active) override;
	void on_resize(int width, int height) override;
	void on_key_down(KeyCode key) override;
	void on_key_up(KeyCode key) override;
	void on_char(char character) override;
	void on_mouse_move(int x, int y) override;
	void on_mouse_button_down(int button, int x, int y) override;
	void on_mouse_button_up(int button, int x, int y) override;
	void on_mouse_wheel(int delta, int x, int y) override;
	bool on_custom_message(uint32_t message, uintptr_t wparam, intptr_t lparam) override;

	/// <summary>Realizes the window and reports failures through the app hook.</summary>
	bool realize_window();

	IWindow* m_window = nullptr;
	bool m_initialized = false;
	bool m_running = false;
};

} // namespace hb::shared::render
