#pragma once

#include "dialog_box_ids.h"
#include "common_types.h"
#include "panel_kit.h"
#include "dialog_text_styles.h"
#include "game_geometry.h"
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Simple rect for dialog-relative hit-testing
struct ui_rect { int x, y, w, h; };

// Plain panel-kit frame styles that replace the old Game1-4 sprite backgrounds (IDialogBox::draw_kit_background)
namespace kit_frame
{
	enum type : uint8_t
	{
		gold_box,  // small message / query boxes: cloth, light wood border, gold corners (Game1 f2, Game2 f5 / f6)
		rivet_box  // silver-ball corners (Game2 f2, Game4 f1 / f2)
	};
}

// The tall 258x339 dialogs' frames (IDialogBox::draw_tall_frame): Game2 frame 0 (stone corners) or frame 2
// (silver-ball corners), both with a sunken list panel
namespace tall_frame
{
	enum type : uint8_t
	{
		stone,
		rivet
	};
}

// A tall frame's list panel: the original frames' full width, or narrowed for a dialog with a scrollbar
namespace tall_panel
{
	enum type : uint8_t
	{
		full,
		scrollbar
	};
}

// The stat table's value boxes (IDialogBox::draw_stat_value)
namespace stat_box
{
	enum type : uint8_t
	{
		points,    // points left, above the rows
		current,   // a row's current value
		next       // a row's value with the pending change
	};
}

// Kit layout shared by the converted dialogs, dialog-relative (HH-0066)
namespace kit_layout
{
	constexpr hb::shared::render::Color title_fill = hb::client::dialog_text::heading_color;   // the baked sprite titles' red
	constexpr hb::client::kit_point tall_size{258, 339};
	// The tall dialogs' list panel at the original frames' width (x 16 to 241)
	constexpr hb::client::kit_rect tall_panel{16, 31, 225, 288};
	// The panel of a tall dialog with a scrollbar: 220 wide so the groove sits beside it (the originals ran the
	// panel under their track overlay)
	constexpr hb::client::kit_rect tall_scroll_panel{16, 31, 220, 288};
	// The scroll groove: the thumb's top at 30 + 274 * pos, where the sprite thumb drew (frame 7, pivot -6,-5, at
	// x 242, y 35 + pointer_loc), so the dialogs' 274 px drag maths keeps it under the cursor
	constexpr hb::client::kit_rect tall_track{236, 30, 15, 274 + 15};
	// The notice box (Game4 frame 2: noticement, warning message and the connection / query overlays)
	constexpr hb::client::kit_point notice_size{315, 171};
	constexpr hb::client::kit_rect notice_panel{16, 18, 284, 134};
	// The crusade map dialogs: the sunken status bar under the title, and the map
	constexpr hb::client::kit_rect crusade_status{15, 34, 281, 21};
	constexpr hb::client::kit_rect crusade_map{15, 60, 279, 280};
	// The wood border every kit frame draws inside its edge (panel_kit.json's thickness)
	constexpr int frame_border = 6;
	// The change-password box (Game4 frame 0's size; the overlay centres it)
	constexpr hb::client::kit_point change_password_size{334, 256};
}

/// <summary>The kit part names a kit_frame style stands for (for a kit_dialog a dialog or screen builds
/// itself).</summary>
/// <tags>panel kit, frame style, dialog frame</tags>
const hb::client::panel_style& kit_frame_style(kit_frame::type style);
/// <summary>The notice box as a plain kit frame (the original's ruined city is dropped, user ruling;
/// HH-0066) with its sunken panel at (x, y).</summary>
/// <tags>panel kit, notice box, dialog frame</tags>
/// <remarks>A non-empty title is drawn over the panel as the kit title (no flourishes), its ink middle title_y px
/// below the frame top (HH-0077). alpha defaults to opaque (front-end notices); in-game callers pass the setting's.</remarks>
void draw_kit_notice_frame(const hb::client::panel_kit& kit, int x, int y, std::string_view title = {}, int title_y = 0, float alpha = 1.0f);

class CGame;
class CPlayer;
class DialogBoxManager;
namespace hb { namespace net { struct packet_base; } }

// Result of on_press - determines how the click is handled
enum class PressResult
{
	Normal = 0,        // Normal click, allow dialog dragging
	ItemSelected = 1,  // Item/equipment selected, dialog handles CursorTarget
	ScrollClaimed = -1 // Scroll/slider region claimed, prevent dragging
};

class IDialogBox
{
public:
	IDialogBox(DialogBoxId::Type id, CGame* game);
	virtual ~IDialogBox() = default;

	/// <summary>Draws the dialog: on_draw under the dialog's own clip scope (d-082). The clip in force when it is called
	/// is the dialog's frame clip; a frame helper narrows it to the content area (clip_content), and the frame clip is
	/// set back exactly after on_draw, so no clip leaks to the next dialog.</summary>
	/// <tags>scissor, clip rect, content area, dialog draw</tags>
	/// <remarks>The dialog manager calls this, never on_draw. In Debug a dialog that leaves a clip other than the one
	/// the framework set is logged once.</remarks>
	void draw_scoped();

	/// <summary>Draws the hint on_draw collected, when this dialog is the one under the mouse: the full text of the line
	/// under the mouse that did not fit, and the lines added with add_hint_line.</summary>
	/// <tags>tooltip, text overflow, mouse</tags>
	/// <remarks>The dialog manager calls this after every dialog has drawn, so no dialog covers the hint.</remarks>
	void draw_hint() const;

	// No mouse params: handlers read the cursor from hb::shared::input
	virtual void on_draw() = 0;
	virtual bool on_click() = 0;

	virtual void on_update() {}  // Called once per frame for enabled dialogs
	virtual bool on_double_click() { return false; }

	/// <summary>Called on mouse button down within the dialog's bounds; the result decides whether the press may
	/// start a drag.</summary>
	/// <tags>mouse press, dialog drag, item selection</tags>
	virtual PressResult on_press() { return PressResult::Normal; }

	virtual bool on_item_drop() { return false; }  // Item dropped on dialog
	virtual bool on_enable(int type, int64_t v1, int v2, std::string_view string) { return true; }
	virtual bool on_disable() { return true; }

	virtual bool is_draggable() const { return true; }
	virtual bool cancels_text_input_on_enable() const { return true; }
	/// <summary>False while the dialog draws nothing: the manager then skips it for every mouse hit-test, so
	/// its area behaves as world (click, double-click, press, right-click, drop).</summary>
	/// <tags>hit-testing, mouse, click-through</tags>
	virtual bool is_hit_testable() const { return true; }

	void set_manager(DialogBoxManager& mgr) { m_manager = &mgr; }

	DialogBoxId::Type get_id() const { return m_id; }
	bool is_enabled() const { return m_enabled; }
	void set_enabled(bool enabled);

	short m_x = 0, m_y = 0;
	short m_size_x = 0, m_size_y = 0;
	bool m_is_scroll_selected = false;
	bool m_can_close_on_right_click = true;

protected:
	/// <summary>Returns true when the mouse cursor is inside the rect, given relative to the dialog's position.</summary>
	/// <tags>mouse, hit-testing</tags>
	bool mouse_in(const ui_rect& r) const;

	/// <summary>Clips the rest of on_draw to the content area r (relative to the frame drawn at x, y; the inset the
	/// frame drew), intersected with the frame clip (d-082).</summary>
	/// <tags>scissor, clip rect, content area</tags>
	/// <remarks>Called by the frame helpers after the frame, title and inset; draw_scoped() restores the frame clip. A
	/// part that belongs outside the area draws inside a frame_layer.</remarks>
	void clip_content(int x, int y, const hb::client::kit_rect& r);
	/// <summary>clip_content to a size kit frame's inside (the frame without its wood border): the content area of a frame
	/// with no inset, or with several.</summary>
	/// <tags>scissor, clip rect, content area, dialog frame</tags>
	void clip_frame(int x, int y, const hb::client::kit_point& size);

	/// <summary>While alive, draws go under the dialog's frame clip instead of its content clip: for frame parts
	/// outside the content area (the tall dialogs' scrollbar beside the panel, an open list). The content clip is
	/// set back when it ends.</summary>
	/// <tags>scissor, clip rect, frame layer</tags>
	/// <remarks>The layer owns the clip while it lives: a clip_content call inside it lasts only until it ends.</remarks>
	class frame_layer
	{
	public:
		explicit frame_layer(IDialogBox& dialog);
		~frame_layer();
		frame_layer(const frame_layer&) = delete;
		frame_layer& operator=(const frame_layer&) = delete;

	private:
		IDialogBox& m_dialog;
		hb::shared::geometry::GameRectangle m_content;    // the renderer's clip when the layer began
		hb::shared::geometry::GameRectangle m_expected;   // the framework's expected clip when the layer began
	};

	void draw_new_dialog_box(char type, int sX, int sY, int frame, bool is_no_color_key = false, bool is_trans = false);
	/// <summary>Draws a kit text button; is_trans defaults to the dialog transparency setting (the face only, the label stays opaque).</summary>
	/// <tags>text button, transparency setting</tags>
	void draw_text_button(int sX, int sY, int frame, bool is_trans = hb::client::dialog_transparent());
	/// <summary>Draws a plain panel-kit frame of w x h at (x, y) at the dialog transparency setting's opacity (0.25 when on).
	/// Clips the rest of on_draw to the frame's inside.</summary>
	/// <tags>panel kit, dialog frame, transparency, scissor</tags>
	void draw_kit_background(kit_frame::type style, int x, int y, int w, int h);
	/// <summary>Draws a tall 258x339 kit frame with its title and sunken list panel. title_frame names the title by
	/// the old Text sprite strip's frame number (-1 none; 11 Item for Sale, 10 Repair Item, 21 Items In
	/// Storage, 1 Skills, 4 Quest, 3 Party Menu, 18 Cityhall Menu, 19 Guild Menu, 2 Level up
	/// Setting, 5 Item Upgrade).</summary>
	/// <tags>panel kit, tall dialog, dialog title, list panel</tags>
	void draw_tall_frame(tall_frame::type style, int x, int y, int title_frame = -1,
		tall_panel::type panel = tall_panel::full);
	/// <summary>Draws the crusade map dialogs' frame (commander, constructor, soldier): a plain gold-cornered kit
	/// frame with the sunken status bar, the title named by the old Text strip's frame number (15 Commander Menu,
	/// 16 Constructor Menu, 17 Soldier Menu), at the dialog transparency setting's opacity. Clips the rest of
	/// on_draw to the frame's inside.</summary>
	/// <tags>crusade, commander, panel kit, dialog frame, scissor</tags>
	void draw_crusade_frame(int title_frame, int x, int y);
	/// <summary>Draws a crusade dialog's status line at (x, y + text_y), centred in the dialog and clipped to the status
	/// bar. A line wider than the bar is drawn without its leading words (up to ": ").</summary>
	/// <tags>crusade, status bar, scissor, text overflow</tags>
	void put_crusade_status(int x, int y, int text_y, std::string_view text, std::string_view compact_text = {});
	/// <summary>Draws a hint in the default font beside the mouse, offset_y px below it; it may reach past the content
	/// area.</summary>
	/// <tags>tooltip, mouse, frame layer</tags>
	void draw_mouse_hint(std::string_view text, int offset_y = 35);
	/// <summary>Draws the notice box frame (draw_kit_notice_frame) at the dialog transparency setting's opacity and clips the rest of on_draw to its panel.</summary>
	/// <tags>panel kit, notice box, content area, scissor</tags>
	void draw_notice_frame(int x, int y, std::string_view title, int title_y);
	/// <summary>Draws the level-up and majestic dialogs' stat table on a tall frame at (x, y): the unlit +/-
	/// buttons at (195, 127 + 19 * row) (the old Game4 frame 4, HH-0094). The value boxes are drawn with their
	/// values by draw_stat_value.</summary>
	/// <tags>level up, majestic, stat table, plus minus buttons</tags>
	void draw_stat_table(int x, int y);
	/// <summary>Draws one stat-table value: its sunken box (the old frame 4's, one px above text_y) and the text
	/// in the default font. A value too long for the box widens it, never past the neighbours. The dialog is at
	/// (x, y) and text_y is relative to it.</summary>
	/// <tags>level up, majestic, stat table, value box</tags>
	void draw_stat_value(int x, int y, stat_box::type box, int text_y, std::string_view text,
		hb::client::dialog_text::role::type role);
	/// <summary>Draws a tall dialog's scrollbar at the original 274 px thumb travel: the kit groove and thumb at
	/// pos (0..1, clamped).</summary>
	/// <tags>scrollbar, tall dialog, panel kit</tags>
	void draw_tall_scrollbar(int x, int y, float pos);
	void put_string(int iX, int iY, std::string_view string, const hb::shared::render::Color& color);
	void put_aligned_string(int x1, int x2, int iY, std::string_view string, const hb::shared::render::Color& color);
	/// <summary>The same in a named dialog text style (colour and drop shadow, dialog_text_styles.h, d-046).</summary>
	/// <tags>dialog text, text style, drop shadow</tags>
	void put_string(int iX, int iY, std::string_view string, hb::client::dialog_text::role::type role);
	void put_aligned_string(int x1, int x2, int iY, std::string_view string, hb::client::dialog_text::role::type role = hb::client::dialog_text::role::value);
	/// <summary>Draws text in a special colour (an item's rarity name) with the drop shadow: pass
	/// TextStyle::with_drop_shadow(colour).</summary>
	/// <tags>dialog text, text style, drop shadow, item rarity</tags>
	void put_string(int iX, int iY, std::string_view string, const hb::shared::text::TextStyle& style);
	void put_aligned_string(int x1, int x2, int iY, std::string_view string, const hb::shared::text::TextStyle& style);
	/// <summary>Draws text and tail as one left-aligned line. A line the clip in force does not show whole, also at a
	/// scaled UI, has text shortened with "..." and tail kept.</summary>
	/// <tags>dialog text, text overflow, ellipsis, ui scale</tags>
	void put_string_keep_tail(int iX, int iY, std::string_view text, std::string_view tail, hb::client::dialog_text::role::type role);
	/// <summary>Draws text left-aligned in x1..x2, its ink's top at iY; a line wider than the visible part of the box is
	/// shortened with "..." (the full line is the hint under the mouse).</summary>
	/// <tags>dialog text, text overflow, ellipsis, left aligned</tags>
	void put_left_string(int x1, int x2, int iY, std::string_view string, const hb::shared::text::TextStyle& style);
	/// <summary>Returns true when put_aligned_string shows the whole line between x1 and x2.</summary>
	/// <tags>dialog text, text overflow, text measurement</tags>
	bool shows_whole_line(int x1, int x2, std::string_view string) const;
	/// <summary>Adds a line to the hint this draw shows beside the mouse; an empty line is a blank row.</summary>
	/// <tags>tooltip, text overflow</tags>
	void add_hint_line(std::string_view line);
	/// <summary>Draws a hint this dialog lays out itself (colours, icons, columns) in place of the hint lines, and returns
	/// whether it drew one. draw_hint calls it under the same rule as the lines: only when this dialog is under the mouse,
	/// the mouse is ours and carries nothing.</summary>
	/// <tags>tooltip, custom hint, mouse</tags>
	virtual bool draw_custom_hint() const { return false; }
	/// <summary>Returns, cheaply, whether this draw collected a custom hint for draw_custom_hint (checked before the mouse
	/// rule).</summary>
	/// <tags>tooltip, custom hint</tags>
	virtual bool has_custom_hint() const { return false; }
	/// <summary>Returns where a w x h hint box goes: below the mouse, above it when it would pass the bottom edge, kept
	/// inside the window's edges (as the hint lines' box).</summary>
	/// <tags>tooltip, mouse, window edges</tags>
	hb::client::kit_point hint_position(int w, int h) const;
	/// <summary>Draws text centred between x1 and x2, word-wrapped onto rows line_step px apart (the dialogs' 15 px
	/// rows) when it is wider than the box (the part of it the clip in force shows, as put_aligned_string's).</summary>
	/// <tags>dialog text, word wrap, text style</tags>
	/// <remarks>Text of spaces alone draws nothing.</remarks>
	/// <returns>The y of the row after the last line drawn (iY when nothing is drawn).</returns>
	int put_wrapped_string(int x1, int x2, int iY, std::string_view string,
		hb::client::dialog_text::role::type role = hb::client::dialog_text::role::value, int line_step = 15);
	/// <summary>The same in a special colour's style.</summary>
	/// <tags>dialog text, word wrap, item rarity</tags>
	int put_wrapped_string(int x1, int x2, int iY, std::string_view string, const hb::shared::text::TextStyle& style,
		int line_step = 15);
	/// <summary>Draws text from iX, word-wrapped onto left-aligned rows line_step px apart when it is wider than the
	/// clip in force shows from there.</summary>
	/// <tags>dialog text, word wrap, left aligned</tags>
	/// <returns>The y of the row after the last line drawn (iY when nothing is drawn).</returns>
	int put_left_wrapped_string(int iX, int iY, std::string_view string, hb::client::dialog_text::role::type role,
		int line_step = 15);
	/// <summary>Draws text from iX with its last row at iY: text wider than the clip in force shows from there is
	/// word-wrapped and its earlier rows go above, for a line with no free row below it. The first row never starts
	/// above the clip.</summary>
	/// <tags>dialog text, word wrap, item name</tags>
	void put_string_up(int iX, int iY, std::string_view string, const hb::shared::text::TextStyle& style,
		int line_step = 13);
	/// <summary>The same, each row centred between x1 and x2.</summary>
	/// <tags>dialog text, word wrap, item name</tags>
	void put_aligned_string_up(int x1, int x2, int iY, std::string_view string, const hb::shared::text::TextStyle& style,
		int line_step = 13);

	/// <summary>A list of text lines (the Text dialog's, NPC talk's) as the rows a dialog shows: a line wider than the
	/// box is word-wrapped onto several, and the dialog counts and scrolls by these rows.</summary>
	/// <tags>dialog text, word wrap, scroll range, message list</tags>
	class wrapped_lines
	{
	public:
		/// <summary>Wraps lines to width px. Cheap while neither has changed, so it is called on every draw: the lists are
		/// filled from many places, also after the dialog opened.</summary>
		/// <tags>dialog text, word wrap, cache</tags>
		/// <remarks>The empty lines after the last text count as no rows. A line that starts with one of markers (the
		/// colour markers) passes it on to each of its rows; the marker takes no room.</remarks>
		void update(std::span<const std::string> lines, int width, std::string_view markers = {});
		/// <summary>Returns how many rows there are.</summary>
		/// <tags>dialog text, scroll range</tags>
		int count() const { return static_cast<int>(m_rows.size()); }
		/// <summary>Returns a row's text, "" past the ends.</summary>
		/// <tags>dialog text, bounds check</tags>
		std::string_view row(int index) const;

	private:
		std::vector<std::string> m_lines;   // the lines m_rows was made from
		std::vector<std::string> m_rows;
		int m_width = -1;
		float m_ui_scale = 1.0f;   // text's drawn width depends on it
	};

	/// <summary>Returns the part of x1..x2 a line's measured width may cover under the clip in force, as (left, right):
	/// short of the clip's right edge by the ink overhang (shadow, rounding). right &lt;= left when none does.</summary>
	/// <tags>scissor, clip rect, dialog text</tags>
	std::pair<int, int> visible_span(int x1, int x2) const;
	void add_event_list(std::string_view txt, char color = 0, bool dup_allow = true);
	bool send_game_packet_impl(const hb::net::packet_base& pkt, size_t size, bool encrypt = true);

	template<typename PacketT>
	bool send_game_packet(const PacketT& pkt, bool encrypt = true)
	{
		return send_game_packet_impl(pkt, sizeof(PacketT), encrypt);
	}
	void set_default_rect(short sX, short sY, short size_x, short size_y);

	void enable_dialog_box(DialogBoxId::Type id, int type = 0, int64_t v1 = 0, int v2 = 0, std::string_view string = {});
	void disable_dialog_box(DialogBoxId::Type id);
	void disable_this_dialog();

	IDialogBox* get_dialog_box(DialogBoxId::Type id);
	template<typename T>
	T* get_dialog_box_as(DialogBoxId::Type id) { return static_cast<T*>(get_dialog_box(id)); }

	CPlayer& player() const;
	DialogBoxManager& manager() const { return *m_manager; }

	// Direct access to game - use m_game->member for all game state
	CGame* m_game;
	DialogBoxId::Type m_id;

private:
	/// <summary>The one path every put_aligned_string takes: centred in x1..x2 while the clip shows the whole line there,
	/// even past the box; else centred in the part of x1..x2 the clip shows; else, wider than that too, drawn from its
	/// left edge and shortened with "..." (the full line is the hint under the mouse).</summary>
	/// <tags>dialog text, clip rect, text overflow, ellipsis</tags>
	void draw_aligned(int x1, int x2, int iY, std::string_view string, const hb::shared::text::TextStyle& style);
	/// <summary>The one path every put_string takes: text and tail from iX; a line past the clip's right edge has text
	/// shortened with "..." (the full line is the hint under the mouse).</summary>
	/// <tags>dialog text, clip rect, text overflow, ellipsis</tags>
	void draw_left(int iX, int iY, std::string_view text, std::string_view tail, const hb::shared::text::TextStyle& style);
	void clear_hint();
	/// <summary>Notes a row drawn at x, y, w wide: when the mouse is on it and the clip shows it there, its hint (empty when
	/// the row is whole) is the row's. A row lower than the one noted before wins, so rows closer together than a row's
	/// height split at the caller's own line pitch.</summary>
	/// <tags>tooltip, text overflow, mouse, line pitch</tags>
	void note_row(int x, int y, int w, std::string_view hint);
	/// <summary>Sets the renderer clip and records it as the clip the framework expects after on_draw.</summary>
	/// <tags>scissor, clip rect</tags>
	void set_framework_clip(const hb::shared::geometry::GameRectangle& clip);

	DialogBoxManager* m_manager = nullptr;
	bool m_enabled = false;
	std::vector<std::string> m_hint_lines;   // add_hint_line's, filled by on_draw, shown by draw_hint
	std::string m_row_hint;                  // the row's under the mouse: its full text when it was shortened
	int m_row_hint_y = 0;
	bool m_row_noted = false;
	hb::shared::geometry::GameRectangle m_frame_clip;      // the clip draw_scoped() found and restores
	hb::shared::geometry::GameRectangle m_expected_clip;   // the clip the framework last set in this draw
#ifdef _DEBUG
	bool m_clip_leak_logged = false;
#endif
};
