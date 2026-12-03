// copyright_notice.h: The two copyright lines at the bottom of the front-end screens (HH-0088)
//
// The lines carry the copyright sign, so they are baked once into textures (ITextRenderer::bake_run reads
// UTF-8; draw_text reads its text as ANSI) and drawn as sprites. CGame owns the one instance
// (get_copyright_notice) and releases it before the renderer goes away; the front-end screens reach it
// through IGameScreen::draw_copyright().

#pragma once

#include "bake_debounce.h"
#include "texture.h"

#include <array>
#include <memory>

class CGame;

namespace hb::shared::render
{
	class IRenderer;
}

namespace hb::client
{
	class copyright_notice
	{
	public:
		/// <summary>Draws the lines bottom-centre of the renderer's visible area, baking them first, and again
		/// when the window's UI scale changes. show_company false leaves out the company line.</summary>
		/// <tags>front-end screens, baked text, ui scale</tags>
		/// <remarks>Until a rebake lands (a live resize), the baked textures draw at the scale they were baked
		/// for.</remarks>
		void draw(hb::shared::render::IRenderer& renderer, bool show_company);

		/// <summary>Frees the baked textures; the next draw bakes them again.</summary>
		void release();

	private:
		/// <summary>Bakes both lines at the window's resolution (white; the draw's tint colours them), to be drawn
		/// back down at 1/scale.</summary>
		void bake(float scale);

		std::array<std::unique_ptr<hb::shared::render::ITexture>, 2> m_lines;   // company, recreation
		float m_scale = 0.0f;   // the UI scale they were baked for; 0 = not yet
		bake_debounce m_debounce;
	};

	/// <summary>Draws the client version text at the visible screen's bottom-left corner.</summary>
	/// <tags>version, hud, screen extent</tags>
	/// <remarks>Anchored to the visible screen, not the logical canvas, so it stays at the left edge whatever the window's resolution or aspect.</remarks>
	void draw_version(CGame* game);
}
