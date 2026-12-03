#include "world_art.h"

#include "asset_library.h"
#include "game.h"
#include "json.hpp"
#include "log.h"
#include "sprite_builder.h"
#include "sprite_id.h"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <limits>
#include <map>
#include <string_view>

namespace hb::client
{

/// <summary>Tiles per tile sheet: tiles.json numbers its tiles across the sheets, tile id / 3600 is the sheet.</summary>
constexpr int tiles_per_sheet = 3600;
/// <summary>The old interior sheets (sinside1, 70..96) were loaded without night darkening; the rooms made from them keep that.</summary>
constexpr int interior_first_map_sheet = 70;
constexpr int interior_last_map_sheet = 96;
/// <summary>Map file sprite numbers and frames are shorts; anything outside this is malformed config.</summary>
constexpr int max_map_number = std::numeric_limits<std::int16_t>::max();

/// <summary>A config of general/config parsed; a discarded value, with an error logged, when it is missing or malformed.</summary>
static nlohmann::json read_config(std::string_view name)
{
	const std::string path = "general/config/" + std::string(name);
	try
	{
		nlohmann::json root = nlohmann::json::parse(asset_library::get().read_text(path), nullptr, false);
		if (root.is_discarded() || !root.is_object())
		{
			hb::logger::error("World art: {} is not a JSON object", path);
			return nlohmann::json(nlohmann::json::value_t::discarded);
		}
		return root;
	}
	catch (const std::exception& ex)
	{
		hb::logger::error("World art: cannot read {}: {}", path, ex.what());
		return nlohmann::json(nlohmann::json::value_t::discarded);
	}
}

/// <summary>A map sprite number written as a JSON key ("353"); -1 when it is not one.</summary>
static int map_sheet_of(const std::string& key)
{
	int value = 0;
	for (const char c : key)
	{
		if (c < '0' || c > '9')
			return -1;
		value = value * 10 + (c - '0');
		if (value > max_map_number)
			return -1;
	}
	return key.empty() ? -1 : value;
}

/// <summary>Calls visit(first_map_frame, count, first_target) for each well-formed run [first, count, target] of a run list;
/// false when one is malformed.</summary>
template <typename visit_run>
static bool for_each_run(const nlohmann::json& runs, const visit_run& visit)
{
	if (!runs.is_array())
		return false;
	for (const nlohmann::json& run : runs)
	{
		if (!run.is_array() || run.size() != 3 || !run[0].is_number_integer() || !run[1].is_number_integer() || !run[2].is_number_integer())
			return false;
		const int first = run[0].get<int>();
		const int count = run[1].get<int>();
		const int target = run[2].get<int>();
		if (first < 0 || count < 0 || target < 0 || first + count > max_map_number)
			return false;
		visit(first, count, target);
	}
	return true;
}

world_art& world_art::get()
{
	static world_art instance;
	return instance;
}

static void set_ground(world_tables& tables, int map_sheet, int map_frame, ground_ref ref)
{
	if (static_cast<std::size_t>(map_sheet) >= tables.ground.size())
		tables.ground.resize(map_sheet + 1);
	std::vector<ground_ref>& frames = tables.ground[map_sheet];
	if (static_cast<std::size_t>(map_frame) >= frames.size())
		frames.resize(map_frame + 1, ground_ref{world_art::no_slot, 0});
	frames[map_frame] = ref;
}

static bool parse_tiles(world_tables& tables, std::uint16_t& next_slot)
{
	const nlohmann::json root = read_config("tiles.json");
	if (root.is_discarded())
		return false;
	const nlohmann::json& sheets = root.value("sheets", nlohmann::json::array());
	const nlohmann::json& ids = root.value("ids", nlohmann::json::object());
	if (!sheets.is_array() || !ids.is_object())
	{
		hb::logger::error("World art: tiles.json needs a sheets array and an ids object");
		return false;
	}
	const std::uint16_t first_slot = next_slot;
	for (const nlohmann::json& sheet : sheets)
	{
		if (!sheet.is_string())
		{
			hb::logger::error("World art: tiles.json sheets holds a non-string");
			return false;
		}
		tables.sheets.push_back(world_sheet{next_slot++, sheet.get<std::string>(), true});
	}
	const int sheet_count = static_cast<int>(sheets.size());
	for (const auto& [key, runs] : ids.items())
	{
		const int map_sheet = map_sheet_of(key);
		const bool ok = map_sheet >= 0 && for_each_run(runs, [&](int first, int count, int first_tile)
		{
			for (int i = 0; i < count; i++)
			{
				const int tile = first_tile + i;
				if (tile / tiles_per_sheet >= sheet_count)
					continue;
				set_ground(tables, map_sheet, first + i, ground_ref{static_cast<std::uint16_t>(first_slot + tile / tiles_per_sheet),
					static_cast<std::uint16_t>(tile % tiles_per_sheet)});
			}
		});
		if (!ok)
		{
			hb::logger::error("World art: tiles.json ids[\"{}\"] is malformed", key);
			return false;
		}
	}
	return true;
}

static bool parse_rooms(world_tables& tables, std::uint16_t& next_slot)
{
	const nlohmann::json root = read_config("rooms.json");
	if (root.is_discarded())
		return false;
	const nlohmann::json& rooms = root.value("rooms", nlohmann::json::object());
	if (!rooms.is_object())
	{
		hb::logger::error("World art: rooms.json needs a rooms object");
		return false;
	}
	for (const auto& [name, room] : rooms.items())
	{
		const nlohmann::json& ids = room.value("ids", nlohmann::json::object());
		if (!ids.is_object())
		{
			hb::logger::error("World art: rooms.json room {} has no ids object", name);
			return false;
		}
		const std::uint16_t slot = next_slot++;
		bool interior = true;
		for (const auto& [key, runs] : ids.items())
		{
			const int map_sheet = map_sheet_of(key);
			interior = interior && map_sheet >= interior_first_map_sheet && map_sheet <= interior_last_map_sheet;
			const bool ok = map_sheet >= 0 && for_each_run(runs, [&](int first, int count, int first_frame)
			{
				for (int i = 0; i < count; i++)
					set_ground(tables, map_sheet, first + i, ground_ref{slot, static_cast<std::uint16_t>(first_frame + i)});
			});
			if (!ok)
			{
				hb::logger::error("World art: rooms.json room {} ids[\"{}\"] is malformed", name, key);
				return false;
			}
		}
		const bool alpha_effect = !interior;
		tables.sheets.push_back(world_sheet{slot, "world/rooms/" + name + ".png", alpha_effect});
		const nlohmann::json& variants = room.value("variants", nlohmann::json::object());
		if (variants.is_object() && variants.contains("holiday") && variants["holiday"].is_string())
		{
			const std::uint16_t holiday_slot = static_cast<std::uint16_t>(slot + world_art::holiday_slot_offset);
			tables.sheets.push_back(world_sheet{holiday_slot, variants["holiday"].get<std::string>(), alpha_effect});
			tables.holiday_swaps.emplace_back(slot, holiday_slot);
		}
	}
	return true;
}

static bool parse_objects(world_tables& tables, std::uint16_t& next_slot)
{
	const nlohmann::json root = read_config("objects.json");
	if (root.is_discarded())
		return false;
	const nlohmann::json& sheets = root.value("sheets", nlohmann::json::array());
	const nlohmann::json& objects = root.value("objects", nlohmann::json::object());
	if (!sheets.is_array() || !objects.is_object())
	{
		hb::logger::error("World art: objects.json needs a sheets array and an objects object");
		return false;
	}
	const std::uint16_t first_slot = next_slot;
	for (const nlohmann::json& sheet : sheets)
	{
		if (!sheet.is_string())
		{
			hb::logger::error("World art: objects.json sheets holds a non-string");
			return false;
		}
		tables.object_sheets.push_back(sheet.get<std::string>());
		tables.sheets.push_back(world_sheet{next_slot++, tables.object_sheets.back(), true});
	}

	std::map<std::string, std::uint16_t, std::less<>> id_of_name;
	std::vector<std::string> low_detail_names;
	for (const auto& [name, entry] : objects.items())
	{
		const nlohmann::json& pair = entry.value("id", nlohmann::json::array());
		const int sheet = entry.value("sheet", -1);
		const int frame = entry.value("frame", -1);
		if (!pair.is_array() || pair.size() != 2 || !pair[0].is_number_integer() || !pair[1].is_number_integer()
			|| sheet < 0 || sheet >= static_cast<int>(sheets.size()) || frame < 0 || frame > max_map_number)
		{
			hb::logger::error("World art: objects.json object {} is malformed", name);
			return false;
		}
		const int map_sheet = pair[0].get<int>();
		const int map_frame = pair[1].get<int>();
		if (map_sheet <= 0 || map_sheet > max_map_number || map_frame < 0 || map_frame > max_map_number)
		{
			hb::logger::error("World art: objects.json object {} has a bad map pair", name);
			return false;
		}
		if (tables.objects.size() >= std::numeric_limits<std::uint16_t>::max())
		{
			hb::logger::error("World art: objects.json has too many objects");
			return false;
		}

		world_object object;
		object.name = name;
		object.sheet = static_cast<std::uint16_t>(sheet);
		object.slot = static_cast<std::uint16_t>(first_slot + sheet);
		object.frame = static_cast<std::uint16_t>(frame);
		object.map_sheet = static_cast<std::int16_t>(map_sheet);
		object.map_frame = static_cast<std::int16_t>(map_frame);
		object.min_detail = static_cast<std::uint8_t>(std::clamp(entry.value("min_detail", 0), 0, 255));
		object.is_tree = entry.value("kind", std::string()) == "tree";
		object.fade_over_player = entry.value("fade_over_player", false);
		tables.objects.push_back(std::move(object));
		low_detail_names.push_back(entry.value("low_detail", std::string()));

		const std::uint16_t id = static_cast<std::uint16_t>(tables.objects.size());
		id_of_name.emplace(name, id);
		if (static_cast<std::size_t>(map_sheet) >= tables.object_ids.size())
			tables.object_ids.resize(map_sheet + 1);
		std::vector<std::uint16_t>& frames = tables.object_ids[map_sheet];
		if (static_cast<std::size_t>(map_frame) >= frames.size())
			frames.resize(map_frame + 1, 0);
		frames[map_frame] = id;
	}

	for (std::size_t i = 0; i < tables.objects.size(); i++)
	{
		if (low_detail_names[i].empty())
			continue;
		const auto found = id_of_name.find(low_detail_names[i]);
		if (found == id_of_name.end())
		{
			hb::logger::warn("World art: object {} names an unknown low_detail object {}", tables.objects[i].name, low_detail_names[i]);
			continue;
		}
		tables.objects[i].low_detail = found->second;
	}
	return true;
}

bool world_art::parse(world_tables& out)
{
	out = world_tables{};
	std::uint16_t next_slot = 0;
	if (!parse_tiles(out, next_slot) || !parse_rooms(out, next_slot) || !parse_objects(out, next_slot))
		return false;
	if (next_slot > holiday_slot_offset)
	{
		hb::logger::error("World art: {} sheets reach the holiday slots at {}", next_slot, holiday_slot_offset);
		return false;
	}
	hb::logger::log("World art: {} sheets, {} objects, {} holiday rooms", next_slot, out.objects.size(), out.holiday_swaps.size());
	return true;
}

void world_art::install(CGame& game, const world_tables& tables)
{
	m_tables = tables;
	for (const world_sheet& sheet : m_tables.sheets)
		game.m_tile_spr.set(sheet.slot, make_whole_sheet_sprite(sheet.entry, sheet.alpha_effect));
}

ground_ref world_art::ground(int map_sheet, int map_frame) const
{
	if (map_sheet < 0 || map_frame < 0 || static_cast<std::size_t>(map_sheet) >= m_tables.ground.size())
		return ground_ref{no_slot, 0};
	const std::vector<ground_ref>& frames = m_tables.ground[map_sheet];
	return static_cast<std::size_t>(map_frame) < frames.size() ? frames[map_frame] : ground_ref{no_slot, 0};
}

std::uint16_t world_art::object_id(int map_sheet, int map_frame) const
{
	if (map_sheet <= 0 || map_frame < 0 || static_cast<std::size_t>(map_sheet) >= m_tables.object_ids.size())
		return 0;
	const std::vector<std::uint16_t>& frames = m_tables.object_ids[map_sheet];
	return static_cast<std::size_t>(map_frame) < frames.size() ? frames[map_frame] : 0;
}

const world_object* world_art::object(std::uint16_t id) const
{
	return id > 0 && id <= m_tables.objects.size() ? &m_tables.objects[id - 1] : nullptr;
}

void load_dynamic_object_sprites(CGame& game)
{
	using hb::client::sprite_id::ItemDynamicPivotPoint;
	game.m_sprite.set(ItemDynamicPivotPoint + 0, make_whole_sheet_sprite("world/dynamic_objects/fish.png", false));
	game.m_sprite.set(ItemDynamicPivotPoint + 1, make_whole_sheet_sprite("world/dynamic_objects/mineral.png", false));
	game.m_sprite.set(ItemDynamicPivotPoint + 2, make_whole_sheet_sprite("world/dynamic_objects/flag.png", false));
}

}
