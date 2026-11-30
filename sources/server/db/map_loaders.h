#pragma once

#include "content_reader.h"

class CMap;

/// <summary>Loads the complete configuration of one map from the world content database into a CMap.</summary>
/// <tags>world content, loader</tags>
/// <remarks>The map tables are world content; the source is hb::server::db::open_world_content() (db/world_content.h). False only when the base settings fail to load: the child tables (teleports, points, waypoints, events, towers and the rest) are non-critical, so a failure there is not reported. The loaders below are the pieces it calls.</remarks>
bool load_map_config(hb::server::db::content_source& db, std::string_view map_name, CMap* map);

bool load_map_base_settings(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_teleport_locations(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_initial_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_waypoints(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_no_attack_areas(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_npc_avoid_rects(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_spot_mob_generators(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_fish_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_mineral_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_strategic_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_energy_sphere_creation_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_energy_sphere_goal_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_strike_points(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_item_events(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_heldenian_towers(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_heldenian_gate_doors(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
/// <summary>Loads nothing and returns true; NPCs are spawned by CGame rather than stored in the CMap.</summary>
/// <remarks>A placeholder for spawning NPCs from the database.</remarks>
bool load_map_npcs(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_apocalypse_boss(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
bool load_map_dynamic_gate(hb::server::db::content_source& db, std::string_view map_name, CMap* map);
