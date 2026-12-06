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
	int indent = 0;   // extra inset of a wrapped continuation row
};

class item_tooltip
{
public:
	void clear();
	void add_line(const std::string& text, const hb::shared::render::Color& color);
	/// <summary>Adds an empty row.</summary>
	/// <tags>item tooltip, blank line</tags>
	void add_blank_line();
	void add_dual_line(const std::string& label, const hb::shared::render::Color& label_color,
		const std::string& value, const hb::shared::render::Color& value_color);
	void draw(int x, int y, hb::shared::render::IRenderer* renderer) const;
	bool empty() const { return m_lines.empty(); }
	/// <summary>Sets the width a row wraps at; 0 turns wrapping off. Call before adding rows.</summary>
	/// <tags>item tooltip, wrap width</tags>
	void set_wrap_width(int width) { m_wrap_width = width; }
	/// <summary>Returns the size of the box draw() draws.</summary>
	/// <tags>item tooltip, box size</tags>
	int width() const;
	int height() const;

	static constexpr int text_margin_x = 6;   // the text's inset from the box's sides
	static constexpr int padding_x = text_margin_x;
	static constexpr int padding_y = 4;
	static constexpr int line_height = 15;

	/// <summary>Draws the tooltip box alone, w x h at (x, y): its translucent black fill and its brown outline, for a hint
	/// that lays out its own rows in the tooltip look.</summary>
	/// <tags>item tooltip, tooltip box</tags>
	static void draw_box(int x, int y, int w, int h, hb::shared::render::IRenderer& renderer);

private:
	static constexpr int default_wrap_width = 260;   // a row wider than this wraps at word breaks
	static constexpr int wrap_indent = 12;           // continuation rows are inset by this much

	/// <summary>Adds a row, word-wrapped at m_wrap_width with indented continuation rows.</summary>
	/// <tags>item tooltip, wrap, indent</tags>
	void push_wrapped(const std::string& label, const hb::shared::render::Color& label_color,
		const std::string& value, const hb::shared::render::Color& value_color, bool has_value);

	std::vector<tooltip_line> m_lines;
	int m_wrap_width = default_wrap_width;
};
