// hud_kit.h: The HUD action bar drawn from the staged HUD kit (presentation only)
//
// From the asset archives: the HD pictures user_interface/hud/<name>.png (each drawn at its logical size), the
// gauges sheet user_interface/hud/gauges.png and, in general/config/user_interface.json, its "hud/gauges" sheet
// (frame sizes, gauge offsets) and "hud_layout" (the bar-relative layout); all packed into one CPU sheet at load
// (kit_atlas). Spec: .claude/design/plans/hud-kit-runtime.md.
//
// All positions, sizes and gauge math are in game pixels (UI units), and each HD frame is drawn scaled into
// its game-pixel rect at every scale, 1x included (HH-0100), nearest on whole window pixels (kit_art, d-105). The layout is for an 800-wide bar. Only the
// background and the EXP fill over its top trim take a span and stretch across it (a widescreen window,
// stretch); every other draw keeps its native size at x (its control group's origin: 0 at 800 wide, moved
// with its end of the bar) plus the bar-relative layout x, and at top (the bar's top) plus the layout y (HH-0126).
// Gauge rule (user, 2026-11-24, "A, hard cut"): trough, then the fill clipped to value / max with a straight
// edge, then the trough's caps over the fill's ends. HP, MP, SP and EXP are anchored left and deplete to the
// left; hunger is anchored at the bottom. Hit-testing, tooltips and values stay with DialogBox_HudPanel.

#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace hb::shared::render
{
	class IRenderer;
}

namespace hb::client
{
	namespace hud_tube
	{
		enum type : uint8_t
		{
			hp,
			mp
		};
	}

	namespace hud_combat
	{
		enum type : uint8_t
		{
			peace,
			attack,
			safe_attack
		};
	}

	struct hud_rect
	{
		int x = 0, y = 0, w = 0, h = 0;
	};

	class hud_kit
	{
	public:
		hud_kit();
		~hud_kit();

		/// <summary>Loads the HUD from the asset archives; returns false (and stays empty), logged, on a missing or bad config
		/// or picture.</summary>
		/// <tags>action bar, asset archive</tags>
		/// <remarks>The renderer must outlive the kit.</remarks>
		bool load(hb::shared::render::IRenderer& renderer);
		bool is_loaded() const { return m_data != nullptr; }

		/// <summary>Draws the background stretched over left..left + width, top..top + height.</summary>
		void bar(float left, float top, float width, float height) const;
		/// <summary>Draws the EXP fill over the bar's top trim, stretched with it over left..left + width; value is clamped to 0..max, and max &lt;= 0 draws an empty gauge (as do the other gauges).</summary>
		/// <tags>exp gauge</tags>
		void exp(float left, int top, float width, uint64_t value, uint64_t max) const;
		void message_frame(int x, int top) const;
		void tube(hud_tube::type which, int x, int top, int value, int max) const;
		void stamina(int x, int top, int value, int max) const;
		/// <summary>Where tube and stamina draw their full fill (the gauge's interior, for centring its value); empty when the kit is not loaded.</summary>
		hud_rect tube_fill_rect(hud_tube::type which, int x, int top) const;
		hud_rect stamina_fill_rect(int x, int top) const;
		void hunger(int x, int top, int value, int max) const;
		/// <summary>Draws the socket, the orb for the mode (peace has its own hover orb) and the hover ring.</summary>
		/// <tags>combat mode orb</tags>
		void combat(int x, int top, hud_combat::type mode, bool hover) const;
		/// <summary>Draws the super-attack orb over the combat orb, additive at 0.7; drawn while ALT is held.</summary>
		/// <tags>super attack</tags>
		void super_orb(int x, int top) const;
		void crusade(int x, int top, bool aresden, bool hover) const;
		/// <summary>Draws the six menu buttons in layout order; hovered is the index drawn in its hover state, -1 for none.</summary>
		void menu(int x, int top, int hovered) const;

	private:
		struct kit_data;   // the atlas, the parts and the layout (hud_kit.cpp)

		std::unique_ptr<kit_data> m_data;   // null until a load succeeds
	};
}
