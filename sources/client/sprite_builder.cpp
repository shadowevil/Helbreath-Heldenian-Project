#include "sprite_builder.h"

#include "asset_library.h"
#include "log.h"
#include "renderer.h"

#include <cstdint>
#include <exception>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace hb::client
{

/// <summary>True the first time a path is named, so each entry warns once.</summary>
static bool first_warning(std::string_view entry)
{
	static std::set<std::string, std::less<>> warned;
	return warned.emplace(entry).second;
}

/// <summary>The image pixels per logical pixel of a sheet: the integer ratio of its size to its logical size, else 1.</summary>
static int art_scale_of(std::string_view entry, const sheet_info& info)
{
	if (info.logical_width == 0 || info.logical_height == 0
		|| (info.logical_width == info.width && info.logical_height == info.height))
	{
		return 1;
	}
	const int scale = info.width / info.logical_width;
	if (scale >= 1 && info.width == scale * info.logical_width && info.height == scale * info.logical_height)
	{
		return scale;
	}
	if (first_warning(entry))
	{
		hb::logger::warn("sprite sheet {}x{} has a non-integer scale to its logical {}x{}, drawn at scale 1: {}", info.width,
			info.height, info.logical_width, info.logical_height, entry);
	}
	return 1;
}

/// <summary>True when every frame lies inside the sheet's pixels.</summary>
static bool within_sheet(const std::vector<hb::shared::sprite::SpriteRect>& frames, const sheet_info& info)
{
	for (const hb::shared::sprite::SpriteRect& f : frames)
	{
		if (f.x + f.width > info.width || f.y + f.height > info.height)
		{
			return false;
		}
	}
	return true;
}

/// <summary>The factory's sprite of the chosen frames of entry; pick fills frames from the sheet's table and returns false
/// when it asks for a frame the sheet lacks. Missing entry or bad pick: an empty sprite, warned once per entry.</summary>
template <typename pick_frames>
static sprite_ptr build(std::string_view entry, bool alpha_effect, const pick_frames& pick)
{
	hb::shared::sprite::ISpriteFactory* factory = hb::shared::sprite::Sprites::get_factory();
	if (!factory)
	{
		return nullptr;
	}
	std::vector<hb::shared::sprite::SpriteRect> frames;
	int art_scale = 1;
	const std::optional<sheet_info> info = asset_library::get().sheet(entry);
	if (!info)
	{
		if (first_warning(entry))
		{
			hb::logger::warn("sprite sheet missing from the asset archives: {}", entry);
		}
	}
	else if (!pick(info->frames, frames))
	{
		if (first_warning(entry))
		{
			hb::logger::warn("sprite sheet {} has {} frames; a sprite asked for none or for frames past them", entry,
				info->frames.size());
		}
		frames.clear();
	}
	else if (!within_sheet(frames, *info))
	{
		// The hit test reads the sheet's pixels at these rects
		if (first_warning(entry))
		{
			hb::logger::warn("sprite sheet {} ({}x{}) has a frame rect outside the sheet", entry, info->width, info->height);
		}
		frames.clear();
	}
	else
	{
		art_scale = art_scale_of(entry, *info);
	}
	return sprite_ptr(factory->create_sprite_from_sheet(entry, std::move(frames), alpha_effect, art_scale));
}

void install_sheet_source(hb::shared::sprite::ISpriteFactory& factory)
{
	factory.set_sheet_source([](std::string_view entry) { return asset_library::get().sheet_pixels(entry); });
}

sprite_ptr make_whole_sheet_sprite(std::string_view entry, bool alpha_effect)
{
	return build(entry, alpha_effect, [](const auto& sheet, auto& out)
	{
		out = sheet;
		return true;
	});
}

sprite_ptr make_sheet_sprite(std::string_view entry, std::size_t first, std::size_t count, bool alpha_effect)
{
	return build(entry, alpha_effect, [first, count](const auto& sheet, auto& out)
	{
		if (count == 0 || first > sheet.size() || count > sheet.size() - first)
		{
			return false;
		}
		out.assign(sheet.begin() + first, sheet.begin() + first + count);
		return true;
	});
}

sprite_ptr make_sheet_sprite(std::string_view entry, std::span<const std::size_t> frames, bool alpha_effect)
{
	return build(entry, alpha_effect, [frames](const auto& sheet, auto& out)
	{
		out.reserve(frames.size());
		for (const std::size_t index : frames)
		{
			if (index >= sheet.size())
			{
				return false;
			}
			out.push_back(sheet[index]);
		}
		return true;
	});
}

std::unique_ptr<hb::shared::render::ITexture> load_picture(hb::shared::render::IRenderer& renderer, std::string_view entry,
	hb::shared::render::texture_filter filter)
{
	const asset_library& assets = asset_library::get();
	std::unique_ptr<hb::shared::render::ITexture> texture;
	if (assets.sheet(entry))
	{
		texture.reset(renderer.create_texture_from_rgba(assets.sheet_pixels(entry), filter));
	}
	else
	{
		try
		{
			const std::vector<std::uint8_t> bytes = assets.read(entry);
			texture.reset(renderer.create_texture_from_memory(bytes, filter));
		}
		catch (const std::exception&)
		{
			// Absent: warned below like an undecodable picture
		}
	}
	if (!texture && first_warning(entry))
	{
		hb::logger::warn("picture missing from the asset archives or not decodable: {}", entry);
	}
	return texture;
}

}
