// renderer_factory.h: Factory functions for creating renderer and window instances
//
// This header provides a way to create renderer/window instances without
// coupling the client to a specific implementation.

#pragma once

#include "renderer.h"
#include "window.h"
#include "sprite_factory.h"

namespace hb::shared::render {

enum class RendererType
{
    SFML,
};

/// <summary>The actual implementation is provided by the linked renderer library.</summary>
/// <tags>backend selection, link-time</tags>
IRenderer* CreateRenderer();

void DestroyRenderer(IRenderer* renderer);

/// <summary>Note: Named CreateGameWindow to avoid conflict with Win32 CreateWindow macro.</summary>
/// <tags>window creation, win32 macro conflict</tags>
IWindow* CreateGameWindow();

void DestroyGameWindow(IWindow* window);

/// <summary>Creates a sprite factory instance for the current renderer The renderer must be initialized first.</summary>
/// <tags>backend selection, sprite loading</tags>
hb::shared::sprite::ISpriteFactory* CreateSpriteFactory(IRenderer* renderer);

void DestroySpriteFactory(hb::shared::sprite::ISpriteFactory* factory);

/// <summary>Renderer management class - provides static access to the active renderer.</summary>
/// <tags>static access, active backend</tags>
class Renderer
{
public:
    static bool Set(RendererType type);

    static IRenderer* get();

    static void Destroy();

    static void* GetNative();

    static RendererType GetType();

private:
    static IRenderer* s_renderer;
    static RendererType s_type;
};

/// <summary>Window management class - provides static access to the main window.</summary>
/// <tags>static access, main window, startup order</tags>
class Window
{
public:
    // Allocate the window implementation (stages default params, no OS window yet)
    // Configure via get()->set_title/set_size/etc., then call realize().
    static IWindow* create();

    /// <summary>Create the OS window from staged params + initialize input system.</summary>
    /// <tags>startup order, os window, input init</tags>
    static bool realize();

    static IWindow* get();

    static void destroy();

    static hb::shared::types::NativeWindowHandle get_handle();

    static bool is_active();

    static void close();

    static void show_error(const char* title, const char* message);

private:
    static IWindow* s_window;
};

} // namespace hb::shared::render
