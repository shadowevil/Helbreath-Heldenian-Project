#pragma once
#include "control_collection.h"
#include "panel_kit.h"
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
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
	/// <summary>Gives a control one idle update (mouse far off screen) so a pending click is cleared.</summary>
	/// <remarks>CControls stops updating a hidden or disabled control, but the collection still fires a button
	/// whose last update saw a click; show_control and enable_control call this before hiding or greying.</remarks>
	/// <tags>controls, hidden, disabled, stale click</tags>
	void quiesce_control(cc::control& c);
	/// <summary>Shows or hides a control, quiescing it first when it is being hidden.</summary>
	void show_control(cc::control& c, bool visible);
	/// <summary>Enables or greys a control, quiescing it first when it is being disabled.</summary>
	void enable_control(cc::control& c, bool enabled);

	/// <summary>Returns a render handler that draws a kit small button at the control.</summary>
	/// <remarks>The button is lit while the control is highlighted or when lit() returns true.</remarks>
	cc::render_handler kit_button_handler(const panel_kit& kit, std::function<std::string()> text,
		std::function<bool()> lit, const float* alpha);

	/// <summary>Where a page's rows sit, in dialog-relative pixels.</summary>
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

	/// <summary>Row builders for a page. Each adds its controls at the row cursor (dialog-relative cap middle) and advances it.</summary>
	/// <tags>settings menu, rows, tabs</tags>
	class menu_rows
	{
	public:
		menu_rows(const panel_kit& kit, const menu_layout& layout, const float* alpha);

		void begin_page() { m_row_y = m_layout.first_row_y; }
		int row_y() const { return m_row_y; }
		void skip_row(int extra = 0) { m_row_y += m_layout.row_h + extra; }
		int content_bottom() const { return m_row_y - m_layout.row_h + 8; }   // of the last row, for the scroll range
		int next_id() { return m_next_id++; }
		const menu_layout& layout() const { return m_layout; }

		/// <summary>Adds a small heading at the left with a groove rule running from its text to the row's end.</summary>
		void add_heading(cc::panel* page, std::string_view text);
		// A check box's rows about a row's y: its label sits on the same ones
		static constexpr int check_top = -7;
		static constexpr int check_h = 13;

		/// <summary>Adds a row's label, h high from top about the row's y: the rows its control is on.</summary>
		cc::label* add_label(cc::panel* page, std::string_view text, int top = -8, int h = 16);
		cc::check_box* add_check(cc::panel* page, std::string_view text, std::function<void(bool)> on_change);
		cc::dropdown* add_dropdown(cc::panel* page, std::string_view text, std::function<void(int)> on_change);
		void add_info(cc::panel* page, std::string_view text, std::function<std::string()> value);
		/// <summary>As add_info, with the value centred in a field of width w whose left edge is at x (dialog-relative), to line up with a page's right-aligned controls.</summary>
		void add_info_centered(cc::panel* page, std::string_view text, std::function<std::string()> value, int x, int w);
		/// <summary>Adds a kit small button on the current row at x (dialog-relative). The caller advances with skip_row().</summary>
		cc::button* add_button(cc::panel* page, int x, kit_point size, std::string text);

		/// <summary>Ties a row's label to its control so the label greys with it (see sync_labels). last_label() returns the most recent label, for a row's tooltip.</summary>
		void link(cc::label* label, cc::control* control) { m_label_links.emplace_back(label, control); }
		cc::label* last_label() const { return m_label_links.empty() ? nullptr : m_label_links.back().first; }
		/// <summary>Registers a box that mirrors a setting; sync_checks() re-reads the getter.</summary>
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

	/// <summary>The tab column and the settings pane's pages of a tab menu.</summary>
	/// <tags>settings menu, tabs, scrolling</tags>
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

		/// <param name="parent">The panel the column, pages and scrollbar are made in (the dialog's, at its position).</param>
		menu_tab_kit(const panel_kit& kit, menu_rows& rows, cc::panel* parent, const geometry& geo, const float* alpha);

		/// <summary>Registers a tab: its button, a page, and the page's rows built by build (the row cursor starts at the top).</summary>
		/// <returns>The tab's index, or -1 (nothing added) when called after finish().</returns>
		int add_tab(std::string name, const std::function<void(cc::panel*)>& build);
		/// <summary>Adds the pane's scrollbar over the pages, plus small ^ / v marks in the column for tabs out of sight. Call once, after the last add_tab.</summary>
		void finish();

		int active() const { return m_active; }
		int count() const { return static_cast<int>(m_tabs.size()); }
		void set_active(int index);

		/// <summary>Per frame, before the collection updates: scrolls the tab window to follow the active tab, shows only the active page, and shows or hides its rows by whether they fit wholly in the pane.</summary>
		void layout();
		/// <summary>Moves the scrollbar thumb while it is dragged. Call after the collection updates; mouse_y is the controls input's.</summary>
		void handle_drag(int mouse_y);
		/// <summary>Handles a wheel notch (+1 up, -1 down): over the pane it scrolls a page that does not fit by wheel_rows rows, over the column it steps the tabs.</summary>
		void handle_wheel(int notches);
		/// <summary>Rows a wheel notch scrolls: the list dialogs' step (Online List, Chat History: a 120 notch / 30).</summary>
		static constexpr int wheel_rows = 4;

		/// <summary>Draws the column's and the pane's fields; call from the dialog's on_draw.</summary>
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
