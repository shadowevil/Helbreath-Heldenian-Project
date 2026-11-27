#pragma once
#include "control_collection.h"
#include "panel_kit.h"
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace cc
{
	class button;
	class check_box;
	class dropdown;
	class label;
}

// The tab-menu kit shared by the System Menu and the Debug Menu (HH-0208): a left-hand tab column, a settings pane of
// pages, and the row builders the pages are made of. A menu owns one menu_rows and one menu_tab_kit and registers a
// tab with one call:
//
//     m_tabs->add_tab("Animation", [this](cc::panel* page) { build_animation(page); });
//
// The kit adds the tab's button, the page panel and runs the builder with the row cursor at the page's top. Any number
// of tabs fits: the column shows a window of them that follows the active tab (small ^ / v marks at the edge when
// more are out of sight), and a page taller than the pane scrolls in whole rows.
namespace hb::client
{
	// Hide or grey a control without leaving it a stale click: CControls stops updating a hidden or disabled control,
	// but the collection still fires a button whose last update saw a click, so one idle update clears it first
	void quiesce_control(cc::control& c);
	void show_control(cc::control& c, bool visible);
	void enable_control(cc::control& c, bool enabled);

	// A kit small button drawn at the control, lit while highlighted or when lit() says so
	cc::render_handler kit_button_handler(const panel_kit& kit, std::function<std::string()> text,
		std::function<bool()> lit, const float* alpha);

	// Where a page's rows sit (dialog-relative)
	struct menu_layout
	{
		int head_x = 0;
		int head_w = 0;
		int label_x = 0;
		int ctl_x = 0;
		int ctl_w = 0;
		int first_row_y = 0;   // a row's y is its text's cap middle; controls sit 8 px above it
		int row_h = 19;
		int head_h = 16;
		int list_rows = 8;     // a dropdown's visible rows
	};

	// Row builders on a page at the row cursor (dialog-relative cap middle); each advances it
	class menu_rows
	{
	public:
		menu_rows(const panel_kit& kit, const menu_layout& layout, const float* alpha);

		void begin_page() { m_row_y = m_layout.first_row_y; }
		int row_y() const { return m_row_y; }
		void skip_row() { m_row_y += m_layout.row_h; }
		int content_bottom() const { return m_row_y - m_layout.row_h + 8; }   // of the last row, for the scroll range
		int next_id() { return m_next_id++; }
		const menu_layout& layout() const { return m_layout; }

		void add_heading(cc::panel* page, const char* text);
		cc::label* add_label(cc::panel* page, const char* text);
		cc::check_box* add_check(cc::panel* page, const char* text, std::function<void(bool)> on_change);
		cc::dropdown* add_dropdown(cc::panel* page, const char* text, std::function<void(int)> on_change);
		void add_info(cc::panel* page, const char* text, std::function<std::string()> value);
		// A kit small button on the current row at x (dialog-relative); the caller advances with skip_row()
		cc::button* add_button(cc::panel* page, int x, int w, std::string text);

		// A row's label greys with its control; the last label added, for a row's tooltip
		void link(cc::label* label, cc::control* control) { m_label_links.emplace_back(label, control); }
		cc::label* last_label() const { return m_label_links.empty() ? nullptr : m_label_links.back().first; }
		// A box mirroring a setting: the getter is re-read by sync_checks()
		void track(cc::check_box* box, std::function<bool()> get) { m_checks.emplace_back(box, std::move(get)); }

		void sync_checks();
		void sync_labels();
		bool any_list_open() const;
		void close_lists();

	private:
		const panel_kit& m_kit;
		menu_layout m_layout;
		const float* m_alpha;
		int m_row_y = 0;
		int m_next_id = 100;
		std::vector<std::pair<cc::label*, cc::control*>> m_label_links;
		std::vector<cc::dropdown*> m_lists;
		std::vector<std::pair<cc::check_box*, std::function<bool()>>> m_checks;
	};

	// The tab column and the pane's pages
	class menu_tab_kit
	{
	public:
		struct geometry
		{
			kit_rect column;      // the tab column's field
			kit_rect pane;        // the settings pane's field
			int dialog_w = 0;
			int dialog_h = 0;
			int tab_x = 0;        // the first tab's button
			int tab_y = 0;
			int tab_w = 0;
			int tab_h = 0;
			int tab_step = 0;
			int tab_bottom = 0;   // tabs end above this y; more tabs than fit scroll as a window
		};

		// parent: the panel the column, pages and scrollbar are made in (the dialog's, at its position)
		menu_tab_kit(const panel_kit& kit, menu_rows& rows, cc::panel* parent, const geometry& geo, const float* alpha);

		// Register a tab: its button, a page, and the page's rows built by build (the row cursor starts at the top).
		// Returns its index, or -1 (nothing added) when called after finish()
		int add_tab(std::string name, const std::function<void(cc::panel*)>& build);
		// After the last add_tab: the pane's scrollbar goes over the pages
		void finish();

		int active() const { return m_active; }
		int count() const { return static_cast<int>(m_tabs.size()); }
		void set_active(int index);

		// Per frame, before the collection updates: tab window, the active page, its rows in or out of the pane
		void layout();
		// After the collection updates: the scrollbar thumb being dragged (mouse_y is the controls input's)
		void handle_drag(int mouse_y);
		// A wheel notch (+1 up, -1 down): scrolls a page that does not fit over the pane, steps the tabs over the column
		void handle_wheel(int notches);

		// The column's and the pane's fields, in the dialog's on_draw
		void draw_fields(const kit_dialog& frame) const;

	private:
		struct tab_entry
		{
			cc::button* button = nullptr;
			cc::panel* page = nullptr;
			int content_bottom = 0;   // dialog-relative bottom of the last row
			int scroll = 0;           // px, a multiple of the row height
		};
		int max_scroll_of(const tab_entry& t) const;   // px, whole rows; 0 when the page fits
		int visible_slots() const;

		const panel_kit& m_kit;
		menu_rows& m_rows;
		cc::panel* m_parent;
		geometry m_geo;
		const float* m_alpha;
		cc::panel* m_pane_area = nullptr;   // the settings pane, for the wheel
		cc::panel* m_tab_area = nullptr;    // the tab column, for the wheel (and the overflow marks)
		cc::button* m_scrollbar = nullptr;
		std::vector<tab_entry> m_tabs;
		int m_active = 0;
		int m_first_tab = 0;   // the first tab of the visible window
		int m_next_id = 100000;
	};
}
