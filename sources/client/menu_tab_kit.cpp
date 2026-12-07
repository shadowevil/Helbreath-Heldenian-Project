#include "menu_tab_kit.h"
#include "audio_manager.h"
#include "ccontrols.h"
#include "dialog_text_styles.h"
#include <algorithm>
#include <cmath>

namespace role = hb::client::dialog_text::role;
using hb::client::dialog_text::draw;

namespace hb::client
{
	// =========================================================================
	// CONTROL HELPERS
	// =========================================================================
	void quiesce_control(cc::control& c)
	{
		cc::input_state idle;
		idle.mouse_x = -10000;
		idle.mouse_y = -10000;
		c.update(idle, idle);
	}

	void show_control(cc::control& c, bool visible)
	{
		if (!visible && c.is_visible())
			quiesce_control(c);
		c.set_visible(visible);
	}

	void enable_control(cc::control& c, bool enabled)
	{
		if (!enabled && c.is_enabled())
			quiesce_control(c);
		c.set_enabled(enabled);
	}

	cc::render_handler kit_button_handler(const panel_kit& kit, std::function<std::string()> text,
		std::function<bool()> lit, const float* alpha)
	{
		return [&kit, text = std::move(text), lit = std::move(lit), alpha](const cc::control& c)
		{
			const cc::rect sb = c.screen_bounds();
			kit.button(kit.style_of(button_layout::small), text(), {sb.x, sb.y, sb.w, sb.h},
				c.is_highlighted() || (lit && lit()), alpha ? *alpha : 1.0f);
		};
	}

	// =========================================================================
	// ROWS
	// =========================================================================
	menu_rows::menu_rows(const panel_kit& kit, const menu_layout& layout, const float* alpha)
		: m_kit(kit), m_layout(layout), m_alpha(alpha)
	{
	}

	void menu_rows::add_heading(cc::panel* page, std::string_view text)
	{
		const panel_kit& kit = m_kit;
		const float* alpha = m_alpha;
		auto* head = page->add<cc::label>(m_next_id++, cc::rect{m_layout.head_x, m_row_y - 8, m_layout.head_w, 16}, std::string(text).c_str());
		head->set_render_handler([&kit, alpha](const cc::control& c)
		{
			const auto& l = static_cast<const cc::label&>(c);
			const cc::rect sb = c.screen_bounds();
			const int cy = sb.y + 8;
			kit.text("category_title", l.text(), sb.x, cy, text_anchor::lcap, kit.recipe_fill("category_title"), 1.0f, sb.h);
			const int rule_x = sb.x + kit.drawn_width("category_title", l.text()) + 6;
			// The rule is 2 px high, its middle on the capitals'
			kit.rule(rule_x, cy - 1, sb.x + sb.w - rule_x, *alpha);
		});
		m_row_y += m_layout.head_h;
	}

	cc::label* menu_rows::add_label(cc::panel* page, std::string_view text, int top, int h)
	{
		const panel_kit& kit = m_kit;
		auto* label = page->add<cc::label>(m_next_id++,
			cc::rect{m_layout.label_x, m_row_y + top, m_layout.ctl_x - m_layout.label_x - 4, h}, std::string(text).c_str());
		label->set_render_handler([&kit](const cc::control& c)
		{
			const cc::rect sb = c.screen_bounds();
			draw(kit, "row_value", static_cast<const cc::label&>(c).text(), sb.x, sb.y + sb.h / 2, text_anchor::lcap,
				c.is_effectively_enabled() ? role::label : role::disabled, 1.0f, sb.h);
		});
		return label;
	}

	cc::check_box* menu_rows::add_check(cc::panel* page, std::string_view text, std::function<void(bool)> on_change)
	{
		cc::label* label = add_label(page, text, check_top, check_h);
		auto* box = page->add<cc::check_box>(m_next_id++, cc::rect{m_layout.ctl_x, m_row_y + check_top, check_h, check_h});
		box->set_on_change([on_change = std::move(on_change)](int, bool checked) { on_change(checked); });
		skin_check_box(*box, m_kit);
		link(label, box);
		m_row_y += m_layout.row_h;
		return box;
	}

	cc::dropdown* menu_rows::add_dropdown(cc::panel* page, std::string_view text, std::function<void(int)> on_change)
	{
		cc::label* label = add_label(page, text);
		auto* list = page->add<cc::dropdown>(m_next_id++, cc::rect{m_layout.ctl_x, m_row_y - 8, m_layout.ctl_w, 16});
		list->set_max_visible_rows(m_layout.list_rows);
		list->set_on_change([on_change = std::move(on_change)](int, int index) { on_change(index); });
		skin_dropdown(*list, m_kit);
		link(label, list);
		m_lists.push_back(list);
		m_row_y += m_layout.row_h;
		return list;
	}

	void menu_rows::add_info(cc::panel* page, std::string_view text, std::function<std::string()> value)
	{
		const panel_kit& kit = m_kit;
		add_label(page, text);
		auto* field = page->add<cc::label>(m_next_id++, cc::rect{m_layout.ctl_x + 2, m_row_y - 8, m_layout.ctl_w - 2, 16});
		field->set_render_handler([&kit, value = std::move(value)](const cc::control& c)
		{
			const cc::rect sb = c.screen_bounds();
			draw(kit, "row_value", value(), sb.x, sb.y + sb.h / 2, text_anchor::lcap, role::value, 1.0f, sb.h);
		});
		m_row_y += m_layout.row_h;
	}

	void menu_rows::add_info_centered(cc::panel* page, std::string_view text, std::function<std::string()> value, int x, int w)
	{
		const panel_kit& kit = m_kit;
		add_label(page, text);
		auto* field = page->add<cc::label>(m_next_id++, cc::rect{x, m_row_y - 8, w, 16});
		field->set_render_handler([&kit, value = std::move(value)](const cc::control& c)
		{
			const cc::rect sb = c.screen_bounds();
			draw(kit, "row_value", value(), sb.x + sb.w / 2, sb.y + sb.h / 2, text_anchor::cap, role::value, 1.0f, sb.h);
		});
		m_row_y += m_layout.row_h;
	}

	cc::button* menu_rows::add_button(cc::panel* page, int x, kit_point size, std::string text)
	{
		auto* button = page->add<cc::button>(m_next_id++, cc::rect{x, m_row_y - size.y / 2, size.x, size.y});
		button->set_render_handler(kit_button_handler(m_kit, [text = std::move(text)] { return text; }, nullptr, m_alpha));
		return button;
	}

	void menu_rows::sync_checks()
	{
		for (auto& [box, get] : m_checks)
			box->set_checked(get());
	}

	void menu_rows::sync_labels()
	{
		for (auto& [label, control] : m_label_links)
			label->set_enabled(control->is_enabled());
	}

	bool menu_rows::any_list_open() const
	{
		return std::any_of(m_lists.begin(), m_lists.end(), [](const cc::dropdown* list) { return list->is_open(); });
	}

	void menu_rows::close_lists()
	{
		for (cc::dropdown* list : m_lists)
			list->close();
	}

	// =========================================================================
	// TABS
	// =========================================================================
	menu_tab_kit::menu_tab_kit(const panel_kit& kit, menu_rows& rows, cc::panel* parent, const geometry& geo, const float* alpha)
		: m_kit(kit), m_rows(rows), m_parent(parent), m_geo(geo), m_alpha(alpha)
	{
		m_pane_area = parent->add<cc::panel>(m_next_id++, cc::rect{geo.pane.x, geo.pane.y, geo.pane.w, geo.pane.h});
		m_tab_area = parent->add<cc::panel>(m_next_id++, cc::rect{geo.column.x, geo.column.y, geo.column.w, geo.column.h});
	}

	int menu_tab_kit::visible_slots() const
	{
		// Slot i's button spans tab_y + i * step .. + tab_h; it must end by tab_bottom
		return (std::max)(1, (m_geo.tab_bottom - m_geo.tab_y - m_geo.tab_h) / m_geo.tab_step + 1);
	}

	int menu_tab_kit::add_tab(std::string name, const std::function<void(cc::panel*)>& build)
	{
		if (m_scrollbar)
			return -1;   // after finish() the scrollbar would sit under the new page: register every tab before it
		const int index = count();
		tab_entry entry;
		entry.button = m_parent->add<cc::button>(m_next_id++,
			cc::rect{m_geo.tab_x, m_geo.tab_y + index * m_geo.tab_step, m_geo.tab_w, m_geo.tab_h});
		entry.button->set_render_handler(kit_button_handler(m_kit, [name = std::move(name)] { return name; },
			[this, index] { return m_active == index; }, m_alpha));
		entry.button->set_on_click([this, index](int) { m_active = index; });
		entry.page = m_parent->add<cc::panel>(m_next_id++, cc::rect{0, 0, m_geo.dialog_w, m_geo.dialog_h});
		m_rows.begin_page();
		build(entry.page);
		entry.content_bottom = m_rows.content_bottom();
		m_tabs.push_back(entry);
		return index;
	}

	void menu_tab_kit::finish()
	{
		if (m_scrollbar)
			return;   // already finished
		const kit_rect& pane = m_geo.pane;
		// Made after the tab buttons so the marks draw over them, centred in the strip right of the buttons
		auto* marks = m_parent->add<cc::panel>(m_next_id++, cc::rect{m_geo.column.x, m_geo.column.y, m_geo.column.w, m_geo.column.h});
		marks->set_render_handler([this](const cc::control& c)
		{
			const int slots = visible_slots();
			if (count() <= slots)
				return;
			const cc::rect sb = c.screen_bounds();
			const int strip_left = m_geo.tab_x + m_geo.tab_w - m_geo.column.x;   // column-relative
			const int x = sb.x + (strip_left + m_geo.column.w) / 2;
			const int top = sb.y + (m_geo.tab_y - m_geo.column.y) + m_geo.tab_h / 2;
			if (m_first_tab > 0)
				draw(m_kit, "row_value", "^", x, top, text_anchor::cap, role::label);
			if (m_first_tab + slots < count())
				draw(m_kit, "row_value", "v", x, top + (slots - 1) * m_geo.tab_step, text_anchor::cap, role::label);
		});
		m_scrollbar = m_parent->add<cc::button>(m_next_id++, cc::rect{pane.x + pane.w - 17, pane.y + 4, 15, pane.h - 8});
		m_scrollbar->set_click_sound(nullptr);
		m_scrollbar->set_render_handler([this](const cc::control& c)
		{
			if (m_tabs.empty())
				return;
			const tab_entry& t = m_tabs[m_active];
			const int max_scroll = max_scroll_of(t);
			const cc::rect sb = c.screen_bounds();
			m_kit.scrollbar({sb.x, sb.y, sb.w, sb.h}, max_scroll > 0 ? static_cast<float>(t.scroll) / max_scroll : 0.0f, *m_alpha);
		});
	}

	void menu_tab_kit::set_active(int index)
	{
		m_active = std::clamp(index, 0, (std::max)(0, count() - 1));
	}

	int menu_tab_kit::max_scroll_of(const tab_entry& t) const
	{
		const int clip_bottom = m_geo.pane.y + m_geo.pane.h - 4;
		const int row_h = m_rows.layout().row_h;
		const int over = t.content_bottom - clip_bottom;
		return over > 0 ? (over + row_h - 1) / row_h * row_h : 0;
	}

	void menu_tab_kit::layout()
	{
		if (m_tabs.empty())
		{
			if (m_scrollbar)
				show_control(*m_scrollbar, false);
			return;
		}
		m_active = std::clamp(m_active, 0, count() - 1);

		const int slots = visible_slots();
		if (m_active < m_first_tab)
			m_first_tab = m_active;
		else if (m_active >= m_first_tab + slots)
			m_first_tab = m_active - slots + 1;
		m_first_tab = std::clamp(m_first_tab, 0, (std::max)(0, count() - slots));
		for (int i = 0; i < count(); i++)
		{
			const bool in_window = i >= m_first_tab && i < m_first_tab + slots;
			if (in_window)
				m_tabs[i].button->set_local_bounds({m_geo.tab_x, m_geo.tab_y + (i - m_first_tab) * m_geo.tab_step, m_geo.tab_w, m_geo.tab_h});
			show_control(*m_tabs[i].button, in_window);
		}

		for (int i = 0; i < count(); i++)
			show_control(*m_tabs[i].page, i == m_active);

		// A row not wholly inside the pane is hidden because CControls does not clip
		const int clip_top = m_geo.pane.y + 4;
		const int clip_bottom = m_geo.pane.y + m_geo.pane.h - 4;
		tab_entry& t = m_tabs[m_active];
		t.scroll = std::clamp(t.scroll, 0, max_scroll_of(t));
		t.page->set_local_bounds({0, -t.scroll, m_geo.dialog_w, m_geo.dialog_h});
		for (const auto& child : t.page->children())
		{
			const int top = child->local_bounds().y - t.scroll;
			show_control(*child, top >= clip_top && top + child->local_bounds().h <= clip_bottom);
		}
		if (m_scrollbar)
			show_control(*m_scrollbar, max_scroll_of(t) > 0);
	}

	void menu_tab_kit::handle_drag(int mouse_y)
	{
		// A held control keeps its hold while the mouse button is down, wherever the mouse goes
		if (!m_scrollbar || m_tabs.empty() || !m_scrollbar->is_held())
			return;
		tab_entry& t = m_tabs[m_active];
		const cc::rect sb = m_scrollbar->screen_bounds();
		const float pos = m_kit.scrollbar_pos_at({sb.x, sb.y, sb.w, sb.h}, mouse_y);
		const int row_h = m_rows.layout().row_h;
		t.scroll = static_cast<int>(std::lround(pos * (max_scroll_of(t) / row_h))) * row_h;
	}

	void menu_tab_kit::handle_wheel(int notches)
	{
		if (m_tabs.empty())
			return;
		tab_entry& t = m_tabs[m_active];
		if (m_pane_area->is_hovered() && max_scroll_of(t) > 0)
			t.scroll = std::clamp(t.scroll - notches * wheel_rows * m_rows.layout().row_h, 0, max_scroll_of(t));
		else if (m_tab_area->is_hovered())
		{
			m_active = ((m_active - notches) % count() + count()) % count();
			audio_manager::get().play_game_sound(sound_type::effect, 14, 5);
		}
	}

	void menu_tab_kit::draw_fields(const kit_dialog& frame) const
	{
		frame.text_area(m_geo.column, 0.8f);
		frame.inset(m_geo.pane);
	}
}
