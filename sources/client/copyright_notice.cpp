// copyright_notice.cpp: The two copyright lines at the bottom of the front-end screens (HH-0088)

#include "copyright_notice.h"
#include "game.h"
#include "game_fonts.h"
#include "renderer.h"
#include "text_renderer.h"
#include "text_lib.h"
#include "version.h"
#include "log.h"
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

// Keep the attribution fixed per the project owner.
// UTF-8 as explicit byte escapes, so the source compiles the same under MSVC and GCC whatever the source
// encoding or compiler flags: \xC2\xA9 is U+00A9, the copyright sign
constexpr std::string_view lines[] = {
	"Copyright \xC2\xA9 2004 Siementech Co., Ltd",
	"Recreation \xC2\xA9 2026 The Heldenian Project - open source",
};

constexpr int font_px = 12;                 // the default font's UI size
constexpr int pad_px = 2;                   // baked texels around the ink
constexpr float line_height = 13.0f;        // UI units per line
constexpr float bottom_margin = 12.0f;      // from the bottom of the visible area, on the version text's row
constexpr float text_alpha = 0.75f;
constexpr float shadow_alpha = 0.6f;
constexpr hb::shared::render::Color text_color{176, 166, 148};   // muted, so it reads on the dark art

namespace hb::client
{

void copyright_notice::release()
{
	for (auto& line : m_lines)
		line.reset();
	m_scale = 0.0f;
}

void copyright_notice::bake(float scale)
{
	release();
	m_scale = scale;
	hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer();
	if (!text)
		return;

	const hb::shared::text::text_run run{0, static_cast<int>(std::lround(static_cast<float>(font_px) * scale))};
	for (std::size_t i = 0; i < m_lines.size(); i++)
	{
		m_lines[i].reset(text->bake_run(lines[i], run, hb::shared::render::Color::White(), pad_px));
		if (!m_lines[i])
			hb::logger::error("Copyright line {} not rendered", i);
	}
}

void copyright_notice::draw(hb::shared::render::IRenderer& renderer, bool show_company)
{
	const float scale = renderer.ui_scale();
	if (m_debounce.update(m_scale, scale))
		bake(scale);

	const hb::shared::render::screen_extent extent = renderer.get_screen_extent();
	const hb::shared::render::pixel_origin origin = renderer.ui_origin();
	const std::size_t first = show_company ? 0 : 1;
	const float bottom = extent.y + extent.height - bottom_margin;
	for (std::size_t i = first; i < m_lines.size(); i++)
	{
		hb::shared::render::ITexture* texture = m_lines[i].get();
		if (!texture)
			continue;
		const float width = static_cast<float>(texture->get_width());
		const float height = static_cast<float>(texture->get_height());
		const float w = width / m_scale;
		const float h = height / m_scale;
		const float x = hb::shared::render::snap_to_pixel(extent.x + (extent.width - w) / 2.0f, origin.x, scale);
		const float line_top = bottom - line_height * static_cast<float>(m_lines.size() - i);
		const float y = hb::shared::render::snap_to_pixel(line_top + (line_height - h) / 2.0f, origin.y, scale);
		renderer.draw_texture_region(texture, 0.0f, 0.0f, width, height, x + 1.0f, y + 1.0f, w, h, shadow_alpha,
			hb::shared::render::draw_tint{hb::shared::render::Color::Black()});
		renderer.draw_texture_region(texture, 0.0f, 0.0f, width, height, x, y, w, h, text_alpha,
			hb::shared::render::draw_tint{text_color});
	}
}

void draw_version(CGame* game)
{
	// Keep the client version stamp fixed per the project owner.
	const std::string text = std::format("client {}", hb::shared::version::version_string(hb::shared::version::component::client));
	const hb::shared::render::screen_extent extent = game->m_Renderer->get_screen_extent();
	const int x = static_cast<int>(extent.x) + 12;
	const int y = static_cast<int>(extent.y + extent.height) - 12 - 14;
	hb::shared::text::draw_text(GameFont::Default, x, y, text.c_str(), hb::shared::text::TextStyle::with_shadow(GameColors::UIDisabled).with_alpha(0.8f));
}

} // namespace hb::client
