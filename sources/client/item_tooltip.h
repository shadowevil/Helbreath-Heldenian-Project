#pragma once

#include "render/primitive_types.h"

#include <string>
#include <vector>

namespace hb::shared::render { class IRenderer; }

struct tooltip_line
{
	std::string text;
	hb::shared::render::Color color;
	std::string value_text;
	hb::shared::render::Color value_color{0, 0, 0, 0};
	bool has_value = false;
};

class item_tooltip
{
public:
	void clear();
	void add_line(const std::string& text, const hb::shared::render::Color& color);
	void add_dual_line(const std::string& label, const hb::shared::render::Color& label_color,
		const std::string& value, const hb::shared::render::Color& value_color);
	void draw(int x, int y, hb::shared::render::IRenderer* renderer) const;
	bool empty() const { return m_lines.empty(); }
	/// <summary>Returns the size of the box draw() draws.</summary>
	/// <tags>item tooltip, box size</tags>
	int width() const;
	/// <summary>Widens the box draw() draws by extra px, for text drawn wider than it measures (a scaled UI).</summary>
	/// <tags>item tooltip, box size, ui scale</tags>
	void reserve_width(int extra) { m_reserved_width = extra; }
	int height() const;

	static constexpr int text_margin_x = 6;   // the text's inset from the box's sides

private:
	static constexpr int padding_x = text_margin_x;
	static constexpr int padding_y = 4;
	static constexpr int line_height = 15;

	std::vector<tooltip_line> m_lines;
	int m_reserved_width = 0;
};
