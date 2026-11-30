#pragma once

#include <cstdint>
#include <string>

class CGame;
namespace hb::server::db { class content_source; }

namespace hb::server::game_boot
{

/// <summary>Sets the tunable defaults (intervals, stat bases, hit ratios, caps) a new game starts with.</summary>
void construct_set_defaults(CGame& game);

/// <summary>Clears the drop tables and the client, map, item and NPC config lists.</summary>
void construct_clear_lists(CGame& game);

/// <summary>Creates the subsystem managers and hands each its game.</summary>
void construct_create_managers(CGame& game);

/// <summary>Clears the magic, skill, notice and build lists and the party table.</summary>
void construct_clear_config_lists(CGame& game);

/// <summary>Zeroes the client and map counters and the war, raid and drop-rate settings.</summary>
void construct_reset_counters(CGame& game);

/// <summary>Frees the previous run's clients, NPCs, maps and config lists.</summary>
void boot_release_world_lists(CGame& game);

/// <summary>Resets the NPC construction points and the crusade war schedule.</summary>
void boot_reset_construction_schedule(CGame& game);

/// <summary>Clears the game-started flag and every content list.</summary>
void boot_clear_content_lists(CGame& game);

/// <summary>Clears the crusade structure tables and the banned list.</summary>
void boot_reset_crusade_and_banned(CGame& game);

/// <summary>Zeroes the counters and map indexes and starts the interval timers at time.</summary>
void boot_reset_counters(CGame& game, uint32_t time);

/// <summary>Applies the server configuration; false when none was loaded.</summary>
bool boot_load_server_config(CGame& game);

/// <summary>Loads the formula files; false when they are refused.</summary>
bool boot_load_formulas(CGame& game);

/// <summary>Loads the banned list, admins and command permissions from player.db; false when unavailable.</summary>
bool boot_load_operator_tables(CGame& game);

/// <summary>Loads the scaling profiles, validates the formulas and fills the level experience table.</summary>
bool boot_load_scaling_and_levels(CGame& game, hb::server::db::content_source& configDb, const std::string& configDbPath);

/// <summary>Resets the shutdown, day or night, crusade and Heldenian state.</summary>
void boot_reset_runtime_state(CGame& game, uint32_t time);

/// <summary>Loads the item, creation item, colour, attribute and build item configs; false when a required one is missing.</summary>
bool boot_load_item_and_build_configs(CGame& game, hb::server::db::content_source& configDb);

/// <summary>Loads the NPC configs and drop tables and warns about NPCs without one; false when a required one is missing.</summary>
bool boot_load_npc_and_drop_configs(CGame& game, hb::server::db::content_source& configDb);

/// <summary>Loads the magic, skill, quest and potion configs; false when a required one is missing.</summary>
bool boot_load_magic_skill_quest_configs(CGame& game, hb::server::db::content_source& configDb);

/// <summary>Logs how many of each content kind were loaded.</summary>
void boot_log_content_counts(CGame& game);

/// <summary>Loads the optional shop, summon threshold and teleport list content and the notice list.</summary>
void boot_load_optional_content(CGame& game, hb::server::db::content_source& configDb, uint32_t time);

/// <summary>Loads the active maps; false when none are configured.</summary>
bool boot_load_active_maps(CGame& game, hb::server::db::content_source& configDb);

/// <summary>Loads each map's configuration, no-attack areas and static NPCs.</summary>
void boot_load_map_configs(CGame& game, hb::server::db::content_source& configDb);

} // namespace hb::server::game_boot
