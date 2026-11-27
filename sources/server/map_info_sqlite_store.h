#pragma once

#include "db/content_reader.h"

#include <string>

struct sqlite3;
class CMap;

// Database management: the map tables' source, mapinfo.db or world.db by the HH-0144 switch (db/world_content.h)
bool EnsureMapInfoDatabase(hb::server::db::content_source* outDb, std::string& outPath, bool* outCreated);
void CloseMapInfoDatabase(hb::server::db::content_source& db);

// Load all map names from database (returns count, fills mapNames array)
int GetMapNamesFromDatabase(hb::server::db::content_source& db, char mapNames[][11], int maxMaps);

// Load complete map configuration from database into CMap object
bool LoadMapConfig(hb::server::db::content_source& db, const char* map_name, CMap* map);

// Individual loaders (used internally by LoadMapConfig)
bool LoadMapBaseSettings(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapTeleportLocations(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapInitialPoints(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapWaypoints(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapNoAttackAreas(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapNpcAvoidRects(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapSpotMobGenerators(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapFishPoints(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapMineralPoints(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapStrategicPoints(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapEnergySphereCreationPoints(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapEnergySphereGoalPoints(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapStrikePoints(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapItemEvents(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapHeldenianTowers(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapHeldenianGateDoors(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapNpcs(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapApocalypseBoss(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool LoadMapDynamicGate(hb::server::db::content_source& db, const char* map_name, CMap* map);

// Save functions (for admin tools / future use)
bool SaveMapConfig(sqlite3* db, const CMap* map);
bool SaveAllMapConfigs(sqlite3* db, CMap** map_list, int mapCount);

// Utility
bool HasMapInfoRows(hb::server::db::content_source& db, const char* tableName);
