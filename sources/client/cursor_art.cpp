// cursor_art.cpp: High-resolution software cursor art

#include "cursor_art.h"
#include "asset_library.h"
#include "cursor_target.h"
#include "game.h"
#include "game_mode_manager.h"
#include "input.h"
#include "renderer.h"
#include "sprite_builder.h"
#include "texture.h"
#include "log.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace hb::client::cursor_pictures
{
	/// <summary>The picture of each cursor_type, in enum order (spell_friendly 4 and spell_hostile 5 pixel-checked
	/// against the old sheet).</summary>
	constexpr std::array<std::string_view, 12> names{
		"arrow", "grab_open", "grab_closed", "attack", "spell_friendly", "spell_hostile",
		"arrow_blue", "arrow_red", "hourglass", "item_target", "item_target_2", "item_target_3"};
}

cursor_art::cursor_art() = default;

cursor_art::~cursor_art() = default;

bool cursor_art::load(hb::shared::render::IRenderer& renderer)
{
	unload();

	std::vector<frame_info> frames(hb::client::cursor_pictures::names.size());
	bool any = false;
	for (std::size_t index = 0; index < frames.size(); index++)
	{
		const std::string entry = "user_interface/cursors/" + std::string(hb::client::cursor_pictures::names[index]) + ".png";
		const std::optional<hb::client::sheet_info> sheet = hb::client::asset_library::get().sheet(entry);
		if (!sheet || sheet->frames.empty())
		{
			hb::logger::warn("cursor_art: {} missing from the asset archives; that cursor is not drawn", entry);
			continue;
		}
		const hb::shared::sprite::SpriteRect& rect = sheet->frames.front();
		if (rect.width == 0 || rect.height == 0 || sheet->logical_width == 0 || sheet->logical_height == 0)
			continue;

		frame_info& info = frames[index];
		// Smooth with mipmaps, since the art is drawn well below its source size
		info.texture = hb::client::load_picture(renderer, entry);
		if (!info.texture)
			continue;
		info.src_x = static_cast<float>(rect.x);
		info.src_y = static_cast<float>(rect.y);
		info.src_w = static_cast<float>(rect.width);
		info.src_h = static_cast<float>(rect.height);
		// The pivot is where the frame's top-left is drawn from the draw point, so the hotspot is its negation
		info.hotspot_x = -static_cast<float>(rect.pivotX);
		info.hotspot_y = -static_cast<float>(rect.pivotY);
		// The logical size of the original frame: a uniform scale that fits the figure inside it
		info.scale = (std::min)(static_cast<float>(sheet->logical_width) / info.src_w,
			static_cast<float>(sheet->logical_height) / info.src_h);
		any = true;
	}
	if (!any)
	{
		hb::logger::warn("cursor_art: no cursor picture loaded, no cursor will be drawn");
		return false;
	}
	m_frames = std::move(frames);
	return true;
}

void cursor_art::unload()
{
	m_frames.clear();
}

bool cursor_art::draw(hb::shared::render::IRenderer& renderer, int frame, int x, int y) const
{
	if (frame < 0 || static_cast<size_t>(frame) >= m_frames.size())
		return false;

	const frame_info& info = m_frames[static_cast<size_t>(frame)];
	if (!info.texture)
		return false;

	renderer.draw_texture_region(info.texture.get(), info.src_x, info.src_y, info.src_w, info.src_h,
		static_cast<float>(x) - info.hotspot_x * info.scale,
		static_cast<float>(y) - info.hotspot_y * info.scale,
		info.src_w * info.scale, info.src_h * info.scale);
	return true;
}

void hb::client::draw_cursor(CGame* game)
{
	if (game->m_hide_local_cursor)
		return;

	int mouse_x = hb::shared::input::get_mouse_x();
	int mouse_y = hb::shared::input::get_mouse_y();

	// Track mouse initialization — (0,0) is valid in windowed mode
	if (!game->m_mouse_initialized)
	{
		if (mouse_x == 0 && mouse_y == 0) return;
		game->m_mouse_initialized = true;
	}

	cursor_type cursor = cursor_type::arrow;

	switch (GameModeManager::get_mode()) {
	case GameMode::MainGame:
		cursor = CursorTarget::get_cursor_type();
		break;

	case GameMode::Connecting:
	case GameMode::WaitingResponse:
	case GameMode::WaitingInitData:
		cursor = cursor_type::hourglass;
		break;

	default:
		cursor = cursor_type::arrow;
		break;
	}

	int frame = static_cast<int>(cursor);

	if (!game->m_cursor_art_tried)
	{
		game->m_cursor_art_tried = true;
		game->m_cursor_art.load(*game->m_Renderer);
	}
	game->m_cursor_art.draw(*game->m_Renderer, frame, mouse_x, mouse_y);
}
