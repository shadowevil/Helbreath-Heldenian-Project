#include "sprite_load_entities.h"

#include "asset_library.h"
#include "game.h"
#include "json.hpp"
#include "log.h"
#include "sprite_builder.h"
#include "sprite_id.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::client
{

/// <summary>One action of an entity: its sheet (a file alias, or the default entry) and, for sheets that hold several sprites, the [first, count] frame sets.</summary>
struct entity_action
{
	std::string name;
	std::string file;
	std::vector<std::pair<int, int>> sets;
};

/// <summary>An entity of entities.json: its folder name, npc_type (-1 for players and pets) and actions in file order.</summary>
struct entity_def
{
	std::string name;
	int npc_type = -1;
	std::vector<entity_action> actions;
};

constexpr std::size_t directions = 8;
constexpr std::size_t npc_poses_per_entity = 7;
constexpr std::size_t body_poses = 12;
constexpr std::size_t cosmetic_poses = 12;
constexpr int npc_first_type = 10;
constexpr int gate_npc_type = 91;
constexpr std::size_t pet_poses = 6;
constexpr int player_body_base = 500;
constexpr int player_body_stride = 15 * 8;
constexpr int pet_stride = 50;
constexpr int cosmetic_pose_stride = 15;

constexpr std::array<std::string_view, 3> player_colours{"black", "white", "yellow"};
constexpr std::array<std::string_view, 4> pet_entities{"pets/angel_strength", "pets/angel_dexterity", "pets/angel_intelligence",
	"pets/angel_magic"};

/// <summary>entities.json read once, in file order (action order is the pose order). Throws std::runtime_error naming
/// the problem when the config is missing, malformed or holds a negative set value; never returns a partial list.</summary>
static std::vector<entity_def> parse_entities()
{
	using ordered_json = nlohmann::ordered_json;
	std::vector<entity_def> entities;
	try
	{
		const ordered_json root = ordered_json::parse(asset_library::get().read_text("general/config/entities.json"));
		for (const auto& [name, node] : root.at("entities").items())
		{
			entity_def entity;
			entity.name = name;
			entity.npc_type = node.value("npc_type", -1);
			for (const auto& [action_name, action_node] : node.at("actions").items())
			{
				entity_action action;
				action.name = action_name;
				action.file = action_node.value("file", std::string{});
				if (action_node.contains("sets"))
				{
					for (const auto& [set_name, range] : action_node.at("sets").items())
					{
						const int first = range.at(0).get<int>();
						const int count = range.at(1).get<int>();
						if (first < 0 || count < 0)
						{
							throw std::runtime_error("negative frame set " + set_name);
						}
						action.sets.emplace_back(first, count);
					}
				}
				entity.actions.push_back(std::move(action));
			}
			entities.push_back(std::move(entity));
		}
	}
	catch (const std::exception& ex)
	{
		throw std::runtime_error(std::string("general/config/entities.json is unusable: ") + ex.what());
	}
	return entities;
}

static const std::vector<entity_def>& entity_defs()
{
	static const std::vector<entity_def> entities = parse_entities();
	return entities;
}

void parse_entity_config()
{
	entity_defs();
}

static const entity_def* find_entity(std::string_view name)
{
	for (const entity_def& entity : entity_defs())
	{
		if (entity.name == name)
		{
			return &entity;
		}
	}
	throw std::runtime_error("entity " + std::string(name) + " is not in general/config/entities.json");
}

/// <summary>The archive entry of an action's sheet.</summary>
static std::string action_entry(const entity_def& entity, const entity_action& action)
{
	return action.file.empty() ? "entities/" + entity.name + "/" + action.name + ".png" : action.file;
}

/// <summary>Fills the 8 slots slot_base .. slot_base + 7 with the 8 directions of a sheet, K = frames / 8 frames each.</summary>
static void load_direction_sprites(CGame& game, std::string_view entry, std::size_t slot_base, bool alpha_effect)
{
	const std::optional<sheet_info> info = asset_library::get().sheet(entry);
	if (!info || info->frames.empty() || info->frames.size() % directions != 0)
	{
		hb::logger::warn("entity sheet {} is missing or does not hold 8 equal directions, its sprites stay empty", entry);
		return;
	}
	const std::size_t per_direction = info->frames.size() / directions;
	for (std::size_t d = 0; d < directions; d++)
	{
		game.m_sprite.set(slot_base + d, make_sheet_sprite(entry, d * per_direction, per_direction, alpha_effect));
	}
}

/// <summary>True when every set of the action lies inside the sheet's frames; logs and returns false otherwise.</summary>
static bool sets_fit_sheet(std::string_view entry, const entity_action& action, const std::optional<sheet_info>& info)
{
	if (!info)
	{
		hb::logger::warn("entity sheet {} is missing, its sprites stay empty", entry);
		return false;
	}
	for (const auto& [first, count] : action.sets)
	{
		if (static_cast<std::size_t>(first) + static_cast<std::size_t>(count) > info->frames.size())
		{
			hb::logger::warn("{} has {} frames, a set [{}, {}] runs past them, its sprites stay empty", entry, info->frames.size(), first, count);
			return false;
		}
	}
	return true;
}

/// <summary>Fills the 8 direction slots of the gate's two-set action: the first set serves directions up to east, the second the rest.</summary>
static void load_gate_sprites(CGame& game, std::string_view entry, const entity_action& action, std::size_t slot_base)
{
	constexpr std::size_t last_first_set_direction = 2;
	if (action.sets.size() != 2 || !sets_fit_sheet(entry, action, asset_library::get().sheet(entry)))
	{
		hb::logger::warn("gate action {} needs two sets inside its sheet {}, its sprites stay empty", action.name, entry);
		return;
	}
	for (std::size_t d = 0; d < directions; d++)
	{
		const auto& [first, count] = action.sets[d <= last_first_set_direction ? 0 : 1];
		game.m_sprite.set(slot_base + d, make_sheet_sprite(entry, static_cast<std::size_t>(first), static_cast<std::size_t>(count), true));
	}
}

void load_npc_sprites(CGame& game, int first_type, int last_type)
{
	for (const entity_def& entity : entity_defs())
	{
		if (entity.npc_type < first_type || entity.npc_type > last_type || entity.npc_type < npc_first_type)
		{
			continue;
		}
		const std::size_t base = static_cast<std::size_t>(sprite_id::Mob)
			+ npc_poses_per_entity * directions * static_cast<std::size_t>(entity.npc_type - npc_first_type);
		if (entity.actions.size() > npc_poses_per_entity)
		{
			hb::logger::warn("entity {} has {} actions, only the first {} have sprite slots", entity.name, entity.actions.size(),
				npc_poses_per_entity);
		}
		for (std::size_t pose = 0; pose < entity.actions.size() && pose < npc_poses_per_entity; pose++)
		{
			const entity_action& action = entity.actions[pose];
			const std::string entry = action_entry(entity, action);
			const std::size_t slot_base = base + pose * directions;
			if (entity.npc_type == gate_npc_type)
			{
				load_gate_sprites(game, entry, action, slot_base);
			}
			else
			{
				load_direction_sprites(game, entry, slot_base, true);
			}
		}
	}
}

void load_player_body_sprites(CGame& game, bool female)
{
	for (std::size_t colour = 0; colour < player_colours.size(); colour++)
	{
		const std::string name = std::string("players/body_") + std::string(player_colours[colour]) + (female ? "_woman" : "_man");
		const entity_def* entity = find_entity(name);
		if (!entity)
		{
			continue;
		}
		const std::size_t body = colour + (female ? player_colours.size() : 0);
		const std::size_t base = static_cast<std::size_t>(player_body_base) + body * static_cast<std::size_t>(player_body_stride);
		for (std::size_t pose = 0; pose < entity->actions.size() && pose < body_poses; pose++)
		{
			load_direction_sprites(game, action_entry(*entity, entity->actions[pose]), base + pose * directions, true);
		}
	}
}

void load_pet_sprites(CGame& game)
{
	for (std::size_t pet = 0; pet < pet_entities.size(); pet++)
	{
		const entity_def* entity = find_entity(pet_entities[pet]);
		if (!entity)
		{
			continue;
		}
		const std::size_t base = static_cast<std::size_t>(sprite_id::TutelaryAngelsPivotPoint) + pet * pet_stride;
		if (entity->actions.size() > pet_poses)
		{
			hb::logger::warn("entity {} has {} actions, only the first {} have sprite slots", entity->name, entity->actions.size(), pet_poses);
		}
		for (std::size_t pose = 0; pose < entity->actions.size() && pose < pet_poses; pose++)
		{
			load_direction_sprites(game, action_entry(*entity, entity->actions[pose]), base + pose * directions, false);
		}
	}
}

/// <summary>Fills the slots of one hair or underwear entity: style g (an action) and pose p (8 sets, one per direction, joined
/// into one sprite) go to slot_base + p + 15 * g.</summary>
static void load_cosmetic_entity(CGame& game, std::string_view entity_name, std::size_t slot_base)
{
	const entity_def* entity = find_entity(entity_name);
	if (!entity)
	{
		return;
	}
	constexpr std::size_t max_styles = static_cast<std::size_t>(sprite_id::HairM - sprite_id::UndiesM) / cosmetic_pose_stride;
	if (entity->actions.size() > max_styles)
	{
		hb::logger::warn("entity {} has {} styles, only the first {} have sprite slots", entity->name, entity->actions.size(), max_styles);
	}
	for (std::size_t style = 0; style < entity->actions.size() && style < max_styles; style++)
	{
		const entity_action& action = entity->actions[style];
		const std::string entry = action_entry(*entity, action);
		if (action.sets.size() < cosmetic_poses * directions)
		{
			hb::logger::warn("{} lists {} sets, {} needed, its sprites stay empty", entry, action.sets.size(), cosmetic_poses * directions);
			continue;
		}
		if (!sets_fit_sheet(entry, action, asset_library::get().sheet(entry)))
		{
			continue;
		}
		for (std::size_t pose = 0; pose < cosmetic_poses; pose++)
		{
			std::vector<std::size_t> frames;
			for (std::size_t d = 0; d < directions; d++)
			{
				const auto& [first, count] = action.sets[pose * directions + d];
				for (int i = 0; i < count; i++)
				{
					frames.push_back(static_cast<std::size_t>(first + i));
				}
			}
			game.m_sprite.set(slot_base + pose + style * cosmetic_pose_stride, make_sheet_sprite(entry, frames, true));
		}
	}
}

void load_player_cosmetic_sprites(CGame& game, bool female)
{
	const std::string_view sex = female ? "_woman" : "_man";
	load_cosmetic_entity(game, std::string("players/underwear") + std::string(sex),
		static_cast<std::size_t>(female ? sprite_id::UndiesW : sprite_id::UndiesM));
	load_cosmetic_entity(game, std::string("players/hair") + std::string(sex),
		static_cast<std::size_t>(female ? sprite_id::HairW : sprite_id::HairM));
}

}
