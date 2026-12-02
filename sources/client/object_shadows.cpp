#include "object_shadows.h"
#include "shadow_mask.h"

#include "asset_library.h"
#include "game.h"
#include "json.hpp"
#include "log.h"
#include "renderer.h"
#include "texture.h"
#include "weather_manager.h"
#include "world_art.h"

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

/// <summary>One object's shadow texture and how it is drawn.</summary>
struct object_shadow
{
	std::unique_ptr<hb::shared::render::ITexture> texture;
	/// <summary>Its corner from the object's draw position, and its size.</summary>
	int dx = 0;
	int dy = 0;
	int width = 0;
	int height = 0;
	std::uint8_t alpha_day = 140;
	std::uint8_t alpha_night = 70;
	std::uint8_t alpha_over_player = 140;
	std::uint8_t alpha_over_player_night = 70;
	bool under_objects = false;
};

/// <summary>The shadows by object id (index = id - 1); empty where an object has none.</summary>
static std::vector<std::optional<object_shadow>>& shadows()
{
	static std::vector<std::optional<object_shadow>> table;
	return table;
}

/// <summary>An array of numbers as floats into out; false when it is not one of that many numbers.</summary>
template <std::size_t count>
static bool read_numbers(const nlohmann::json& value, std::array<float, count>& out, std::size_t expected = count)
{
	if (!value.is_array() || value.size() != expected)
		return false;
	for (std::size_t i = 0; i < expected; i++)
	{
		if (!value[i].is_number())
			return false;
		out[i] = value[i].get<float>();
	}
	return true;
}

static std::optional<shadow_kind::type> kind_of(std::string_view name)
{
	if (name == "tree") return shadow_kind::tree;
	if (name == "frame") return shadow_kind::frame;
	if (name == "parts") return shadow_kind::parts;
	if (name == "ground") return shadow_kind::ground;
	if (name == "deck") return shadow_kind::deck;
	return std::nullopt;
}

/// <summary>An object's entry with its kind's defaults; false when malformed.</summary>
static bool read_spec(const nlohmann::json& entry, const nlohmann::json& kind_defaults, shadow_kind::type kind, shadow_spec& spec)
{
	spec.kind = kind;
	spec.height = entry.value("height", kind_defaults.value("height", 0.0f));
	spec.skew = entry.value("skew", kind_defaults.value("skew", 0.0f));
	spec.slope = entry.value("slope", kind_defaults.value("slope", 0.6f));
	spec.leg = entry.value("leg", kind_defaults.value("leg", 64.0f));
	spec.flat = entry.value("flat", 1.0f);
	spec.stones = entry.value("stones", -1);
	spec.log_width = entry.value("width", 0.0f);
	std::array<float, 2> pair{};
	if (entry.contains("offset"))
	{
		if (!read_numbers(entry["offset"], pair))
			return false;
		spec.offset_x = pair[0];
		spec.offset_y = pair[1];
	}
	if (kind_defaults.contains("shift"))
	{
		if (!read_numbers(kind_defaults["shift"], pair))
			return false;
		spec.shift_x = pair[0];
		spec.shift_y = pair[1];
	}
	for (const nlohmann::json& log : entry.value("logs", nlohmann::json::array()))
	{
		std::array<float, 7> values{};
		// A frame's logs share the object's width; a part's carry their own
		if (kind == shadow_kind::frame ? !read_numbers(log, values, 6) : !read_numbers(log, values))
			return false;
		if (kind == shadow_kind::frame)
			values[6] = spec.log_width;
		spec.logs.push_back(values);
	}
	for (const nlohmann::json& face : entry.value("faces", nlohmann::json::array()))
	{
		if (!face.is_array())
			return false;
		std::vector<std::array<float, 3>> corners;
		for (const nlohmann::json& corner : face)
		{
			std::array<float, 3> values{};
			if (!read_numbers(corner, values))
				return false;
			corners.push_back(values);
		}
		spec.faces.push_back(std::move(corners));
	}
	for (const nlohmann::json& round : entry.value("rounds", nlohmann::json::array()))
	{
		std::array<float, 8> values{};
		if (!read_numbers(round, values))
			return false;
		spec.rounds.push_back(values);
	}
	return true;
}

/// <summary>An alpha from the kind's defaults (0..255).</summary>
static std::uint8_t alpha_of(const nlohmann::json& kind_defaults, std::string_view key, int fallback)
{
	return static_cast<std::uint8_t>(std::clamp(kind_defaults.value(std::string(key), fallback), 0, 255));
}

/// <summary>A picture's drawn pixels cut from a sheet's RGBA.</summary>
static picture_alpha cut_picture(const hb::shared::render::image_pixels& sheet, const hb::shared::sprite::SpriteRect& rect)
{
	picture_alpha picture;
	if (rect.x + rect.width > sheet.width || rect.y + rect.height > sheet.height)
		return picture;
	picture.width = rect.width;
	picture.height = rect.height;
	picture.drawn.resize(static_cast<std::size_t>(rect.width) * rect.height);
	for (int y = 0; y < rect.height; y++)
	{
		for (int x = 0; x < rect.width; x++)
		{
			const std::size_t at = (static_cast<std::size_t>(rect.y + y) * sheet.width + rect.x + x) * 4 + 3;
			picture.drawn[y * rect.width + x] = sheet.rgba[at] > 0 ? 1 : 0;
		}
	}
	return picture;
}

/// <summary>A mask as a black texture: opaque where it casts, clear elsewhere.</summary>
static hb::shared::render::ITexture* make_texture(hb::shared::render::IRenderer& renderer, const shadow_mask& mask)
{
	hb::shared::render::image_pixels pixels;
	pixels.width = mask.width;
	pixels.height = mask.height;
	pixels.rgba.assign(static_cast<std::size_t>(mask.width) * mask.height * 4, 0);
	for (std::size_t i = 0; i < mask.bits.size(); i++)
		pixels.rgba[i * 4 + 3] = mask.bits[i] != 0 ? 255 : 0;
	return renderer.create_texture_from_pixels(pixels);
}

/// <summary>build_object_shadows' work; a value of the wrong type in the config throws nlohmann::json::exception.</summary>
static bool build_shadows(CGame& game)
{
	unload_object_shadows();
	nlohmann::json root;
	try
	{
		root = nlohmann::json::parse(asset_library::get().read_text("general/config/object_shadows.json"), nullptr, false);
	}
	catch (const std::exception& ex)
	{
		hb::logger::error("Object shadows: cannot read general/config/object_shadows.json: {}", ex.what());
		return false;
	}
	if (root.is_discarded() || !root.is_object() || !root.contains("kinds") || !root.contains("objects")
		|| !root["kinds"].is_object() || !root["objects"].is_object())
	{
		hb::logger::error("Object shadows: general/config/object_shadows.json needs kinds and objects objects");
		return false;
	}
	if (game.m_Renderer == nullptr)
		return false;

	const world_art& world = world_art::get();
	std::vector<std::optional<object_shadow>>& table = shadows();
	table.resize(world.objects().size());
	const nlohmann::json& kinds = root["kinds"];
	const nlohmann::json& entries = root["objects"];

	// One sheet's pixels at a time: every listed object of it, then the next
	int built = 0;
	for (std::uint16_t sheet = 0; sheet < world.object_sheets().size(); sheet++)
	{
		const std::string& entry_path = world.object_sheets()[sheet];
		hb::shared::render::image_pixels pixels;
		std::optional<sheet_info> info;
		for (std::size_t index = 0; index < world.objects().size(); index++)
		{
			const world_object& object = world.objects()[index];
			if (object.sheet != sheet || !entries.contains(object.name))
				continue;
			const nlohmann::json& entry = entries[object.name];
			const std::string kind_name = entry.value("kind", std::string());
			const std::optional<shadow_kind::type> kind = kind_of(kind_name);
			if (!kind || !kinds.contains(kind_name))
			{
				hb::logger::warn("Object shadows: {} has an unknown kind", object.name);
				continue;
			}
			const nlohmann::json& kind_defaults = kinds[kind_name];
			shadow_spec spec;
			if (!read_spec(entry, kind_defaults, *kind, spec))
			{
				hb::logger::warn("Object shadows: {} is malformed", object.name);
				continue;
			}
			if (pixels.width == 0)
			{
				info = asset_library::get().sheet(entry_path);
				pixels = asset_library::get().sheet_pixels(entry_path);
				if (!info || pixels.width == 0 || (info->logical_width != 0 && info->logical_width != info->width))
				{
					hb::logger::warn("Object shadows: sheet {} is missing or high resolution; its objects get no shadow", entry_path);
					break;
				}
			}
			if (object.frame >= info->frames.size())
				continue;
			const hb::shared::sprite::SpriteRect& rect = info->frames[object.frame];
			const shadow_mask mask = build_shadow_mask(cut_picture(pixels, rect), spec);
			if (mask.width == 0)
				continue;

			object_shadow shadow;
			shadow.texture.reset(make_texture(*game.m_Renderer, mask));
			if (!shadow.texture)
				continue;
			shadow.dx = rect.pivotX + mask.x;
			shadow.dy = rect.pivotY + mask.y;
			shadow.width = mask.width;
			shadow.height = mask.height;
			shadow.alpha_day = alpha_of(kind_defaults, "alpha_day", 140);
			shadow.alpha_night = alpha_of(kind_defaults, "alpha_night", 70);
			shadow.alpha_over_player = alpha_of(kind_defaults, "alpha_over_player", shadow.alpha_day);
			shadow.alpha_over_player_night = alpha_of(kind_defaults, "alpha_over_player_night", shadow.alpha_night);
			shadow.under_objects = kind_defaults.value("under_objects", false);
			table[index] = std::move(shadow);
			++built;
		}
	}
	hb::logger::log("Object shadows: {} built", built);
	return true;
}

bool build_object_shadows(CGame& game)
{
	// A malformed config leaves the objects without shadows; it never ends the client
	try
	{
		return build_shadows(game);
	}
	catch (const nlohmann::json::exception& ex)
	{
		hb::logger::error("Object shadows: general/config/object_shadows.json is malformed: {}", ex.what());
		unload_object_shadows();
		return false;
	}
}

/// <summary>Draws a built shadow at an object's draw position.</summary>
static void draw_shadow(CGame& game, const object_shadow& shadow, int x, int y, bool over_player)
{
	const bool night = weather_manager::get().is_night();
	const std::uint8_t alpha = over_player ? (night ? shadow.alpha_over_player_night : shadow.alpha_over_player)
		: (night ? shadow.alpha_night : shadow.alpha_day);
	const float w = static_cast<float>(shadow.width);
	const float h = static_cast<float>(shadow.height);
	game.m_Renderer->draw_texture_region(shadow.texture.get(), 0.0f, 0.0f, w, h, static_cast<float>(x + shadow.dx),
		static_cast<float>(y + shadow.dy), w, h, static_cast<float>(alpha) / 255.0f);
}

/// <summary>The built shadow of an object id, or nullptr.</summary>
static const object_shadow* shadow_of(std::uint16_t object_id)
{
	const std::vector<std::optional<object_shadow>>& table = shadows();
	if (object_id == 0 || object_id > table.size() || !table[object_id - 1])
		return nullptr;
	return &*table[object_id - 1];
}

void draw_object_shadow(CGame& game, std::uint16_t object_id, int x, int y, bool over_player)
{
	const object_shadow* shadow = shadow_of(object_id);
	if (shadow != nullptr && !shadow->under_objects)
		draw_shadow(game, *shadow, x, y, over_player);
}

void draw_under_object_shadow(CGame& game, std::uint16_t object_id, int x, int y)
{
	const object_shadow* shadow = shadow_of(object_id);
	if (shadow != nullptr && shadow->under_objects)
		draw_shadow(game, *shadow, x, y, false);
}

void unload_object_shadows()
{
	shadows().clear();
}

}
