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
		/// <summary>Gives an id its colour. An id once set stays present until the next login's clear() (HH-0457, HH-0566).</summary>
		/// <tags>color palette, config, reload</tags>
		void set(uint8_t id, const hb::shared::render::Color& color)
		{
			m_colors[id] = color;
		}

		/// <summary>Drops every colour; a login does this before the server's palette arrives.</summary>
		/// <tags>color palette, config, login</tags>
		void clear()
		{
			m_colors.fill(std::nullopt);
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

	private:
		std::array<std::optional<hb::shared::render::Color>, 256> m_colors{};
	};
}
