#pragma once

#include "content_reader.h"

class CMap;

// The map tables are world content: the source is hb::server::db::open_world_content() (db/world_content.h)

// Load complete map configuration from database into CMap object
bool load_map_config(hb::server::db::content_source& db, const char* map_name, CMap* map);

// Individual loaders (used internally by load_map_config)
bool load_map_base_settings(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_teleport_locations(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_initial_points(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_waypoints(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_no_attack_areas(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_npc_avoid_rects(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_spot_mob_generators(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_fish_points(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_mineral_points(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_strategic_points(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_energy_sphere_creation_points(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_energy_sphere_goal_points(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_strike_points(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_item_events(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_heldenian_towers(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_heldenian_gate_doors(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_npcs(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_apocalypse_boss(hb::server::db::content_source& db, const char* map_name, CMap* map);
bool load_map_dynamic_gate(hb::server::db::content_source& db, const char* map_name, CMap* map);
