// world_overlay_queue.h: world-anchored overlays, queued in the world pass and drawn in screen space
//
// Names and floating text (chat bubbles, damage numbers) are produced while the world draws, but
// belong to screen space so their text rasterises at window resolution. They are queued with an
// anchor in world-target pixels and replayed after end_world(), in queue order, as the world_overlay
// layer (above the world, below chat input and dialogs).

#pragma once

#include "text_lib.h"
#include "floating_text_manager.h"
#include "global_def.h"  // before renderer.h: it owns the LOGICAL_* functions render_constants.h would redefine
#include "renderer.h"
#include "camera.h"
#include <cmath>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace hb::client {

class world_overlay_queue
{
public:
	struct point
	{
		int x = 0;
		int y = 0;
	};

	/// <summary>Converts world-target pixels to UI units through the world rect and the UI rect; every replayed anchor goes through here.</summary>
	/// <remarks>Identity when the rects coincide (letterbox, or a window with the logical aspect).</remarks>
	static point world_to_ui(point world, const hb::shared::render::IRenderer* renderer)
	{
		if (!renderer)
			return world;
		hb::shared::geometry::GamePoint ui = renderer->world_to_ui({world.x, world.y});
		return {ui.x, ui.y};
	}

	/// <summary>Returns how far left/up of its whole world-target pixel an anchor taken now shows on screen.</summary>
	/// <tags>sub-pixel camera, world overlay</tags>
	/// <remarks>The composite shifts the world back by the camera's sub-pixel remainder, and draws made now land the renderer's draw offset (an entity's own motion fraction, as applied) past theirs (HH-0141, HH-0239 C3).</remarks>
	static hb::shared::render::world_offset shift_now(const CCamera& camera, const hb::shared::render::IRenderer* renderer)
	{
		const hb::shared::render::world_offset placed = renderer ? renderer->get_world_draw_offset() : hb::shared::render::world_offset{};
		return {static_cast<float>(camera.subpixel_x()) - placed.x, static_cast<float>(camera.subpixel_y()) - placed.y};
	}

	/// <summary>Sets the shift that names queued from now on take (see shift_now), so a name lands where its entity is drawn, to the nearest unit.</summary>
	/// <remarks>Call after each set_world_draw_offset.</remarks>
	void follow(hb::shared::render::world_offset shift)
	{
		m_shift_x = shift.x;
		m_shift_y = shift.y;
	}

	/// <summary>Queues a text line anchored at world-target pixels, shifted by offset in UI units.</summary>
	/// <tags>world overlay</tags>
	void add_text(int font_id, point anchor, point offset, std::string text, const hb::shared::text::TextStyle& style)
	{
		m_items.emplace_back(text_item{shifted(anchor, m_shift_x, m_shift_y), offset, font_id, std::move(text), style});
	}

	/// <summary>Queues a floating_text_manager message (chat bubble, damage number) by slot, anchored at world-target pixels.</summary>
	/// <tags>world overlay, chat bubble, damage numbers</tags>
	/// <remarks>Queued after the entities draw, so it brings the shift its anchor was taken under.</remarks>
	void add_floating_text(int message_index, point anchor, float shift_x, float shift_y)
	{
		m_items.emplace_back(floating_text_item{shifted(anchor, shift_x, shift_y), message_index});
	}

	/// <summary>Draws every queued item in queue order in screen space, then empties the queue.</summary>
	/// <tags>world overlay</tags>
	void flush(floating_text_manager& floating_text, uint32_t cur_time, hb::shared::render::IRenderer* renderer)
	{
		for (const auto& item : m_items)
		{
			std::visit([&](const auto& entry)
			{
				point at = world_to_ui(entry.anchor, renderer);
				if constexpr (std::is_same_v<std::decay_t<decltype(entry)>, text_item>)
					hb::shared::text::draw_text(entry.font_id, at.x + entry.offset.x, at.y + entry.offset.y, entry.text.c_str(), entry.style);
				else
					floating_text.draw_single(entry.message_index, static_cast<short>(at.x), static_cast<short>(at.y), cur_time, renderer);
			}, item);
		}
		m_items.clear();
	}

private:
	/// <summary>Rounds an anchor once for every item, so the names and bubbles of one entity land on the same unit.</summary>
	static point shifted(point anchor, float shift_x, float shift_y)
	{
		return {static_cast<int>(std::lround(static_cast<float>(anchor.x) - shift_x)),
		        static_cast<int>(std::lround(static_cast<float>(anchor.y) - shift_y))};
	}

	float m_shift_x = 0.0f;
	float m_shift_y = 0.0f;

	struct text_item
	{
		point anchor;
		point offset;
		int font_id = 0;
		std::string text;
		hb::shared::text::TextStyle style;
	};

	struct floating_text_item
	{
		point anchor;
		int message_index = 0;
	};

	std::vector<std::variant<text_item, floating_text_item>> m_items;
};

} // namespace hb::client
