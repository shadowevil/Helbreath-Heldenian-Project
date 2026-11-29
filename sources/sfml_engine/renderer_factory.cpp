// Provides SFML-specific implementations of the factory functions

#include "renderer_factory.h"
#include "sprite_factory.h"
#include "sfml_renderer.h"
#include "sfml_window.h"
#include "sfml_sprite_factory.h"
#include "sfml_text_renderer.h"
#include "sfml_bitmap_font.h"
#include "sfml_input.h"
#include "input.h"

#ifdef _WIN32
#include <imm.h>
#pragma comment(lib, "imm32.lib")
#endif


namespace hb::shared::render {

IRenderer* Renderer::s_renderer = nullptr;
RendererType Renderer::s_type = RendererType::SFML;
IWindow* Window::s_window = nullptr;

static SFMLSpriteFactory* s_pSpriteFactory = nullptr;

static hb::shared::text::SFMLTextRenderer* s_pTextRenderer = nullptr;
static hb::shared::text::SFMLBitmapFontFactory* s_pBitmapFontFactory = nullptr;


IRenderer* CreateRenderer()
{
    return new SFMLRenderer();
}

void DestroyRenderer(IRenderer* renderer)
{
    delete renderer;
}

IWindow* CreateGameWindow()
{
    // Disable IME for the process. SFML's shared GL context creates a hidden
    // window internally. When that window is destroyed during cleanup,
    // msctf.dll (Windows IME) hooks fire and access freed thread-local state,
    // causing an access violation. Disabling IME prevents those hooks.
#ifdef _WIN32
    static bool ime_disabled = [] { ImmDisableIME(static_cast<DWORD>(-1)); return true; }();
    (void)ime_disabled;
#endif
    return new SFMLWindow();
}

void DestroyGameWindow(IWindow* window)
{
    delete window;
}

hb::shared::sprite::ISpriteFactory* CreateSpriteFactory(IRenderer* renderer)
{
    if (!renderer)
        return nullptr;

    SFMLRenderer* sfml_renderer = static_cast<SFMLRenderer*>(renderer);
    SFMLSpriteFactory* factory = new SFMLSpriteFactory(sfml_renderer);
    factory->SetSpritePath("sprites");
    return factory;
}

void DestroySpriteFactory(hb::shared::sprite::ISpriteFactory* factory)
{
    delete factory;
}

bool Renderer::Set(RendererType type)
{
    if (s_renderer)
    {
        Destroy();
    }

    s_type = type;

    if (type == RendererType::SFML)
    {
        s_renderer = CreateRenderer();
        if (s_renderer)
        {
            SFMLRenderer* sfmlRenderer = static_cast<SFMLRenderer*>(s_renderer);

            s_pSpriteFactory = new SFMLSpriteFactory(sfmlRenderer);
            s_pSpriteFactory->SetSpritePath("sprites");
            hb::shared::sprite::Sprites::set_factory(s_pSpriteFactory);

            s_pBitmapFontFactory = new hb::shared::text::SFMLBitmapFontFactory();
            hb::shared::text::SetBitmapFontFactory(s_pBitmapFontFactory);

            IWindow* window = Window::get();
            if (window)
            {
                SFMLWindow* sfmlWindow = static_cast<SFMLWindow*>(window);
                sfmlRenderer->SetRenderWindow(sfmlWindow->GetRenderWindow());
                // The renderer mirrors the window's display state (letterbox, stretch, vsync, frame cap)
                sfmlWindow->push_display_state();

                // Create text renderer; it draws to the renderer's current target (loads the bundled font; check IsFontLoaded)
                s_pTextRenderer = new hb::shared::text::SFMLTextRenderer(sfmlRenderer);
                hb::shared::text::SetTextRenderer(s_pTextRenderer);
            }
        }
        return s_renderer != nullptr;
    }

    return false;
}

IRenderer* Renderer::get()
{
    return s_renderer;
}

void Renderer::Destroy()
{
    if (s_pTextRenderer)
    {
        hb::shared::text::SetTextRenderer(nullptr);
        delete s_pTextRenderer;
        s_pTextRenderer = nullptr;
    }

    if (s_pBitmapFontFactory)
    {
        hb::shared::text::SetBitmapFontFactory(nullptr);
        delete s_pBitmapFontFactory;
        s_pBitmapFontFactory = nullptr;
    }

    if (s_pSpriteFactory)
    {
        hb::shared::sprite::Sprites::set_factory(nullptr);
        delete s_pSpriteFactory;
        s_pSpriteFactory = nullptr;
    }

    if (s_renderer)
    {
        DestroyRenderer(s_renderer);
        s_renderer = nullptr;
    }
}

void* Renderer::GetNative()
{
    return s_renderer;
}

RendererType Renderer::GetType()
{
    return s_type;
}

/// <summary>Allocates the window without realizing it.</summary>
/// <tags>startup order, window lifecycle</tags>
/// <remarks>The caller configures it via set_title/set_size/etc., then calls realize().</remarks>
IWindow* Window::create()
{
    if (s_window)
    {
        destroy();
    }

    s_window = CreateGameWindow();
    return s_window;
}

bool Window::realize()
{
    if (!s_window)
        return false;

    if (!s_window->realize())
    {
        delete s_window;
        s_window = nullptr;
        return false;
    }

    hb::shared::input::create();
    if (hb::shared::input::get())
    {
        SFMLInput* input = static_cast<SFMLInput*>(hb::shared::input::get());
        input->Initialize(s_window->get_handle());
        input->SetRenderWindow(static_cast<SFMLWindow*>(s_window)->GetRenderWindow());
    }

    IRenderer* renderer = Renderer::get();
    if (renderer)
    {
        SFMLWindow* sfmlWindow = static_cast<SFMLWindow*>(s_window);
        SFMLRenderer* sfmlRenderer = static_cast<SFMLRenderer*>(renderer);
        sfmlRenderer->SetRenderWindow(sfmlWindow->GetRenderWindow());
        sfmlWindow->push_display_state();

        if (!s_pTextRenderer)
        {
            s_pTextRenderer = new hb::shared::text::SFMLTextRenderer(sfmlRenderer);
            hb::shared::text::SetTextRenderer(s_pTextRenderer);
        }
    }

    return true;
}

IWindow* Window::get()
{
    return s_window;
}

void Window::destroy()
{
    hb::shared::input::destroy();

    if (s_window)
    {
        IRenderer* renderer = Renderer::get();
        if (renderer)
        {
            SFMLRenderer* sfmlRenderer = static_cast<SFMLRenderer*>(renderer);
            sfmlRenderer->SetRenderWindow(nullptr);
        }

        DestroyGameWindow(s_window);
        s_window = nullptr;
    }
}

hb::shared::types::NativeWindowHandle Window::get_handle()
{
    return s_window ? s_window->get_handle() : hb::shared::types::NativeWindowHandle{};
}

bool Window::is_active()
{
    return s_window ? s_window->is_active() : false;
}

void Window::close()
{
    if (s_window)
    {
        s_window->close();
    }
}

void Window::show_error(const char* title, const char* message)
{
    if (s_window)
    {
        s_window->show_message_box(title, message);
    }
    else
    {
#ifdef _WIN32
        MessageBox(nullptr, message, title, MB_ICONEXCLAMATION | MB_OK);
#else
        fprintf(stderr, "%s: %s\n", title, message);
#endif
    }
}

// Sprite factory static storage (defined in sprite_factory.cpp in Shared)
// The implementation uses hb::shared::sprite::Sprites::set_factory/get_factory

} // namespace hb::shared::render
