// panel_kit.h: Dialog panels and text buttons composed at runtime from the staged panel kit
//
// From the asset archives: general/config/panel_kit.json (frames by name, each naming its user_interface picture,
// backgrounds, border and corner styles, inner pieces, flourishes, buttons and text recipes); the pictures are
// packed into one CPU sheet at load (kit_atlas). tools/panel_kit/compose.py is the reference composer: this code draws what
// it draws, with the same build order and integer layout.
//
// Classes (API: .claude/design/plans/panel-kit-runtime.md, "Client API"):
//   panel_kit    the kit: loaded once (CGame owns it), draws pieces, panels, buttons and text recipes
//   kit_button   a button: a predefined layout (button_layout::small / wide) or a custom button_style,
//                plus its text and position; draws itself and plugs into cc:: as a render handler
//   kit_dialog   a dialog frame of a predefined (dialog_size) or custom size at a position; the dialog
//                implementation adds the components (title, heading, field, inset, rule, buttons ...)
//                at positions it chooses, relative to the frame. The kit owns no dialog's layout.
// Hit-testing and hover stay with the caller (cc:: controls or the dialog's existing input code).
//
// Staging: steps 1-3 (HH-0060..0062) use only the buttons. kit_dialog, compose, the inner pieces
// (inset, raised, rules, slot rings, scrollbar, flourishes) and the title / heading / field recipes are
// deliberately in place for the dialog conversions of steps 4-7 (.claude/design/plans/panel-kit-runtime.md).

#pragma once

#include "primitive_types.h"
#include "text_renderer.h"   // text_run
#include "types.h"   // cc::render_handler

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

class CGame;

namespace hb::shared::render
{
	class IRenderer;
	class ITexture;
}

namespace cc
{
	class button;
	class check_box;
	class control;
	class dropdown;
}

namespace hb::client
{
	struct kit_point
	{
		int x = 0;
		int y = 0;
	};

	struct kit_rect
	{
		int x = 0;
		int y = 0;
		int w = 0;
		int h = 0;
	};

	/// <summary>Panel build parts by name from panel_kit.json ("" = leave that part out).</summary>
	struct panel_style
	{
		std::string background = "stone_cloth";
		std::string border = "wood_light";
		std::string corner = "stone";
	};

	namespace text_anchor
	{
		enum type : uint8_t
		{
			cap,     // x = centre of the ink, y = centre of the cap height
			lcap,    // x = left edge of the ink
			rcap,    // x = right edge of the ink
			middle   // (x, y) = centre of the ink box (titles and headings)
		};
	}

	/// <summary>Predefined button layouts, read from the JSON "buttons" block.</summary>
	namespace button_layout
	{
		enum type : uint8_t
		{
			small,   // regular_button, Tahoma label
			wide     // large_button, Liberation Serif label
		};
	}

	// The two button sizes, in UI units (the JSON's "sizes" hold the same)
	inline constexpr kit_point regular_button{74, 20};
	inline constexpr kit_point large_button{207, 28};

	/// <summary>A custom button built from kit pieces.</summary>
	/// <remarks>The frame is the 8 pieces named frame_tl, _t, _tr, _l, _r, _bl, _b, _br (corners 4x4, edges tiled
	/// between them). A w or h of 0 is taken from the text: ink width + 2 * auto_pad.</remarks>
	struct button_style
	{
		std::string face_normal = "btn_face_normal";
		std::string face_hover = "btn_face_hover";
		std::string frame = "btn_frame";
		std::string cap_left = "btn_cap_left";     // "" = no caps
		std::string cap_right = "btn_cap_right";
		int cap_inset = 2;
		std::string recipe = "small_button_label";
		int w = 0;
		int h = 20;
		int auto_pad = 12;
	};

	/// <summary>A flourish look that overrides the kit's default (black, from the JSON) for one title or heading: the mask's colour, additive or normal blend, and opacity.</summary>
	/// <remarks>An override draws no emboss.</remarks>
	struct flourish_style
	{
		hb::shared::render::Color tint;
		bool additive = false;
		float opacity = 1.0f;
	};

	/// <summary>The look of the kit-drawn form controls (cc::dropdown, cc::check_box); the defaults are the system menu mockup's (b2).</summary>
	/// <remarks>The field is the standard inset (d-037) shaded by field_darken: these controls sit in the settings
	/// pane's own inset, the nested case.</remarks>
	struct form_style
	{
		std::string field = "stone_field";
		float field_darken = 0.5f;            // the kit's darken f: the field at f brightness (0 = unshaded)
		float field_darken_disabled = 0.75f;
		float list_darken = 0.45f;            // the open list's cloth
		// The open list's drop shadow: black at distance 0 on its left, right and bottom (none above), a Gaussian
		// halo of radius shadow_blur composited shadow_passes times (user, 2026-11-25: alpha 255, blur 6, twice)
		float shadow = 1.0f;
		int shadow_blur = 6;
		int shadow_passes = 2;
		int text_x = 6;                       // value text from the field's left edge
		int mark_x = 6;                       // the current option's diamond centre from the row's left edge
		int row_text_x = 13;                  // option text from the row's left edge
		hb::shared::render::Color text{239, 222, 206};
		hb::shared::render::Color text_open{247, 247, 0};
		hb::shared::render::Color text_disabled{150, 138, 120};
		hb::shared::render::Color text_current{236, 200, 120};
		hb::shared::render::Color row_hover{120, 72, 36};
		hb::shared::render::Color mark{214, 170, 60};          // the current option's diamond, the check box's tick
		hb::shared::render::Color mark_outline{90, 60, 20};
	};

	/// <summary>Returns a kit draw's opacity under the dialog transparency setting (the sprites' 0.25 blend), else opaque.</summary>
	/// <tags>transparency setting, blend</tags>
	constexpr float dialog_alpha(bool transparent)
	{
		return transparent ? 0.25f : 1.0f;
	}

	/// <summary>Returns the in-game dialog frame opacity now: 0.25 while dialog transparency is on (F11, Ctrl+W), else opaque.</summary>
	/// <tags>transparency setting, blend, frame</tags>
	/// <remarks>The default of kit_dialog and of the in-game dialog frame helpers; front-end notices pass 1.0f instead (d-176).</remarks>
	float dialog_alpha();

	/// <summary>Returns whether dialog transparency is on (F11, Ctrl+W), for the sprite draws that take a flag rather than an alpha.</summary>
	/// <tags>transparency setting</tags>
	bool dialog_transparent();

	/// <summary>Predefined dialog frame sizes (the original dialogs' sizes); any other size is custom.</summary>
	namespace dialog_size
	{
		enum type : uint8_t
		{
			character,      // 297x376 (HH-0172)
			chat_history,   // 364x162
			sys_menu        // 331x303
		};
	}

	/// <summary>The panel kit: loaded once (CGame owns it), it draws pieces, panels, buttons and text recipes from the staged atlas.</summary>
	/// <tags>ui skin, dialog art, atlas</tags>
	class panel_kit
	{
	public:
		panel_kit();
		~panel_kit();

		/// <summary>Loads the kit from the asset archives. Returns false, logged, leaving the kit empty, on a missing or bad
		/// config or picture.</summary>
		/// <tags>ui skin, atlas, asset archive</tags>
		/// <remarks>The renderer must outlive the kit.</remarks>
		bool load(hb::shared::render::IRenderer& renderer);
		void unload();
		bool is_loaded() const { return m_data != nullptr; }

		/// <summary>Returns the style a predefined layout stands for (JSON "buttons": sizes, faces, frame, caps, label styles).</summary>
		const button_style& style_of(button_layout::type layout) const;
		static kit_point size_of(dialog_size::type size);

		// ---- Panels
		/// <summary>Draws a panel: size, then background (inset 1 px), border and corners. alpha reaches every draw.</summary>
		void compose(int x, int y, int w, int h, const panel_style& style, float alpha = 1.0f) const;

		// ---- Components, absolute coordinates (kit_dialog offsets them by its origin)
		/// <summary>Draws an inset field at absolute coordinates (kit_dialog offsets components by its origin).</summary>
		/// <tags>standard kit inset, bevel, dialog field</tags>
		/// <param name="field">Background name; "" = no fill.</param>
		/// <param name="darken">Lays px_black at alpha 1 - darken over the field.</param>
		/// <param name="tile_origin">Where the field's tile grid starts (a panel's (x + 1, y + 1) lines it up with the cloth); none = the inset's own (x + 1, y + 1).</param>
		void inset(const kit_rect& r, std::string_view field = "stone_field", float darken = 0.0f, float alpha = 1.0f,
			std::optional<kit_point> tile_origin = {}) const;
		void raised(const kit_rect& r, float alpha = 1.0f) const;
		void rule(int x, int y, int w, float alpha = 1.0f) const;
		void vrule(int x, int y, int h, float alpha = 1.0f) const;
		void slot_ring(int cx, int cy, float alpha = 1.0f) const;
		/// <summary>Draws a scrollbar with its thumb at pos (0 top .. 1 bottom).</summary>
		void scrollbar(const kit_rect& r, float pos, float alpha = 1.0f) const;
		/// <summary>Returns the scrollbar pos (clamped 0..1) that puts the thumb's centre at y: the inverse of scrollbar's thumb placement.</summary>
		/// <remarks>A dragged thumb stays under the cursor.</remarks>
		float scrollbar_pos_at(const kit_rect& r, int y) const;
		/// <summary>Draws the scrollbar's parts on their own: a groove of any size (a slider track) and the thumb centred on (cx, cy).</summary>
		void groove(const kit_rect& r, float alpha = 1.0f) const;
		void thumb(int cx, int cy, float alpha = 1.0f) const;
		/// <summary>Draws a named frame (a decor piece) at its game-pixel size, top-left at (x, y); false if the kit lacks it.</summary>
		/// <param name="tint">Multiplies the piece (a white mask takes its colour); none = as drawn in the atlas.</param>
		bool piece(std::string_view name, int x, int y, float alpha = 1.0f,
			const hb::shared::render::Color* tint = nullptr) const;
		/// <summary>Draws a flourish centred on (cx, cy) in its JSON tint and blend (or the style's); a scale of 0 or less uses the JSON scale.</summary>
		/// <tags>title decoration, blend</tags>
		void flourish(std::string_view name, int cx, int cy, bool mirror = false, float scale = 0.0f, float alpha = 1.0f,
			const flourish_style* style = nullptr) const;
		kit_point flourish_size(std::string_view name, float scale = 0.0f) const;
		/// <summary>Draws a button: tiled face (hover or normal), the 8-piece frame, optional end caps and the centred label in the style's text recipe.</summary>
		void button(const button_style& style, std::string_view text, const kit_rect& r, bool hover, float alpha = 1.0f) const;

		// ---- Form controls (the cc:: skins below draw with these)
		/// <summary>Fills a rect with a solid colour.</summary>
		void fill(const kit_rect& r, const hb::shared::render::Color& color, float alpha = 1.0f) const;
		/// <summary>Draws a diamond centred on (cx, cy): radius in the outline colour, radius - 1 filled.</summary>
		void diamond(int cx, int cy, int radius, const hb::shared::render::Color& fill,
			const hb::shared::render::Color& outline, float alpha = 1.0f) const;
		/// <summary>Draws a collapsed dropdown: the shaded field, the value at text_x, a square arrow at the right (left; down when open; dark when disabled).</summary>
		void dropdown_field(const kit_rect& r, const std::string& value, bool enabled, bool open,
			const form_style& style = {}, float alpha = 1.0f) const;
		/// <summary>Returns the part of a collapsed dropdown its value text has: from text_x to the arrow.</summary>
		kit_rect dropdown_value_rect(const kit_rect& r, bool enabled, bool open, const form_style& style = {}) const;
		/// <summary>Draws an open list's box: the soft drop shadow, the darkened cloth, the inset bevel.</summary>
		/// <remarks>The shadow is the halo of a Gaussian-blurred black box (sigma = shadow_blur) d px outside an
		/// edge, composited shadow_passes times, drawn one ring per distance on the left, right and bottom only
		/// (the reference crops the blur at the list's top edge). Each pixel lies on one ring, the corner ones at
		/// their larger distance, so the list's own area is never shaded.</remarks>
		/// <tags>dropdown, drop shadow, blur</tags>
		void list_box(const kit_rect& r, const form_style& style = {}, float alpha = 1.0f) const;
		/// <summary>Draws one line of default-font text, vertically centred in r and aligned as asked (left by default), clipped to r.</summary>
		void clipped_text(const kit_rect& r, const std::string& text, const hb::shared::render::Color& color,
			float alpha = 1.0f, hb::shared::text::Align align = hb::shared::text::Align::MiddleLeft) const;
		/// <summary>Returns true when clipped_text shows the whole text in a rect w wide.</summary>
		static bool fits_clipped(int w, std::string_view text);
		/// <summary>Draws a check box: the shaded field; checked = a raised square filled with the mark colour.</summary>
		void check_box(const kit_rect& r, bool checked, bool enabled, const form_style& style = {}, float alpha = 1.0f) const;

		// ---- Text recipes
		/// <summary>Draws text in a recipe's style and weight, with fill replacing the recipe's "fill" colour (pass the recipe's own via recipe_fill).</summary>
		/// <param name="row_h">With a row's height the capitals are centred in the row, whatever the text; y is its middle (top + row_h / 2).</param>
		void text(std::string_view recipe, std::string_view text, int x, int y, text_anchor::type anchor,
			const hb::shared::render::Color& fill, float alpha = 1.0f, int row_h = 0) const;
		/// <summary>Draws text with every draw in color (a recipe with fixed colours, such as field_label, recoloured).</summary>
		/// <tags>drop shadow, ui scale, text recipe</tags>
		/// <param name="shift">Draws a copy (a drop shadow) that far from the text, laid out at x, y and moved by whole output pixels, so it keeps the same distance at any UI scale.</param>
		void text_recolored(std::string_view recipe, std::string_view text, int x, int y, text_anchor::type anchor,
			const hb::shared::render::Color& color, float alpha = 1.0f, kit_point shift = {}, int row_h = 0) const;
		hb::shared::render::Color recipe_fill(std::string_view recipe, bool hover = false) const;
		/// <summary>Returns the ink width of text in a recipe (its weight included), for auto-sized buttons.</summary>
		int text_width(std::string_view recipe, std::string_view text) const;
		/// <summary>Returns the y of the cap-height centre (cap top to baseline) of text drawn at y with anchor.</summary>
		/// <remarks>Side flourishes centre there so they line up with the letters.</remarks>
		int cap_middle(std::string_view recipe, std::string_view text, int y, text_anchor::type anchor) const;
		/// <summary>Returns a recipe's face, pixel size and tracking (px and tracking in UI units; {} when the recipe is missing), for baking its text elsewhere.</summary>
		hb::shared::text::text_run recipe_run(std::string_view recipe) const;
		/// <summary>Returns the width, in UI units, of the glyphs drawn for text now (text_width is the 1:1 layout's), for what is placed beside it.</summary>
		/// <tags>ui scale, text width, flourish gap</tags>
		int drawn_width(std::string_view recipe, std::string_view text) const;
		/// <summary>Returns the ink box, in UI units, of text drawn now at (x, y) with anchor in a recipe placed by its drawn size.</summary>
		/// <returns>{} before the text renderer is up.</returns>
		hb::shared::text::ink_box drawn_ink(std::string_view recipe, std::string_view text, int x, int y, text_anchor::type anchor) const;
		/// <summary>Returns the gap between a field label's right edge and its value box (field_label recipe).</summary>
		int label_gap() const;

	private:
		struct kit_data;   // the atlas textures, the parsed JSON and the primitives (panel_kit.cpp)

		std::unique_ptr<kit_data> m_data;   // null until a load succeeds
	};

	/// <summary>A kit button: a predefined layout or a custom style plus its text and position. It draws itself and plugs into cc:: as a render handler.</summary>
	class kit_button
	{
	public:
		kit_button(button_layout::type layout, std::string text, kit_point position = {});
		kit_button(button_style style, std::string text, kit_point position = {});

		void set_text(std::string text) { m_text = std::move(text); }
		void set_position(kit_point position) { m_position = position; }
		const std::string& text() const { return m_text; }

		/// <summary>Returns the button's rect: the size comes from the layout, or from the text when the style leaves it 0.</summary>
		kit_rect rect(const panel_kit& kit) const;
		void draw(const panel_kit& kit, bool hover, float alpha = 1.0f) const;
		/// <summary>Draws the button at another position (a cc:: control's screen bounds, a dialog-relative point).</summary>
		void draw_at(const panel_kit& kit, kit_point position, bool hover, float alpha = 1.0f) const;

		/// <summary>Returns a cc:: render handler that draws this button at the control's screen bounds, hovered when the control is highlighted.</summary>
		/// <remarks>The kit must outlive the handler.</remarks>
		cc::render_handler render_handler(const panel_kit& kit) const;
		/// <summary>Adds a cc::button under parent (position local to it, size from rect) skinned by render_handler.</summary>
		/// <remarks>Clicks, focus, hover and tooltips then come from the control collection.</remarks>
		cc::button* add_to(cc::control& parent, int id, const panel_kit& kit) const;

	private:
		const button_style& style(const panel_kit& kit) const;

		button_layout::type m_layout = button_layout::small;
		std::optional<button_style> m_style;   // a custom style; none = the layout's, read from the kit
		std::string m_text;
		kit_point m_position;
	};

	/// <summary>Skins a cc::dropdown from the kit at the control's screen bounds and opacity: the field's render handler and the list's (rows, hover, current mark, scrollbar).</summary>
	/// <remarks>The kit must outlive the handlers.</remarks>
	void skin_dropdown(cc::dropdown& control, const panel_kit& kit, const form_style& style = {});
	/// <summary>Returns the full text of the option or value under the mouse among root's skinned dropdowns when it is
	/// shortened, else "". While a list is open that is its hot row.</summary>
	/// <tags>dropdown, text overflow, tooltip</tags>
	std::string cut_dropdown_text(const cc::control& root, const panel_kit& kit, const form_style& style = {});
	/// <summary>Skins a cc::check_box from the kit at the control's screen bounds and opacity. The kit must outlive the handler.</summary>
	void skin_check_box(cc::check_box& control, const panel_kit& kit, const form_style& style = {});

	/// <summary>A dialog frame drawn when constructed; components are placed relative to its top-left.</summary>
	/// <remarks>The dialog implementation chooses where each component goes; the kit owns no dialog's layout.</remarks>
	class kit_dialog
	{
	public:
		/// <param name="alpha">The frame's opacity; the default follows the dialog transparency setting. Text stays opaque.</param>
		kit_dialog(const panel_kit& kit, dialog_size::type size, kit_point position, float alpha = dialog_alpha(),
			const panel_style& style = {});
		kit_dialog(const panel_kit& kit, kit_point size, kit_point position, float alpha = dialog_alpha(),
			const panel_style& style = {});

		kit_point size() const { return m_size; }
		kit_point origin() const { return m_origin; }

		/// <summary>Draws a red title (title_red recipe), its ink centred on (frame centre, y).</summary>
		/// <param name="flourish">"" = none; otherwise one each side, gap px from the ink, the right one mirrored.</param>
		void title(std::string_view text, int y, const hb::shared::render::Color& fill,
			std::string_view flourish = "", int gap = 14, const flourish_style* style = nullptr) const;
		/// <summary>Draws a section heading (heading recipe) with optional flourishes as for title.</summary>
		/// <remarks>Flourishes centre on the text's cap height (cap top to baseline), not its ink box.</remarks>
		void heading(std::string_view text, int y, std::string_view flourish = "", int gap = 6,
			const flourish_style* style = nullptr) const;
		/// <summary>Draws a field: a right-aligned label (field_label gap left of the box) and the value box (inset).</summary>
		void field(std::string_view label, const kit_rect& box) const;
		void inset(const kit_rect& r, std::string_view field = "stone_field", float darken = 0.0f) const;
		void raised(const kit_rect& r) const;
		void rule(int x, int y, int w) const;
		void vrule(int x, int y, int h) const;
		void slot_ring(int cx, int cy) const;
		void scrollbar(const kit_rect& r, float pos) const;
		/// <summary>As panel_kit::scrollbar_pos_at, with r dialog-relative and screen_y on screen.</summary>
		float scrollbar_pos_at(const kit_rect& r, int screen_y) const;
		void groove(const kit_rect& r) const;
		void thumb(int cx, int cy) const;
		bool piece(std::string_view name, kit_point position) const;
		/// <summary>Returns the y of the cap-height centre of a title drawn at y, for flourishes the dialog places itself.</summary>
		int title_cap_middle(std::string_view text, int y) const;
		void flourish(std::string_view name, int cx, int cy, bool mirror = false, float scale = 0.0f,
			const flourish_style* style = nullptr) const;
		/// <summary>Draws a text area (a darkened inset) and returns the rect inside the bevel (absolute) for the caller's text.</summary>
		kit_rect text_area(const kit_rect& r, float darken = 0.8f) const;
		void button(button_layout::type layout, std::string_view text, kit_point position, bool hover) const;
		void button(const kit_button& b, bool hover) const;

	private:
		kit_rect offset(const kit_rect& r) const { return {m_origin.x + r.x, m_origin.y + r.y, r.w, r.h}; }
		kit_point tile_origin() const { return {m_origin.x + 1, m_origin.y + 1}; }   // the frame's cloth grid
		/// <summary>Draws one flourish each side of the text, gap px from the ink, the right one mirrored, centred on the cap height of the text as drawn (middle anchor) so descenders do not pull them down.</summary>
		void side_flourishes(std::string_view recipe, std::string_view text, int cx, int cy,
			std::string_view flourish, int gap, const flourish_style* style) const;

		const panel_kit& m_kit;
		kit_point m_size;
		kit_point m_origin;
		float m_alpha;
	};

	/// <summary>Draws a text button of the old Button sheet from the panel kit; not a sprite draw.</summary>
	/// <tags>button, panel kit, ui, text button</tags>
	/// <param name="sX">With sY, where the old frame was drawn.</param>
	/// <param name="frame">Picks the label, size, placement offset and hover state (button_frames.h).</param>
	/// <remarks>The frame's offset positions the wide buttons, so the drawn button is exactly the area callers hit-test.</remarks>
	void draw_text_button(CGame* game, int sX, int sY, int frame, bool is_trans = false);

	/// <summary>Draws the same button into r instead of the frame's own place and size; the label keeps the kit's size.</summary>
	/// <tags>button, panel kit, ui, text button</tags>
	void draw_text_button_in(CGame* game, int frame, const hb::client::kit_rect& r, bool is_trans = false);

	/// <summary>Draws a frame of a loaded interface sprite at (sX, sY), with its color key or without, or at 0.25 alpha when is_trans; a sprite that is not loaded draws nothing.</summary>
	/// <tags>dialog art, sprite, transparency</tags>
	void draw_new_dialog_box(CGame* game, char type, int sX, int sY, int frame, bool is_no_color_key = false, bool is_trans = false);
}
