#include "object_shadows.h"
#include "shadow_mask.h"

#include "asset_library.h"
#include "game.h"
#include "json.hpp"
#include "load_timing.h"
#include "log.h"
#include "renderer.h"
#include "texture.h"
#include "weather_manager.h"
#include "world_art.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <exception>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::client
{

/// <summary>Side of a shadow page, in pixels; a mask larger than this gets a page of its own.</summary>
constexpr int shadow_page_size = 2048;
/// <summary>Clear pixels between masks on a page.</summary>
constexpr int shadow_page_gap = 1;

/// <summary>One object's shadow: its rect on a shared page and how it is drawn.</summary>
struct object_shadow
{
	/// <summary>Its page (shadow_pages owns it) and its corner there.</summary>
	hb::shared::render::ITexture* texture = nullptr;
	int u = 0;
	int v = 0;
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

/// <summary>The shadow page textures, in plan page order.</summary>
static std::vector<std::unique_ptr<hb::shared::render::ITexture>>& shadow_pages()
{
	static std::vector<std::unique_ptr<hb::shared::render::ITexture>> pages;
	return pages;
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

/// <summary>A mask as black RGBA: opaque where it casts, clear elsewhere.</summary>
static hb::shared::render::image_pixels mask_pixels(const shadow_mask& mask)
{
	hb::shared::render::image_pixels pixels;
	pixels.width = mask.width;
	pixels.height = mask.height;
	pixels.rgba.assign(static_cast<std::size_t>(mask.width) * mask.height * 4, 0);
	for (std::size_t i = 0; i < mask.bits.size(); i++)
		pixels.rgba[i * 4 + 3] = mask.bits[i] != 0 ? 255 : 0;
	return pixels;
}

/// <summary>Packs the masks (masks[i] is plan.images[i]'s) onto pages, tallest first along shelves, and leaves plan.images
/// in page order; a mask wider or taller than a page gets one of its own.</summary>
static void pack_shadow_pages(object_shadow_plan& plan, const std::vector<hb::shared::render::image_pixels>& masks)
{
	std::vector<std::size_t> order(plan.images.size());
	std::iota(order.begin(), order.end(), std::size_t{0});
	std::stable_sort(order.begin(), order.end(),
		[&plan](std::size_t a, std::size_t b) { return plan.images[a].height > plan.images[b].height; });

	// Page sizes as used, so each page is only as large as its masks need
	std::vector<std::pair<int, int>> sizes;
	std::optional<std::size_t> open;
	int x = 0;
	int y = 0;
	int shelf = 0;
	for (std::size_t i : order)
	{
		shadow_image& image = plan.images[i];
		if (image.width > shadow_page_size || image.height > shadow_page_size)
		{
			image.page = sizes.size();
			sizes.emplace_back(image.width, image.height);
			continue;
		}
		if (open && x + image.width > shadow_page_size)
		{
			x = 0;
			y += shelf + shadow_page_gap;
			shelf = 0;
		}
		if (!open || y + image.height > shadow_page_size)
		{
			open = sizes.size();
			sizes.emplace_back(0, 0);
			x = 0;
			y = 0;
			shelf = 0;
		}
		image.page = *open;
		image.u = x;
		image.v = y;
		x += image.width + shadow_page_gap;
		shelf = (std::max)(shelf, image.height);
		sizes[*open].first = (std::max)(sizes[*open].first, image.u + image.width);
		sizes[*open].second = (std::max)(sizes[*open].second, image.v + image.height);
	}

	plan.pages.resize(sizes.size());
	for (std::size_t page = 0; page < sizes.size(); page++)
	{
		plan.pages[page].width = sizes[page].first;
		plan.pages[page].height = sizes[page].second;
		plan.pages[page].rgba.assign(static_cast<std::size_t>(sizes[page].first) * sizes[page].second * 4, 0);
	}
	for (std::size_t i = 0; i < plan.images.size(); i++)
	{
		const shadow_image& image = plan.images[i];
		hb::shared::render::image_pixels& page = plan.pages[image.page];
		const std::size_t row_bytes = static_cast<std::size_t>(image.width) * 4;
		for (int row = 0; row < image.height; row++)
		{
			const auto from = masks[i].rgba.begin() + static_cast<std::ptrdiff_t>(row * row_bytes);
			const std::size_t to = (static_cast<std::size_t>(image.v + row) * page.width + image.u) * 4;
			std::copy(from, from + static_cast<std::ptrdiff_t>(row_bytes), page.rgba.begin() + static_cast<std::ptrdiff_t>(to));
		}
	}
	std::stable_sort(plan.images.begin(), plan.images.end(),
		[](const shadow_image& a, const shadow_image& b) { return a.page < b.page; });
}

/// <summary>prepare_object_shadows' work: each image's mask into masks; a value of the wrong type in the config throws
/// nlohmann::json::exception.</summary>
static void build_shadow_images(const world_tables& world, const std::stop_token& stop, object_shadow_plan& plan,
	std::vector<hb::shared::render::image_pixels>& masks)
{
	nlohmann::json root;
	try
	{
		root = nlohmann::json::parse(asset_library::get().read_text("general/config/object_shadows.json"), nullptr, false);
	}
	catch (const std::exception& ex)
	{
		hb::logger::error("Object shadows: cannot read general/config/object_shadows.json: {}", ex.what());
		return;
	}
	if (root.is_discarded() || !root.is_object() || !root.contains("kinds") || !root.contains("objects")
		|| !root["kinds"].is_object() || !root["objects"].is_object())
	{
		hb::logger::error("Object shadows: general/config/object_shadows.json needs kinds and objects objects");
		return;
	}

	const nlohmann::json& kinds = root["kinds"];
	const nlohmann::json& entries = root["objects"];

	// One sheet's pixels at a time: every listed object of it, then the next
	load_stopwatch sheet_time;
	load_stopwatch mask_time;
	for (std::uint16_t sheet = 0; sheet < world.object_sheets.size(); sheet++)
	{
		const std::string& entry_path = world.object_sheets[sheet];
		hb::shared::render::image_pixels pixels;
		std::optional<sheet_info> info;
		for (std::size_t index = 0; index < world.objects.size(); index++)
		{
			if (stop.stop_requested())
				return;
			const world_object& object = world.objects[index];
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
				sheet_time.start();
				info = asset_library::get().sheet(entry_path);
				pixels = asset_library::get().sheet_pixels(entry_path);
				sheet_time.stop();
				if (!info || pixels.width == 0 || (info->logical_width != 0 && info->logical_width != info->width))
				{
					hb::logger::warn("Object shadows: sheet {} is missing or high resolution; its objects get no shadow", entry_path);
					break;
				}
			}
			if (object.frame >= info->frames.size())
				continue;
			const hb::shared::sprite::SpriteRect& rect = info->frames[object.frame];
			mask_time.start();
			const shadow_mask mask = build_shadow_mask(cut_picture(pixels, rect), spec);
			mask_time.stop();
			if (mask.width == 0)
				continue;

			shadow_image image;
			image.index = index;
			image.width = mask.width;
			image.height = mask.height;
			image.dx = rect.pivotX + mask.x;
			image.dy = rect.pivotY + mask.y;
			image.alpha_day = alpha_of(kind_defaults, "alpha_day", 140);
			image.alpha_night = alpha_of(kind_defaults, "alpha_night", 70);
			image.alpha_over_player = alpha_of(kind_defaults, "alpha_over_player", image.alpha_day);
			image.alpha_over_player_night = alpha_of(kind_defaults, "alpha_over_player_night", image.alpha_night);
			image.under_objects = kind_defaults.value("under_objects", false);
			plan.images.push_back(image);
			masks.push_back(mask_pixels(mask));
		}
	}
	plan.sheet_ms = sheet_time.ms();
	plan.mask_ms = mask_time.ms();
}

object_shadow_plan prepare_object_shadows(const world_tables& world, const std::stop_token& stop)
{
	object_shadow_plan plan;
	plan.object_count = world.objects.size();
	// A malformed config leaves the objects without shadows; it never ends the client
	std::vector<hb::shared::render::image_pixels> masks;
	try
	{
		build_shadow_images(world, stop, plan, masks);
	}
	catch (const nlohmann::json::exception& ex)
	{
		hb::logger::error("Object shadows: general/config/object_shadows.json is malformed: {}", ex.what());
		plan.images.clear();
		masks.clear();
	}
	pack_shadow_pages(plan, masks);
	return plan;
}

bool install_object_shadows(hb::shared::render::IRenderer& renderer, object_shadow_plan& plan,
	std::chrono::steady_clock::time_point deadline)
{
	std::vector<std::optional<object_shadow>>& table = shadows();
	if (plan.installed == 0)
	{
		unload_object_shadows();
		table.resize(plan.object_count);
	}
	std::vector<std::unique_ptr<hb::shared::render::ITexture>>& pages = shadow_pages();
	const auto started = std::chrono::steady_clock::now();
	// At least one per call, so a frame that reaches this step late still moves it on
	for (bool first = true; plan.installed < plan.images.size() && (first || std::chrono::steady_clock::now() < deadline); first = false)
	{
		const shadow_image& image = plan.images[plan.installed++];
		// Images come in page order: each page is made with its first image, and its pixels freed
		while (pages.size() <= image.page)
		{
			hb::shared::render::image_pixels& pixels = plan.pages[pages.size()];
			pages.emplace_back(renderer.create_texture_from_pixels(pixels));
			pixels = {};
		}
		object_shadow shadow;
		shadow.texture = pages[image.page].get();
		if (!shadow.texture || image.index >= table.size())
			continue;
		shadow.u = image.u;
		shadow.v = image.v;
		shadow.width = image.width;
		shadow.height = image.height;
		shadow.dx = image.dx;
		shadow.dy = image.dy;
		shadow.alpha_day = image.alpha_day;
		shadow.alpha_night = image.alpha_night;
		shadow.alpha_over_player = image.alpha_over_player;
		shadow.alpha_over_player_night = image.alpha_over_player_night;
		shadow.under_objects = image.under_objects;
		table[image.index] = std::move(shadow);
	}
	plan.texture_ms += ms_since(started);
	if (plan.installed < plan.images.size())
		return false;
	hb::logger::log("Object shadows: {} built on {} pages (sheets {:.0f} ms, masks {:.0f} ms, textures {:.0f} ms)",
		plan.images.size(), plan.pages.size(), plan.sheet_ms, plan.mask_ms, plan.texture_ms);
	return true;
}

/// <summary>Draws a built shadow at an object's draw position.</summary>
static void draw_shadow(CGame& game, const object_shadow& shadow, int x, int y, bool over_player)
{
	const bool night = weather_manager::get().is_night();
	const std::uint8_t alpha = over_player ? (night ? shadow.alpha_over_player_night : shadow.alpha_over_player)
		: (night ? shadow.alpha_night : shadow.alpha_day);
	const float w = static_cast<float>(shadow.width);
	const float h = static_cast<float>(shadow.height);
	game.m_Renderer->draw_texture_region(shadow.texture, static_cast<float>(shadow.u), static_cast<float>(shadow.v), w, h,
		static_cast<float>(x + shadow.dx),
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
	shadow_pages().clear();
}

}
