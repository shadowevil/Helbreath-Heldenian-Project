#include "sprite_load_interface.h"

#include "asset_library.h"
#include "common_types.h"
#include "game.h"
#include "json.hpp"
#include "log.h"
#include "renderer.h"
#include "sprite.h"
#include "sprite_builder.h"
#include "sprite_id.h"
#include "texture.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::client
{

/// <summary>A user_interface.json "frames" entry's placement: an art scale, or the rect a high-resolution picture fills
/// inside its old frame (logical pixels from the frame's top-left).</summary>
struct picture_placement
{
	int scale = 0;   // 0: from the sheet's logical size
	bool has_rect = false;
	int rect_x = 0, rect_y = 0, rect_w = 0, rect_h = 0;
};

/// <summary>A sprite whose frame k is a picture of its own (the old sheet's frame k), so draws keep their frame numbers.</summary>
/// <tags>user interface, dialog sprites, composite sprite</tags>
/// <remarks>A frame is either a sheet sprite's frame 0 (integer art scale, every draw parameter honoured) or, for a
/// high-resolution picture at a non-integer scale, a texture drawn into its logical rect (alpha honoured; tints and blend
/// modes are not used by dialog frames). A frame with neither draws nothing. Later home: sprite_builder (a builder over
/// several entries).</remarks>
class picture_list_sprite final : public hb::shared::sprite::ISprite
{
public:
	struct placed_picture
	{
		std::string entry;
		int x = 0, y = 0, w = 0, h = 0;   // logical rect inside the frame
		std::unique_ptr<hb::shared::render::ITexture> texture;   // loaded at the first draw
	};

	struct frame_art
	{
		sprite_ptr sprite;
		std::unique_ptr<placed_picture> placed;
	};

	picture_list_sprite(hb::shared::render::IRenderer* renderer, std::vector<frame_art> frames)
		: m_renderer(renderer), m_frames(std::move(frames))
	{
	}

	void draw(int x, int y, int frame, const hb::shared::sprite::DrawParams& params) override
	{
		frame_art* art = at(frame);
		if (!art)
			return;
		if (art->sprite)
		{
			art->sprite->draw(x, y, 0, params);
			m_last = art->sprite->GetBoundRect();
			return;
		}
		if (art->placed)
			draw_placed(*art->placed, x, y, params.m_alpha, 1.0f);
	}

	void DrawToSurface(void* dest_surface, int x, int y, int frame, const hb::shared::sprite::DrawParams& params) override
	{
		if (frame_art* art = at(frame); art && art->sprite)
			art->sprite->DrawToSurface(dest_surface, x, y, 0, params);
		else
			draw(x, y, frame, params);
	}

	void DrawWidth(int x, int y, int frame, int width, bool vertical) override
	{
		frame_art* art = at(frame);
		if (!art)
			return;
		if (art->sprite)
			art->sprite->DrawWidth(x, y, 0, width, vertical);
		else if (art->placed && art->placed->w > 0)
			draw_placed(*art->placed, x, y, 1.0f, std::clamp(static_cast<float>(width) / static_cast<float>(art->placed->w), 0.0f, 1.0f));
	}

	void DrawShifted(int x, int y, int shift_x, int shift_y, int frame, const hb::shared::sprite::DrawParams& params) override
	{
		if (frame_art* art = at(frame); art && art->sprite)
			art->sprite->DrawShifted(x, y, shift_x, shift_y, 0, params);
		else
			draw(x + shift_x, y + shift_y, frame, params);
	}

	int GetFrameCount() const override
	{
		return static_cast<int>(m_frames.size());
	}

	hb::shared::sprite::SpriteRect GetFrameRect(int frame) const override
	{
		const frame_art* art = at(frame);
		if (art && art->sprite)
			return art->sprite->GetFrameRect(0);
		if (art && art->placed)
		{
			const placed_picture& p = *art->placed;
			return {0, 0, static_cast<uint16_t>(p.w), static_cast<uint16_t>(p.h), static_cast<int16_t>(p.x), static_cast<int16_t>(p.y)};
		}
		return {};
	}

	void GetBoundingRect(int x, int y, int frame, int& left, int& top, int& right, int& bottom) override
	{
		const hb::shared::sprite::SpriteRect r = GetFrameRect(frame);
		left = x + r.pivotX;
		top = y + r.pivotY;
		right = left + r.width;
		bottom = top + r.height;
	}

	void CalculateBounds(int x, int y, int frame) override
	{
		GetBoundingRect(x, y, frame, m_last.left, m_last.top, m_last.right, m_last.bottom);
	}

	bool GetLastDrawBounds(int& left, int& top, int& right, int& bottom) const override
	{
		left = m_last.left;
		top = m_last.top;
		right = m_last.right;
		bottom = m_last.bottom;
		return m_last.IsValid();
	}

	hb::shared::sprite::BoundRect GetBoundRect() const override
	{
		return m_last;
	}

	bool CheckCollision(int sprite_x, int sprite_y, int frame, int point_x, int point_y) override
	{
		if (frame_art* art = at(frame); art && art->sprite)
			return art->sprite->CheckCollision(sprite_x, sprite_y, 0, point_x, point_y);
		int left = 0, top = 0, right = 0, bottom = 0;
		GetBoundingRect(sprite_x, sprite_y, frame, left, top, right, bottom);
		return point_x >= left && point_x < right && point_y >= top && point_y < bottom;
	}

	void Preload() override
	{
		for (frame_art& art : m_frames)
		{
			if (art.sprite)
				art.sprite->Preload();
		}
	}

	void Unload() override
	{
		for (frame_art& art : m_frames)
		{
			if (art.sprite)
				art.sprite->Unload();
			if (art.placed)
				art.placed->texture.reset();
		}
	}

	bool IsLoaded() const override
	{
		return std::any_of(m_frames.begin(), m_frames.end(), [](const frame_art& art)
		{
			return (art.sprite && art.sprite->IsLoaded()) || (art.placed && art.placed->texture);
		});
	}

	void Restore() override
	{
	}

	bool IsInUse() const override
	{
		return std::any_of(m_frames.begin(), m_frames.end(), [](const frame_art& art) { return art.sprite && art.sprite->IsInUse(); });
	}

	uint32_t GetLastAccessTime() const override
	{
		uint32_t latest = m_placed_access;
		for (const frame_art& art : m_frames)
		{
			if (art.sprite && art.sprite->IsLoaded())
				latest = (std::max)(latest, art.sprite->GetLastAccessTime());
		}
		return latest;
	}

private:
	frame_art* at(int frame)
	{
		return frame >= 0 && static_cast<std::size_t>(frame) < m_frames.size() ? &m_frames[static_cast<std::size_t>(frame)] : nullptr;
	}

	const frame_art* at(int frame) const
	{
		return frame >= 0 && static_cast<std::size_t>(frame) < m_frames.size() ? &m_frames[static_cast<std::size_t>(frame)] : nullptr;
	}

	/// <summary>The picture into its logical rect at (x, y), the left share of it only (a partial-width draw).</summary>
	void draw_placed(placed_picture& p, int x, int y, float alpha, float share)
	{
		if (!m_renderer)
			return;
		if (!p.texture)
			p.texture = load_picture(*m_renderer, p.entry);
		m_placed_access = GameClock::get_time_ms();
		if (!p.texture)
			return;
		const float tw = static_cast<float>(p.texture->get_width());
		const float th = static_cast<float>(p.texture->get_height());
		const float left = static_cast<float>(x + p.x);
		const float top = static_cast<float>(y + p.y);
		m_renderer->draw_texture_region(p.texture.get(), 0.0f, 0.0f, tw * share, th, left, top,
			static_cast<float>(p.w) * share, static_cast<float>(p.h), alpha);
		m_last = {x + p.x, y + p.y, x + p.x + p.w, y + p.y + p.h};
	}

	hb::shared::render::IRenderer* m_renderer = nullptr;   // not owned
	std::vector<frame_art> m_frames;
	hb::shared::sprite::BoundRect m_last;
	uint32_t m_placed_access = 0;
};

/// <summary>The crusade dialogs' old frame numbers (interface/game_dialogs sprite 4) -> user_interface/&lt;name&gt;.png;
/// frames 0, 22 and 23 were empty.</summary>
constexpr std::array<std::string_view, 44> crusade_frames{
	"", "crusade/use_teleport", "crusade/summon", "crusade/set_teleport", "crusade/help", "crusade/aresden_unit_2",
	"crusade/aresden_unit_1", "crusade/unit_3", "crusade/elvine_unit_2", "crusade/elvine_unit_1", "crusade/aresden_unit_2_hover",
	"crusade/aresden_unit_1_hover", "crusade/unit_3_hover", "crusade/elvine_unit_2_hover", "crusade/elvine_unit_1_hover",
	"crusade/use_teleport_hover", "crusade/summon_hover", "crusade/set_teleport_hover", "crusade/help_hover",
	"crusade/back_hover", "crusade/back", "crusade/map", "", "", "crusade/set_construct_hover", "crusade/build_1_hover",
	"crusade/build_2_hover", "crusade/build_3_hover", "crusade/build_4_hover", "crusade/unit_4_hover", "crusade/set_construct",
	"crusade/build_1", "crusade/build_2", "crusade/build_3", "crusade/build_4", "crusade/unit_4", "crusade/mark_structure_elvine",
	"crusade/mark_generator_elvine", "crusade/mark_structure_aresden", "crusade/mark_generator_aresden", "crusade/mark_energy",
	"crusade/mark_construct", "crusade/mark_teleport", "crusade/mark_player"};

/// <summary>The placement of every picture user_interface.json names; empty when the config cannot be read (logged).</summary>
static nlohmann::json read_picture_config()
{
	try
	{
		return nlohmann::json::parse(asset_library::get().read_text("general/config/user_interface.json")).at("frames");
	}
	catch (const std::exception& e)
	{
		hb::logger::warn("user_interface.json not read ({}); interface pictures use their sheet sizes", e.what());
		return nlohmann::json::object();
	}
}

/// <summary>The scale or logical rect user_interface.json gives a picture name; defaults when it lists none.</summary>
static picture_placement placement_of(const nlohmann::json& config, std::string_view name)
{
	picture_placement p;
	const auto it = config.find(std::string(name));
	if (it == config.end() || !it->is_object())
		return p;
	p.scale = it->value("scale", 0);
	if (const auto rect = it->find("logical_rect"); rect != it->end() && rect->is_array() && rect->size() == 4)
	{
		p.has_rect = true;
		p.rect_x = rect->at(0).get<int>();
		p.rect_y = rect->at(1).get<int>();
		p.rect_w = rect->at(2).get<int>();
		p.rect_h = rect->at(3).get<int>();
	}
	return p;
}

/// <summary>One frame from user_interface/&lt;name&gt;.png: a sheet sprite of its first frame, or a placed picture when the
/// config gives a logical rect.</summary>
static picture_list_sprite::frame_art frame_from(const nlohmann::json& config, std::string_view name)
{
	picture_list_sprite::frame_art art;
	if (name.empty())
		return art;
	const std::string entry = "user_interface/" + std::string(name) + ".png";
	const picture_placement placement = placement_of(config, name);
	if (placement.has_rect)
	{
		art.placed = std::make_unique<picture_list_sprite::placed_picture>();
		art.placed->entry = entry;
		art.placed->x = placement.rect_x;
		art.placed->y = placement.rect_y;
		art.placed->w = placement.rect_w;
		art.placed->h = placement.rect_h;
		return art;
	}
	if (placement.scale > 1)
	{
		// The config's art scale: the sheet itself is stored at its image size (magic circles, scale 4)
		hb::shared::sprite::ISpriteFactory* factory = hb::shared::sprite::Sprites::get_factory();
		const std::optional<sheet_info> sheet = asset_library::get().sheet(entry);
		if (!factory || !sheet || sheet->frames.empty())
		{
			hb::logger::warn("interface picture missing from the asset archives: {}", entry);
			return art;
		}
		art.sprite = sprite_ptr(factory->create_sprite_from_sheet(entry, {sheet->frames.front()}, false, placement.scale));
		return art;
	}
	art.sprite = make_sheet_sprite(entry, 0, 1, false);
	return art;
}

/// <summary>A picture_list_sprite of the named frames ("" = an empty frame).</summary>
template <std::size_t count>
static sprite_ptr picture_list(CGame& game, const nlohmann::json& config, const std::array<std::string_view, count>& names)
{
	std::vector<picture_list_sprite::frame_art> frames;
	frames.reserve(count);
	for (const std::string_view name : names)
		frames.push_back(frame_from(config, name));
	return sprite_ptr(new picture_list_sprite(game.m_Renderer, std::move(frames)));
}

void load_interface_sprites(CGame& game)
{
	using namespace hb::client::sprite_id;
	const nlohmann::json config = read_picture_config();

	game.m_sprite.set(InterfaceNdCrusade, picture_list(game, config, crusade_frames));

	// The old game_dialogs sprite 6: frames 3-9 were never drawn
	std::array<std::string_view, 11> inventory{};
	inventory[0] = "inventory/bag";
	inventory[1] = "inventory/upgrade_hover";
	inventory[2] = "inventory/manufacture_hover";
	inventory[10] = "crafting/pot";
	game.m_sprite.set(InterfaceNdInventory, picture_list(game, config, inventory));

	// The old magic_numerals sprite: only the circle strip (19) and the ten circle numbers (20-29) are drawn
	std::array<std::string_view, 30> magic{};
	magic[19] = "magic/circles";
	constexpr std::array<std::string_view, 10> circles{"magic/circle_01", "magic/circle_02", "magic/circle_03", "magic/circle_04",
		"magic/circle_05", "magic/circle_06", "magic/circle_07", "magic/circle_08", "magic/circle_09", "magic/circle_10"};
	std::copy(circles.begin(), circles.end(), magic.begin() + 20);
	game.m_sprite.set(InterfaceMagicNumerals, picture_list(game, config, magic));

	// One sheet with the dialog's six frames in the old order (user_interface.json sheets "slates/tablet")
	game.m_sprite.set(InterfaceSlateTablet, make_whole_sheet_sprite("user_interface/slates/tablet.png", false));
}

}
