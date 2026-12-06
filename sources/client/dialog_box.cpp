#include "dialog_box.h"
#include "dialog_box_manager.h"
#include "cursor_target.h"
#include "player.h"
#include "game.h"
#include "net_link.h"
#include "panel_kit.h"
#include "event_list_manager.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "input.h"
#include "item_tooltip.h"
#include "ui_edges.h"
#include "renderer.h"
#include "log.h"
#include "localization.h"
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using hb::shared::geometry::GameRectangle;

namespace hb::client::dialog_frame
{
	/// <summary>Returns the overlap of two clip rects (empty when they do not meet). The renderer's unbounded_clip
	/// leaves the other rect as it is.</summary>
	/// <tags>scissor, clip rect</tags>
	GameRectangle intersect_clip(const GameRectangle& a, const GameRectangle& b)
	{
		const int left = (std::max)(a.Left(), b.Left());
		const int top = (std::max)(a.Top(), b.Top());
		const int right = (std::min)(a.Right(), b.Right());
		const int bottom = (std::min)(a.Bottom(), b.Bottom());
		return GameRectangle(left, top, (std::max)(0, right - left), (std::max)(0, bottom - top));
	}

	/// <summary>Sets the renderer's clip to a GameRectangle.</summary>
	/// <tags>scissor, clip rect</tags>
	void apply_clip(hb::shared::render::IRenderer& renderer, const GameRectangle& clip)
	{
		renderer.set_clip_area(clip.x, clip.y, clip.width, clip.height);
	}

	/// <summary>Returns true when two clip rects are the same rect.</summary>
	/// <tags>scissor, clip rect</tags>
	bool same_clip(const GameRectangle& a, const GameRectangle& b)
	{
		return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
	}

	/// <summary>Returns the width text draws in style at the UI scale in force, in the dialogs' default font.</summary>
	/// <tags>dialog text, text measurement, ui scale</tags>
	int text_width(std::string_view text, const hb::shared::text::TextStyle& style)
	{
		return hb::shared::text::measure_drawn_width(GameFont::Default, text, style);
	}

	/// <summary>Returns the 1:1 width an aligned draw of text centres by, whatever the UI scale.</summary>
	/// <tags>dialog text, text measurement, centring</tags>
	int layout_width(std::string_view text, const hb::shared::text::TextStyle& style)
	{
		return hb::shared::text::measure_text(GameFont::Default, text, style).width;
	}

	/// <summary>How far a line's ink can reach right of its measured width (about 2 px): the +1 drop shadow,
	/// the measured width's truncation and the draw's rounding.</summary>
	/// <tags>dialog text, text measurement, drop shadow</tags>
	constexpr int ink_overhang = 2;

	/// <summary>Returns true for a separator line, one character repeated ("=====", never a letter or digit): cutting it
	/// loses nothing.</summary>
	/// <tags>dialog text, text overflow, separator</tags>
	bool is_separator(std::string_view text)
	{
		return !text.empty() && !std::isalnum(static_cast<unsigned char>(text.front()))
			&& text.find_first_not_of(text.front()) == std::string_view::npos;
	}

	/// <summary>Returns how many of text's first characters fit in width px with end behind them.</summary>
	/// <tags>dialog text, text measurement</tags>
	std::size_t fitting_chars(std::string_view text, int width, const hb::shared::text::TextStyle& style,
		std::string_view end = {})
	{
		std::size_t fits = 0;
		for (std::size_t over = text.size() + 1; over - fits > 1;)
		{
			const std::size_t mid = fits + (over - fits) / 2;
			if (text_width(std::string(text.substr(0, mid)) + std::string(end), style) <= width)
				fits = mid;
			else
				over = mid;
		}
		return fits;
	}

	/// <summary>Returns text shortened to end in "..." (a separator line just shorter) so that it and tail are at most width px.</summary>
	/// <tags>dialog text, text overflow, ellipsis</tags>
	std::string shorten_text(std::string_view text, int width, const hb::shared::text::TextStyle& style,
		std::string_view tail = {})
	{
		const std::string end = (is_separator(text) ? "" : "...") + std::string(tail);
		text = text.substr(0, fitting_chars(text, width, style, end));
		while (text.ends_with(' '))
			text.remove_suffix(1);
		return std::string(text) + end;
	}

	/// <summary>Returns true when clip shows the whole of a line centred in x1..x2 by its layout_w and drawn_w wide, past
	/// the box too.</summary>
	/// <tags>dialog text, clip rect, centring, ui scale</tags>
	/// <remarks>Doubled, so the centring's half pixel is exact.</remarks>
	bool fits_in_place(int x1, int x2, int layout_w, int drawn_w, const GameRectangle& clip)
	{
		const int start = x1 + x2 - layout_w;
		return start >= 2 * clip.Left() && start + 2 * drawn_w <= 2 * (clip.Right() - ink_overhang);
	}

	/// <summary>Returns text word-wrapped into rows of at most width px: greedy, broken at spaces only (those at a break
	/// are dropped, all others kept). A single word wider than width is a row of its own.</summary>
	/// <tags>dialog text, word wrap</tags>
	std::vector<std::string> wrap_text(std::string_view text, int width, const hb::shared::text::TextStyle& style)
	{
		std::vector<std::string> rows;
		std::string_view rest = text;
		while (rest.find_first_not_of(' ') != std::string_view::npos && text_width(rest, style) > width)
		{
			// The row's own indent is not a break
			const std::size_t first_word = rest.find_first_not_of(' ');
			std::size_t cut = rest.find(' ', first_word);
			if (cut == std::string_view::npos)
				break;
			for (std::size_t next = rest.find_first_not_of(' ', cut); next != std::string_view::npos;
				next = rest.find_first_not_of(' ', cut))
			{
				const std::size_t end = (std::min)(rest.find(' ', next), rest.size());
				if (text_width(rest.substr(0, end), style) > width)
					break;
				cut = end;
			}
			rows.emplace_back(rest.substr(0, cut));
			rest.remove_prefix((std::min)(rest.find_first_not_of(' ', cut), rest.size()));
		}
		if (!rest.empty() || rows.empty())
			rows.emplace_back(rest);
		return rows;
	}

	/// <summary>Returns text wrapped as wrap_text's, a word wider than width broken where it fills a row.</summary>
	/// <tags>dialog text, word wrap</tags>
	std::vector<std::string> wrap_whole_text(std::string_view text, int width, const hb::shared::text::TextStyle& style)
	{
		std::vector<std::string> rows;
		for (const std::string& row : wrap_text(text, width, style))
		{
			std::string_view rest = row;
			while (text_width(rest, style) > width)
			{
				const std::size_t count = (std::max)(fitting_chars(rest, width, style), std::size_t{1});
				rows.emplace_back(rest.substr(0, count));
				rest.remove_prefix(count);
			}
			if (!rest.empty())
				rows.emplace_back(rest);
		}
		return rows;
	}

	/// <summary>Returns the y of the first of count rows whose last is at y: never above top, so the first stays in the
	/// clip.</summary>
	/// <tags>dialog text, word wrap</tags>
	int first_row_y(std::size_t count, int y, int line_step, int top)
	{
		return (std::max)(y - line_step * (static_cast<int>(count) - 1), top);
	}

	/// <summary>Sets a clip back when it goes out of scope.</summary>
	/// <tags>scissor, clip rect</tags>
	class clip_restore
	{
	public:
		clip_restore(hb::shared::render::IRenderer& renderer, const GameRectangle& clip) : m_renderer(renderer), m_clip(clip) {}
		~clip_restore() { apply_clip(m_renderer, m_clip); }
		clip_restore(const clip_restore&) = delete;
		clip_restore& operator=(const clip_restore&) = delete;

	private:
		hb::shared::render::IRenderer& m_renderer;
		GameRectangle m_clip;
	};
}

using namespace hb::client::dialog_frame;

IDialogBox::IDialogBox(DialogBoxId::Type id, CGame* game)
	: m_game(game)
	, m_id(id)
{
}

void IDialogBox::draw_scoped()
{
	hb::shared::render::IRenderer& renderer = *m_game->m_Renderer;
	m_frame_clip = renderer.get_clip_area();
	m_expected_clip = m_frame_clip;
	const clip_restore restore(renderer, m_frame_clip);
	clear_hint();
	on_draw();
#ifdef _DEBUG
	if (!m_clip_leak_logged && !same_clip(renderer.get_clip_area(), m_expected_clip))
	{
		m_clip_leak_logged = true;
		hb::logger::warn("dialog {}: on_draw left a clip the dialog framework did not set (d-082)",
			static_cast<int>(m_id));
	}
#endif
}

void IDialogBox::set_enabled(bool enabled)
{
	m_enabled = enabled;
	clear_hint();
}

void IDialogBox::clear_hint()
{
	m_hint_lines.clear();
	m_row_hint.clear();
	m_row_noted = false;
}

hb::client::kit_point IDialogBox::hint_position(int w, int h) const
{
	constexpr int mouse_gap = 25;        // as the ground item tooltip's
	constexpr int mouse_gap_above = 5;
	const hb::client::window_edges edges = hb::client::ui_edges();
	const int mouse_y = hb::shared::input::get_mouse_y();
	int y = mouse_y + mouse_gap;
	if (y + h > edges.bottom)
		y = mouse_y - mouse_gap_above - h;
	return {edges.clamp_x(hb::shared::input::get_mouse_x(), w), edges.clamp_y(y, h)};
}

void IDialogBox::draw_hint() const
{
	const bool has_lines = !m_hint_lines.empty() || !m_row_hint.empty();
	if (!has_lines && !has_custom_hint())
		return;
	// Not while the mouse is not ours, or carries a dialog or an item
	if (hb::shared::input::is_suppressed() || CursorTarget::GetSelectedType() != SelectedObjectType::None
		|| m_manager->dialog_at_mouse() != static_cast<int>(m_id))
		return;
	if (draw_custom_hint() || !has_lines)
		return;
	const hb::client::window_edges edges = hb::client::ui_edges();
	const hb::shared::text::TextStyle style = hb::client::dialog_text::style(hb::client::dialog_text::role::value);
	const int room = edges.right - edges.left - 2 * item_tooltip::text_margin_x;
	item_tooltip box;
	box.set_wrap_width(0);   // rows are already wrapped to the screen below
	const auto add = [&](std::string_view line) {
		for (const std::string& row : wrap_whole_text(line, room - ink_overhang, style))
			box.add_line(row, GameColors::UIWhite);
	};
	if (!m_row_hint.empty() && std::ranges::find(m_hint_lines, m_row_hint) == m_hint_lines.end())
		add(m_row_hint);
	for (const std::string& line : m_hint_lines)
	{
		if (line.empty())
			box.add_blank_line();
		else
			add(line);
	}
	const hb::client::kit_point at = hint_position(box.width(), box.height());
	box.draw(at.x, at.y, m_game->m_Renderer);
}

void IDialogBox::add_hint_line(std::string_view line)
{
	m_hint_lines.emplace_back(line);
}

void IDialogBox::note_row(int x, int y, int w, std::string_view hint)
{
	constexpr int row_h = 15;
	const int mouse_x = hb::shared::input::get_mouse_x();
	const int mouse_y = hb::shared::input::get_mouse_y();
	const GameRectangle row = intersect_clip(GameRectangle(x, y, w, row_h), m_game->m_Renderer->get_clip_area());
	if (mouse_x < row.Left() || mouse_x >= row.Right() || mouse_y < row.Top() || mouse_y >= row.Bottom())
		return;
	if (is_separator(hint))
		hint = {};
	// Of two texts on one row, the shortened one has the hint
	if (m_row_noted && (y < m_row_hint_y || (y == m_row_hint_y && hint.empty())))
		return;
	m_row_noted = true;
	m_row_hint_y = y;
	m_row_hint = hint;
}

void IDialogBox::set_framework_clip(const GameRectangle& clip)
{
	m_expected_clip = clip;
	apply_clip(*m_game->m_Renderer, clip);
}

void IDialogBox::clip_content(int x, int y, const hb::client::kit_rect& r)
{
	set_framework_clip(intersect_clip(m_frame_clip, GameRectangle(x + r.x, y + r.y, r.w, r.h)));
}

void IDialogBox::clip_frame(int x, int y, const hb::client::kit_point& size)
{
	constexpr int border = kit_layout::frame_border;
	clip_content(x, y, {border, border, size.x - 2 * border, size.y - 2 * border});
}

std::pair<int, int> IDialogBox::visible_span(int x1, int x2) const
{
	const GameRectangle clip = m_game->m_Renderer->get_clip_area();
	return {(std::max)(x1, clip.Left()), (std::min)(x2, clip.Right() - ink_overhang)};
}

IDialogBox::frame_layer::frame_layer(IDialogBox& dialog)
	: m_dialog(dialog)
	, m_content(dialog.m_game->m_Renderer->get_clip_area())
	, m_expected(dialog.m_expected_clip)
{
	m_dialog.set_framework_clip(m_dialog.m_frame_clip);
}

IDialogBox::frame_layer::~frame_layer()
{
	apply_clip(*m_dialog.m_game->m_Renderer, m_content);
	m_dialog.m_expected_clip = m_expected;
}

bool IDialogBox::mouse_in(const ui_rect& r) const
{
	int mx = hb::shared::input::get_mouse_x();
	int my = hb::shared::input::get_mouse_y();
	return mx >= m_x + r.x && mx < m_x + r.x + r.w
		&& my >= m_y + r.y && my < m_y + r.y + r.h;
}

void IDialogBox::draw_text_button(int sX, int sY, int frame, bool is_trans)
{
	hb::client::draw_text_button(m_game, sX, sY, frame, is_trans);
}

void IDialogBox::draw_new_dialog_box(char type, int sX, int sY, int frame, bool is_no_color_key, bool is_trans)
{
	hb::client::draw_new_dialog_box(m_game, type, sX, sY, frame, is_no_color_key, is_trans);
}

const hb::client::panel_style& kit_frame_style(kit_frame::type style)
{
	// Built once: the kit part names per style (matched to the original sprite frames, HH-0066)
	static const hb::client::panel_style gold_box{"stone_cloth", "wood_light", "gold"};
	static const hb::client::panel_style rivet_box{"stone_cloth", "wood_light", "rivet"};
	return style == kit_frame::rivet_box ? rivet_box : gold_box;
}

void draw_kit_notice_frame(const hb::client::panel_kit& kit, int x, int y, std::string_view title, int title_y, float alpha)
{
	const hb::client::kit_dialog dialog(kit, kit_layout::notice_size, hb::client::kit_point{x, y}, alpha,
		kit_frame_style(kit_frame::rivet_box));
	dialog.inset(kit_layout::notice_panel);
	// After the panel: the notice headings sit on it, unlike the tall dialogs' titles above theirs
	if (!title.empty())
		dialog.title(title, title_y, kit_layout::title_fill);
}

void IDialogBox::draw_kit_background(kit_frame::type style, int x, int y, int w, int h)
{
	m_game->get_panel_kit().compose(x, y, w, h, kit_frame_style(style), hb::client::dialog_alpha());
	clip_frame(x, y, {w, h});
}

namespace hb::client::dialog_frame
{
	// The tall dialogs' kit titles, keyed by the frame number of the old Text sprite strip they replace
	struct tall_title
	{
		int text_frame;
		std::string_view key;
		int y;   // from the baked strip's cap rows, placed as the system menu title (HH-0065)
	};
	constexpr tall_title tall_titles[] = {
		{11, "ui.shop.title", 21},
		{10, "ui.repair.title", 22},
		{21, "ui.bank.title", 22},
		{1, "ui.skills.title", 20},
		{4, "ui.quest.title", 20},
		{3, "ui.party.title", 20},
		{18, "ui.cityhall.title", 21},
		{19, "ui.guild.title", 21},
		{2, "ui.level_up.title", 19},
		{5, "ui.item_upgrade.title", 19},
		// The crusade map dialogs' strips (draw_crusade_frame)
		{15, "ui.crusade.commander.title", 20},
		{16, "ui.crusade.constructor.title", 20},
		{17, "ui.crusade.soldier.title", 20},
	};

	const tall_title* find_title(int text_frame)
	{
		const auto title = std::find_if(std::begin(tall_titles), std::end(tall_titles),
			[text_frame](const tall_title& t) { return t.text_frame == text_frame; });
		return title != std::end(tall_titles) ? title : nullptr;
	}
}

void IDialogBox::draw_tall_frame(tall_frame::type style, int x, int y, int title_frame, tall_panel::type panel)
{
	// The default panel_style is the stone-cornered frame
	static const hb::client::panel_style stone{};
	const hb::client::kit_dialog dialog(m_game->get_panel_kit(), kit_layout::tall_size, hb::client::kit_point{x, y}, hb::client::dialog_alpha(),
		style == tall_frame::rivet ? kit_frame_style(kit_frame::rivet_box) : stone);
	// A title_frame missing from tall_titles draws no kit title: add new callers' titles to the table
	if (const tall_title* title = find_title(title_frame))
		dialog.title(hb::client::tr(title->key), title->y, kit_layout::title_fill, "divider_wave", 14);
	const hb::client::kit_rect& content = panel == tall_panel::scrollbar ? kit_layout::tall_scroll_panel : kit_layout::tall_panel;
	dialog.inset(content);
	clip_content(x, y, content);
}

void IDialogBox::draw_notice_frame(int x, int y, std::string_view title, int title_y)
{
	draw_kit_notice_frame(m_game->get_panel_kit(), x, y, title, title_y, hb::client::dialog_alpha());
	clip_content(x, y, kit_layout::notice_panel);
}

void IDialogBox::draw_crusade_frame(int title_frame, int x, int y)
{
	// The original frame (311x373, pivot y 39, drawn 5 px up) hangs under the 34 px title strip: 407 tall in all
	constexpr hb::client::kit_point crusade_size{311, 407};
	const hb::client::kit_dialog dialog(m_game->get_panel_kit(), crusade_size, hb::client::kit_point{x, y},
		hb::client::dialog_alpha(), kit_frame_style(kit_frame::gold_box));
	if (const tall_title* title = find_title(title_frame))
		dialog.title(hb::client::tr(title->key), title->y, kit_layout::title_fill, "divider_wave", 14);
	dialog.inset(kit_layout::crusade_status);
	clip_frame(x, y, crusade_size);
}

void IDialogBox::put_crusade_status(int x, int y, int text_y, std::string_view text, std::string_view compact_text)
{
	const GameRectangle content = m_expected_clip;
	clip_content(x, y, kit_layout::crusade_status);
	const hb::shared::text::TextStyle style = hb::shared::text::TextStyle::from_color(GameColors::UIBlack);
	const auto [left, right] = visible_span(x, x + m_size_x);
	if (!compact_text.empty() && text_width(text, style) > right - left)
		text = compact_text;
	draw_aligned(x, x + m_size_x, y + text_y, text, style);
	set_framework_clip(content);
}

void IDialogBox::draw_mouse_hint(std::string_view text, int offset_y)
{
	constexpr int offset_x = 20;
	const frame_layer layer(*this);
	put_string(hb::shared::input::get_mouse_x() + offset_x, hb::shared::input::get_mouse_y() + offset_y,
		text, hb::shared::text::TextStyle::with_shadow(GameColors::UIWhite));
}

void IDialogBox::draw_stat_table(int x, int y)
{
	const hb::client::panel_kit& kit = m_game->get_panel_kit();
	constexpr int row_count = 6;
	constexpr int row_step = 19;
	for (int row = 0; row < row_count; row++)
	{
		const int row_y = y + 127 + row_step * row;
		kit.piece("btn_sq_plus_dark", x + 195, row_y);
		kit.piece("btn_sq_minus_dark", x + 210, row_y);
	}
}

namespace hb::client::dialog_frame
{
	// A stat-table value box, dialog-relative: the old frame 4's box (measured, HH-0094), where its value text
	// starts, and how far a long value may widen it
	struct stat_box_layout
	{
		int x;
		int w;
		int text_x;
		int min_x;       // leftmost edge: clear of the label or the box to the left
		int max_right;   // rightmost edge: clear of the box or the +/- buttons to the right
		bool centred;    // grows both ways (free space on both sides), else leftwards only
	};
	constexpr stat_box_layout stat_boxes[] = {
		{74, 18, 73, 20, 146, true},      // points: nothing beside it; up to 126 wide
		{104, 34, 109, 98, 138, false},   // current: the widest label ("Intelligence") ends at 96; up to 40 wide
		{155, 34, 162, 142, 189, false},  // next: 4 px right of the current box, 6 px left of +; up to 47 wide
	};
}

void IDialogBox::draw_stat_value(int x, int y, stat_box::type box, int text_y, std::string_view text,
	hb::client::dialog_text::role::type role)
{
	constexpr int text_pad = 3;
	const stat_box_layout& b = stat_boxes[box];
	const int text_w = text_width(text, hb::client::dialog_text::style(role));
	int box_x = b.x;
	int box_w = b.w;
	const bool fits = b.text_x + text_w + text_pad <= b.x + b.w;
	if (!fits)
	{
		const int need = std::max(b.w, text_w + 2 * text_pad);
		if (b.centred)
			box_x = b.x - (need - b.w) / 2;
		else
			box_x = b.x + b.w - need;
		box_x = std::max(box_x, b.min_x);
		box_w = std::min(need, b.max_right - box_x);
	}
	// A standard inset on the frame's cloth grid (d-037)
	m_game->get_panel_kit().inset({x + box_x, y + text_y - 1, box_w, 17}, "stone_field", 0.0f, 1.0f,
		hb::client::kit_point{x + 1, y + 1});
	// A left-aligned box's value at its base box keeps the old text place; the points box (3.82 draws its text at
	// x 73, 1 px left of the box's edge) and any widened box centre the value across, at the same height
	const int text_x = (fits && !b.centred) ? b.text_x : box_x + (box_w - text_w) / 2;
	put_string(x + text_x, y + text_y, text, role);
}

void IDialogBox::draw_tall_scrollbar(int x, int y, float pos)
{
	const hb::client::kit_rect& t = kit_layout::tall_track;
	// The track sits beside the panel, outside the content area: a frame part
	const frame_layer frame(*this);
	m_game->get_panel_kit().scrollbar({x + t.x, y + t.y, t.w, t.h}, std::clamp(pos, 0.0f, 1.0f));
}

void IDialogBox::put_string(int iX, int iY, std::string_view string, const hb::shared::render::Color& color)
{
	draw_left(iX, iY, string, {}, hb::shared::text::TextStyle::from_color(color));
}

void IDialogBox::draw_left(int iX, int iY, std::string_view text, std::string_view tail,
	const hb::shared::text::TextStyle& style)
{
	const std::string joined = tail.empty() ? std::string{} : std::string(text) + std::string(tail);
	const std::string_view line = tail.empty() ? text : std::string_view(joined);
	const GameRectangle clip = m_game->m_Renderer->get_clip_area();
	const int room = clip.Right() - iX;
	if (same_clip(clip, hb::shared::render::unbounded_clip) || room <= 0)
	{
		hb::shared::text::draw_text(GameFont::Default, iX, iY, line, style);
		return;
	}
	const int fit_w = room - ink_overhang;
	const bool whole = text_width(line, style) <= fit_w;
	hb::shared::text::draw_text(GameFont::Default, iX, iY, whole ? std::string(line) : shorten_text(text, fit_w, style, tail),
		style);
	note_row(iX, iY, room, whole ? std::string_view{} : line);
}

void IDialogBox::put_string_keep_tail(int iX, int iY, std::string_view text, std::string_view tail,
	hb::client::dialog_text::role::type role)
{
	draw_left(iX, iY, text, tail, hb::client::dialog_text::style(role));
}

bool IDialogBox::shows_whole_line(int x1, int x2, std::string_view string) const
{
	if (same_clip(m_game->m_Renderer->get_clip_area(), hb::shared::render::unbounded_clip))
		return true;
	// Every role measures alike: a role sets only the colour
	const hb::shared::text::TextStyle style = hb::client::dialog_text::style(hb::client::dialog_text::role::value);
	const int text_w = text_width(string, style);
	const auto [left, right] = visible_span(x1, x2);
	return fits_in_place(x1, x2, layout_width(string, style), text_w, m_game->m_Renderer->get_clip_area())
		|| text_w <= right - left;
}

void IDialogBox::draw_aligned(int x1, int x2, int iY, std::string_view string, const hb::shared::text::TextStyle& style)
{
	if (string.empty())
		return;
	const GameRectangle clip = m_game->m_Renderer->get_clip_area();
	if (same_clip(clip, hb::shared::render::unbounded_clip))
	{
		hb::shared::text::draw_text_aligned(GameFont::Default, x1, iY, x2 - x1, 15, string, style,
			hb::shared::text::Align::TopCenter);
		return;
	}
	const int text_w = text_width(string, style);
	// Centred in the caller's box (its 3.82 place) while the clip shows the whole line there, past the box too (a
	// dialog without a content clip always draws here)
	const int layout_w = layout_width(string, style);
	const bool in_place = fits_in_place(x1, x2, layout_w, text_w, clip);
	const auto [left, right] = visible_span(x1, x2);
	if (!in_place && right <= left)
		return;
	const int box_w = right - left;
	if (in_place || (text_w <= box_w && layout_w <= box_w))
	{
		// Centred by its layout width, a line drawn wider moves left by what would pass the box
		const int past = in_place ? 0 : (std::max)(0, (box_w - layout_w + 1) / 2 + text_w - box_w);
		const int centre_x = in_place ? x1 : left - past;
		const int centre_w = in_place ? x2 - x1 : box_w;
		hb::shared::text::draw_text_aligned(GameFont::Default, centre_x, iY, centre_w, 15, string, style,
			hb::shared::text::Align::TopCenter);
		note_row(left, iY, box_w, {});
		return;
	}
	// Wider than its box: from the box's left edge, shortened, so the start stays readable. A line only laid out wider
	// draws whole from there: centred, it would start left of the box
	put_left_string(x1, x2, iY, string, style);
}

void IDialogBox::put_left_string(int x1, int x2, int iY, std::string_view string, const hb::shared::text::TextStyle& style)
{
	const auto [left, right] = visible_span(x1, x2);
	const int box_w = right - left;
	if (string.empty() || box_w <= 0)
		return;
	const bool whole = text_width(string, style) <= box_w;
	hb::shared::text::draw_text_aligned(GameFont::Default, left, iY, box_w, 15,
		whole ? std::string(string) : shorten_text(string, box_w, style), style, hb::shared::text::Align::TopLeft);
	note_row(left, iY, box_w, whole ? std::string_view{} : string);
}

int IDialogBox::put_wrapped_string(int x1, int x2, int iY, std::string_view string,
	hb::client::dialog_text::role::type role, int line_step)
{
	return put_wrapped_string(x1, x2, iY, string, hb::client::dialog_text::style(role), line_step);
}

int IDialogBox::put_wrapped_string(int x1, int x2, int iY, std::string_view string,
	const hb::shared::text::TextStyle& style, int line_step)
{
	const auto [left, right] = visible_span(x1, x2);
	if (string.find_first_not_of(' ') == std::string_view::npos)
		return iY;
	// A word wider than the box sits alone on its row, and draw_aligned cuts it
	for (const std::string& row : wrap_text(string, right - left, style))
	{
		draw_aligned(x1, x2, iY, row, style);
		iY += line_step;
	}
	return iY;
}

int IDialogBox::put_left_wrapped_string(int iX, int iY, std::string_view string,
	hb::client::dialog_text::role::type role, int line_step)
{
	if (string.find_first_not_of(' ') == std::string_view::npos)
		return iY;
	const int right = m_game->m_Renderer->get_clip_area().Right() - ink_overhang;
	for (const std::string& row : wrap_text(string, right - iX, hb::client::dialog_text::style(role)))
	{
		put_string(iX, iY, row, role);
		iY += line_step;
	}
	return iY;
}

void IDialogBox::put_string_up(int iX, int iY, std::string_view string, const hb::shared::text::TextStyle& style,
	int line_step)
{
	const GameRectangle clip = m_game->m_Renderer->get_clip_area();
	const std::vector<std::string> rows = wrap_text(string, clip.Right() - ink_overhang - iX, style);
	iY = first_row_y(rows.size(), iY, line_step, clip.Top());
	for (const std::string& row : rows)
	{
		put_string(iX, iY, row, style);
		iY += line_step;
	}
}

void IDialogBox::put_aligned_string_up(int x1, int x2, int iY, std::string_view string,
	const hb::shared::text::TextStyle& style, int line_step)
{
	const auto [left, right] = visible_span(x1, x2);
	const std::vector<std::string> rows = wrap_text(string, right - left, style);
	iY = first_row_y(rows.size(), iY, line_step, m_game->m_Renderer->get_clip_area().Top());
	for (const std::string& row : rows)
	{
		draw_aligned(x1, x2, iY, row, style);
		iY += line_step;
	}
}

void IDialogBox::wrapped_lines::update(std::span<const std::string> lines, int width, std::string_view markers)
{
	while (!lines.empty() && lines.back().empty())
		lines = lines.first(lines.size() - 1);
	const hb::shared::render::IRenderer* renderer = hb::shared::render::Renderer::get();
	const float ui_scale = renderer ? renderer->ui_scale() : 1.0f;
	if (width == m_width && ui_scale == m_ui_scale && std::ranges::equal(lines, m_lines))
		return;
	m_ui_scale = ui_scale;
	m_lines.assign(lines.begin(), lines.end());
	m_width = width;
	m_rows.clear();
	// Every role measures alike: a role sets only the colour
	const hb::shared::text::TextStyle style = hb::client::dialog_text::style(hb::client::dialog_text::role::label);
	for (const std::string& line : m_lines)
	{
		const bool marked = !line.empty() && markers.find(line.front()) != std::string_view::npos;
		const std::string_view marker = std::string_view(line).substr(0, marked ? 1 : 0);
		for (const std::string& row : wrap_text(std::string_view(line).substr(marker.size()), width, style))
			m_rows.push_back(std::string(marker) + row);
	}
}

std::string_view IDialogBox::wrapped_lines::row(int index) const
{
	if (index < 0 || index >= count())
		return {};
	return m_rows[static_cast<std::size_t>(index)];
}

void IDialogBox::put_aligned_string(int x1, int x2, int iY, std::string_view string, const hb::shared::render::Color& color)
{
	draw_aligned(x1, x2, iY, string, hb::shared::text::TextStyle::from_color(color));
}

void IDialogBox::put_string(int iX, int iY, std::string_view string, hb::client::dialog_text::role::type role)
{
	draw_left(iX, iY, string, {}, hb::client::dialog_text::style(role));
}

void IDialogBox::put_aligned_string(int x1, int x2, int iY, std::string_view string, hb::client::dialog_text::role::type role)
{
	draw_aligned(x1, x2, iY, string, hb::client::dialog_text::style(role));
}

void IDialogBox::put_string(int iX, int iY, std::string_view string, const hb::shared::text::TextStyle& style)
{
	draw_left(iX, iY, string, {}, style);
}

void IDialogBox::put_aligned_string(int x1, int x2, int iY, std::string_view string, const hb::shared::text::TextStyle& style)
{
	draw_aligned(x1, x2, iY, string, style);
}

void IDialogBox::add_event_list(std::string_view txt, char color, bool dup_allow)
{
	event_list_manager::get().add_event(txt, color, dup_allow);
}

bool IDialogBox::send_game_packet_impl(const hb::net::packet_base& pkt, size_t size, bool encrypt)
{
	return hb::client::send_game_packet_impl(m_game, pkt, size, encrypt);
}

void IDialogBox::set_default_rect(short sX, short sY, short size_x, short size_y)
{
	m_x = sX;
	m_y = sY;
	m_size_x = size_x;
	m_size_y = size_y;
}

void IDialogBox::enable_dialog_box(DialogBoxId::Type id, int type, int64_t v1, int v2, std::string_view string)
{
	m_manager->enable_dialog_box(id, type, v1, v2, string);
}

void IDialogBox::disable_dialog_box(DialogBoxId::Type id)
{
	m_manager->disable_dialog_box(id);
}

void IDialogBox::disable_this_dialog()
{
	m_manager->disable_dialog_box(m_id);
}

IDialogBox* IDialogBox::get_dialog_box(DialogBoxId::Type id)
{
	return m_manager->get_dialog_box(id);
}

CPlayer& IDialogBox::player() const
{
	return m_manager->get_player();
}
