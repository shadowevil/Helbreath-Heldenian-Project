#pragma once

#include "content_reader.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class CItem;
class CGame;

struct color_palette_entry
{
	uint8_t color_id;
	uint8_t r;
	uint8_t g;
	uint8_t b;
};

struct creation_item_entry
{
	int class_type;    // 0=all, 1=warrior, 2=mage, 3=master
	int item_id;
	int count;
	int item_color;
	int durability;    // 0 = use item's max_durability from config
	int is_equipped;
	int gender_limit;  // 0=any, 1=male only, 2=female only
	int sort_order;
};

/// <summary>One row of the localization table: a dotted snake_case key and its enUS text.</summary>
/// <tags>localization, server text</tags>
struct localization_entry
{
	std::string key;
	std::string text;
};

struct attribute_prefix_type_entry
{
	uint8_t prefix_id;
	uint8_t multiplier;
	uint8_t min_value;
	uint8_t max_value;
};

struct attribute_secondary_type_entry
{
	uint8_t secondary_id;
	uint8_t multiplier;
	uint8_t min_value;
	uint8_t max_value;
};

// The content loaders: every function reads world.db through the content_source it is given
// (hb::server::db::open_world_content(), db/world_content.h).
bool load_item_configs(hb::server::db::content_source& db, CItem** itemList, int maxItems);
bool load_active_maps(hb::server::db::content_source& db, CGame* game);
bool load_npc_configs(hb::server::db::content_source& db, CGame* game);
bool load_drop_tables(hb::server::db::content_source& db, CGame* game);
bool load_shop_configs(hb::server::db::content_source& db, CGame* game);
bool load_summon_thresholds(hb::server::db::content_source& db, CGame* game);
bool load_magic_configs(hb::server::db::content_source& db, CGame* game);
bool load_skill_configs(hb::server::db::content_source& db, CGame* game);
/// <summary>Replaces the requested config sets with a validated snapshot of their names.</summary>
bool reload_localized_configs(hb::server::db::content_source& db, CGame& game, bool magic, bool skills, bool npcs);
bool load_quest_configs(hb::server::db::content_source& db, CGame* game);
bool load_portion_configs(hb::server::db::content_source& db, CGame* game);
bool load_build_item_configs(hb::server::db::content_source& db, CGame* game);
bool load_crusade_config(hb::server::db::content_source& db, CGame* game);
bool load_creation_items(hb::server::db::content_source& db, std::vector<creation_item_entry>& out_items);
bool load_color_palette(hb::server::db::content_source& db, std::vector<color_palette_entry>& out_entries);
bool load_attribute_prefix_types(hb::server::db::content_source& db, std::vector<attribute_prefix_type_entry>& out);
bool load_attribute_secondary_types(hb::server::db::content_source& db, std::vector<attribute_secondary_type_entry>& out);
/// <summary>Reads the localization table into out, ordered by key; returns false when it cannot be read.</summary>
/// <tags>localization, server text, world content</tags>
bool load_localization(hb::server::db::content_source& db, std::vector<localization_entry>& out);
bool has_game_config_rows(hb::server::db::content_source& db, std::string_view tableName);

namespace hb::shared { class formula_engine; }
// Adds the scaling_profiles rows to the engine (world content); call after hb::server::load_formula_files
// (formula_files.h), before validate().
bool load_scaling_profiles(hb::server::db::content_source& db, hb::shared::formula_engine& engine);
