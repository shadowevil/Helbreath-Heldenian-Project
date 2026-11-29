// This interface wraps platform-specific texture implementations (SFML, etc.)

#pragma once

#include <cstdint>

namespace hb::shared::render {

class ITexture
{
public:
	virtual ~ITexture() = default;

	virtual uint16_t get_width() const = 0;
	virtual uint16_t get_height() const = 0;

	/// <summary>Render-target operations (for off-screen rendering e.g. minimap).</summary>
	/// <tags>minimap, off-screen rendering, render target</tags>
	virtual void begin_render() = 0;
	virtual void end_render() = 0;

	/// <summary>Set a world-space view that maps to the texture (for scaled rendering) origin_x/y is the top-left corner of the
	/// visible area.</summary>
	/// <tags>minimap, scaled rendering, world view</tags>
	virtual void set_view(float origin_x, float origin_y, float width, float height) = 0;
	virtual void reset_view() = 0;

	/// <summary>Get opaque handle for DrawToSurface() calls.</summary>
	/// <tags>legacy ddraw, surface handle</tags>
	virtual void* get_render_surface() = 0;

	virtual void clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) = 0;

	/// <summary>Enable/disable bilinear filtering (smooth scaling).</summary>
	/// <tags>bilinear filter, scaling</tags>
	virtual void set_smooth(bool smooth) = 0;
};

} // namespace hb::shared::render
