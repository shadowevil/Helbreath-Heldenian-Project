#pragma once

#include "db/content_reader.h"

#include <cstdint>
#include <string>
#include <vector>

struct sqlite3;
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

// Opens the generated gamedata.db (never creates it) after checking its meta against this binary; see
// database_gate.h. *outCreated is always false; it is kept for the existing callers.
bool EnsureGameConfigDatabase(sqlite3** outDb, std::string& outPath, bool* outCreated);
// The source the static-content loaders read (items, NPCs, magic, shops, ... and scaling_profiles): the world
// Schemata connection when hb::server::db::content_from_world is set (HH-0144), else the same gamedata.db handle
// EnsureGameConfigDatabase opens, owned by the source.
// Formulas and the operator tables (admins, permissions, banned list) always go through EnsureGameConfigDatabase.
bool EnsureWorldContentDatabase(hb::server::db::content_source* outDb, std::string& outPath, bool* outCreated);
bool SaveItemConfigs(sqlite3* db, CItem* const* itemList, int maxItems);
bool LoadItemConfigs(hb::server::db::content_source& db, CItem** itemList, int maxItems);
bool LoadActiveMaps(hb::server::db::content_source& db, CGame* game);
bool SaveBannedListConfig(sqlite3* db, const CGame* game);
bool LoadBannedListConfig(sqlite3* db, CGame* game);
bool SaveAdminConfig(sqlite3* db, const CGame* game);
bool LoadAdminConfig(sqlite3* db, CGame* game);
bool SaveCommandPermissions(sqlite3* db, const CGame* game);
bool LoadCommandPermissions(sqlite3* db, CGame* game);
bool SaveNpcConfigs(sqlite3* db, const CGame* game);
bool LoadNpcConfigs(hb::server::db::content_source& db, CGame* game);
bool LoadDropTables(hb::server::db::content_source& db, CGame* game);
bool LoadShopConfigs(hb::server::db::content_source& db, CGame* game);
bool LoadSummonThresholds(hb::server::db::content_source& db, CGame* game);
bool SaveMagicConfigs(sqlite3* db, const CGame* game);
bool LoadMagicConfigs(hb::server::db::content_source& db, CGame* game);
bool SaveSkillConfigs(sqlite3* db, const CGame* game);
bool LoadSkillConfigs(hb::server::db::content_source& db, CGame* game);
bool SaveQuestConfigs(sqlite3* db, const CGame* game);
bool LoadQuestConfigs(hb::server::db::content_source& db, CGame* game);
bool SavePortionConfigs(sqlite3* db, const CGame* game);
bool LoadPortionConfigs(hb::server::db::content_source& db, CGame* game);
bool SaveBuildItemConfigs(sqlite3* db, const CGame* game);
bool LoadBuildItemConfigs(hb::server::db::content_source& db, CGame* game);
bool SaveCrusadeConfig(sqlite3* db, const CGame* game);
bool LoadCrusadeConfig(hb::server::db::content_source& db, CGame* game);
bool LoadCreationItems(hb::server::db::content_source& db, std::vector<creation_item_entry>& out_items);
bool SaveCreationItems(sqlite3* db, const std::vector<creation_item_entry>& items);
bool LoadColorPalette(hb::server::db::content_source& db, std::vector<color_palette_entry>& out_entries);
bool LoadAttributePrefixTypes(hb::server::db::content_source& db, std::vector<attribute_prefix_type_entry>& out);
bool LoadAttributeSecondaryTypes(hb::server::db::content_source& db, std::vector<attribute_secondary_type_entry>& out);
bool HasGameConfigRows(hb::server::db::content_source& db, const char* tableName);
void CloseGameConfigDatabase(sqlite3* db);
// Closes a content source (an owned legacy handle; a borrowed world connection is only let go)
void CloseGameConfigDatabase(hb::server::db::content_source& db);

namespace hb::shared { class formula_engine; }
// Clears the engine and loads the formulas table (gamedata.db; external files later, d-044 amendment).
bool LoadFormulas(sqlite3* db, hb::shared::formula_engine& engine);
// Adds the scaling_profiles rows to the engine (world content); call after LoadFormulas, before validate().
bool LoadScalingProfiles(hb::server::db::content_source& db, hb::shared::formula_engine& engine);
