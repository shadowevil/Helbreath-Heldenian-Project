#pragma once

#include "primitive_types.h"
#include "sprite_types.h"
#include <array>
#include <cstdint>
#include <optional>

namespace hb::client
{
	/// <summary>The colours the server sends for items and hair, by id. Each id knows whether it has a colour, so a black one is a colour like any other.</summary>
	/// <tags>color palette, tint, dye, hair color, missing color</tags>
	class color_palette
	{
	public:
		void set(uint8_t id, const hb::shared::render::Color& color)
		{
			m_colors[id] = color;
		}

		/// <summary>Returns the colour of an id, or nothing for id 0 (no colouring) and for an id the server sent no colour for.</summary>
		/// <tags>color palette, missing color, text color</tags>
		std::optional<hb::shared::render::Color> find(uint8_t id) const
		{
			if (id == 0) return std::nullopt;
			return m_colors[id];
		}

		/// <summary>Returns how to draw a sprite in a colour: uncoloured when there is none (d-099), at the given opacity either way.</summary>
		/// <tags>tint, dye, hair color, missing color, transparency</tags>
		hb::shared::sprite::DrawParams tint(uint8_t id, float alpha = 1.0f) const
		{
			if (const auto color = find(id))
				return hb::shared::sprite::DrawParams::tinted_alpha(color->r, color->g, color->b, alpha);
			return hb::shared::sprite::DrawParams::alpha_blend(alpha);
		}

		/// <summary>Returns the colour of an id, or white, which tints nothing. For the sites that do not use tint or find yet (HH-0458).</summary>
		/// <tags>color palette, missing color</tags>
		hb::shared::render::Color operator[](uint8_t id) const
		{
			return find(id).value_or(hb::shared::render::Color::White());
		}

	private:
		std::array<std::optional<hb::shared::render::Color>, 256> m_colors{};
	};
}
