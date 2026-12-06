#include "item_tooltip.h"

#include "game_fonts.h"
#include "common_types.h"
#include "render/renderer.h"
#include "text_lib.h"

#include <algorithm>
#include <string_view>

void item_tooltip::clear()
{
	m_lines.clear();
}

void item_tooltip::add_line(const std::string& text, const hb::shared::render::Color& color)
{
	if (text.empty()) return;
	push_wrapped(text, color, {}, {}, false);
}

void item_tooltip::add_blank_line()
{
	m_lines.emplace_back();
}

void item_tooltip::add_dual_line(const std::string& label, const hb::shared::render::Color& label_color,
	const std::string& value, const hb::shared::render::Color& value_color)
{
	if (label.empty() && value.empty()) return;
	push_wrapped(label, label_color, value, value_color, true);
}

void item_tooltip::push_wrapped(const std::string& label, const hb::shared::render::Color& label_color,
	const std::string& value, const hb::shared::render::Color& value_color, bool has_value)
{
	using hb::shared::text::measure_drawn_width;

	tooltip_line line;
	line.color = label_color;
	line.value_color = value_color;
	line.has_value = has_value;

	if (m_wrap_width <= 0
		|| measure_drawn_width(GameFont::Default, label) + measure_drawn_width(GameFont::Default, value) <= m_wrap_width)
	{
		line.text = label;
		line.value_text = value;
		m_lines.push_back(std::move(line));
		return;
	}

	struct word
	{
		std::string text;
		bool is_value;
	};
	std::vector<word> words;
	const auto split = [&words](std::string_view source, bool is_value)
	{
		size_t start = 0;
		while (start < source.size())
		{
			const size_t end = (std::min)(source.find(' ', start), source.size());
			if (end > start)
				words.push_back({std::string(source.substr(start, end - start)), is_value});
			start = end + 1;
		}
	};
	split(label, false);
	split(value, true);

	std::string row_label;
	std::string row_value;
	int indent = 0;
	const auto row_width = [&](const std::string& lbl, const std::string& val)
	{
		const std::string joined_label = (!lbl.empty() && !val.empty()) ? lbl + " " : lbl;
		return indent + measure_drawn_width(GameFont::Default, joined_label) + measure_drawn_width(GameFont::Default, val);
	};
	const auto flush = [&]()
	{
		tooltip_line row = line;
		row.text = (!row_label.empty() && !row_value.empty()) ? row_label + " " : row_label;
		row.value_text = row_value;
		row.indent = indent;
		m_lines.push_back(std::move(row));
		row_label.clear();
		row_value.clear();
		indent = wrap_indent;
	};

	for (const auto& w : words)
	{
		std::string next_label = row_label;
		std::string next_value = row_value;
		std::string& target = w.is_value ? next_value : next_label;
		if (!target.empty()) target += ' ';
		target += w.text;

		const bool row_has_words = !row_label.empty() || !row_value.empty();
		if (row_has_words && row_width(next_label, next_value) > m_wrap_width)
		{
			flush();
			(w.is_value ? row_value : row_label) = w.text;
		}
		else
		{
			row_label = std::move(next_label);
			row_value = std::move(next_value);
		}
	}
	if (!row_label.empty() || !row_value.empty())
		flush();
}

int item_tooltip::width() const
{
	int max_width = 0;
	for (const auto& line : m_lines)
	{
		int line_width = line.indent + hb::shared::text::measure_drawn_width(GameFont::Default, line.text);
		if (line.has_value && !line.value_text.empty())
			line_width += hb::shared::text::measure_drawn_width(GameFont::Default, line.value_text);
		if (line_width > max_width) max_width = line_width;
	}

	return max_width + padding_x * 2;
}

int item_tooltip::height() const
{
	return static_cast<int>(m_lines.size()) * line_height + padding_y * 2;
}

void item_tooltip::draw_box(int x, int y, int w, int h, hb::shared::render::IRenderer& renderer)
{
	renderer.draw_rect_filled(x, y, w, h, hb::shared::render::Color{0, 0, 0, 180});
	renderer.draw_rect_outline(x, y, w, h, hb::shared::render::Color{120, 100, 70}, 1);
}

void item_tooltip::draw(int x, int y, hb::shared::render::IRenderer* renderer) const
{
	if (m_lines.empty() || renderer == nullptr) return;

	draw_box(x, y, width(), height(), *renderer);

	int text_y = y + padding_y;
	for (const auto& line : m_lines)
	{
		const int text_x = x + padding_x + line.indent;
		hb::shared::text::draw_text(GameFont::Default, text_x, text_y, line.text.c_str(),
			hb::shared::text::TextStyle::with_shadow(line.color));

		if (line.has_value && !line.value_text.empty())
		{
			const int label_width = hb::shared::text::measure_drawn_width(GameFont::Default, line.text);
			hb::shared::text::draw_text(GameFont::Default, text_x + label_width, text_y,
				line.value_text.c_str(), hb::shared::text::TextStyle::with_shadow(line.value_color));
		}

		text_y += line_height;
	}
}
