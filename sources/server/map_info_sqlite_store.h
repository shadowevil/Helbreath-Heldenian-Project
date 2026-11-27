#pragma once

#include "db/content_reader.h"

class CMap;

// The map tables are world content: the source is hb::server::db::open_world_content() (db/world_content.h)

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
