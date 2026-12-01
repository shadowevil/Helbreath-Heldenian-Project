#pragma once

// The one set of named text styles every dialog draws through (d-046, HH-0151). On the stone insets: labels
// cream, values and body white, the selected row yellow, disabled tan, warnings salmon, positives light green,
// headings and titles the dialog title red. Every role draws over the black +1 px right/down drop shadow (d-034).

#include "panel_kit.h"
#include "primitive_types.h"
#include "text_lib.h"

#include <cstdint>
#include <string_view>

namespace hb::client::dialog_text
{
	namespace role
	{
		enum type : uint8_t
		{
			label,         // a field's name
			value,         // a field's value
			body,          // running text
			selected,      // the chosen or highlighted row
			disabled,      // greyed-out text
			warning,       // a problem, a pending or irreversible change
			positive,      // a good state
			heading,       // a section heading inside a dialog
			title,         // a dialog's title
			button,        // a text button's label at rest
			button_hover   // a text button's label under the cursor
		};
	}

	constexpr hb::shared::render::Color label_color{244, 232, 200};
	constexpr hb::shared::render::Color value_color{255, 255, 255};
	constexpr hb::shared::render::Color selected_color{250, 250, 0};
	constexpr hb::shared::render::Color disabled_color{170, 156, 128};
	constexpr hb::shared::render::Color warning_color{255, 120, 100};
	constexpr hb::shared::render::Color positive_color{140, 230, 140};
	constexpr hb::shared::render::Color heading_color{148, 24, 16};   // the baked sprite titles' red (kit_layout::title_fill)
	constexpr hb::shared::render::Color shadow_color{0, 0, 0};

	/// <summary>Returns the text colour of a dialog text role.</summary>
	/// <tags>dialog text, text colour, role</tags>
	constexpr hb::shared::render::Color color(role::type r)
	{
		switch (r)
		{
		case role::label:        return label_color;
		case role::value:
		case role::body:         return value_color;
		case role::selected:     return selected_color;
		case role::disabled:     return disabled_color;
		case role::warning:      return warning_color;
		case role::positive:     return positive_color;
		case role::heading:
		case role::title:        return heading_color;
		case role::button:       return label_color;
		case role::button_hover: return selected_color;
		}
		return value_color;
	}

	/// <summary>Returns the role's text style: its colour with the +1,+1 black drop shadow.</summary>
	/// <tags>dialog text, text style, drop shadow</tags>
	constexpr hb::shared::text::TextStyle style(role::type r)
	{
		return hb::shared::text::TextStyle::with_drop_shadow(color(r));
	}

	/// <summary>Draws a panel-kit text recipe recoloured to the role's colour, over the black drop shadow;
	/// row_h as panel_kit::text's.</summary>
	/// <tags>dialog text, panel kit, drop shadow</tags>
	inline void draw(const hb::client::panel_kit& kit, std::string_view recipe, std::string_view text, int x, int y,
		hb::client::text_anchor::type anchor, role::type r, float alpha = 1.0f, int row_h = 0)
	{
		kit.text_recolored(recipe, text, x, y, anchor, shadow_color, alpha, hb::client::kit_point{1, 1}, row_h);
		kit.text_recolored(recipe, text, x, y, anchor, color(r), alpha, {}, row_h);
	}
}
