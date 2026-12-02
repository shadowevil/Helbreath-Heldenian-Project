#include "game_boot.h"
#include "game.h"
#include "common_types.h"
#include "time_utils.h"
#include "formula_files.h"
#include "operator_store.h"
#include "db/player_store.h"
#include "db/world_loaders.h"
#include "db/map_loaders.h"
#include "db/logistics_log.h"
#include "db/world_content.h"
#include "config_distribution.h"
#include "player_progression.h"
#include "notice_manager.h"
#include "server_config.h"
#include "entity_manager.h"
#include "fishing_manager.h"
#include "mining_manager.h"
#include "crafting_manager.h"
#include "quest_manager.h"
#include "guild_manager.h"
#include "delay_event_manager.h"
#include "dynamic_object_manager.h"
#include "loot_manager.h"
#include "combat_manager.h"
#include "item_manager.h"
#include "magic_manager.h"
#include "skill_manager.h"
#include "war_manager.h"
#include "status_effect_manager.h"
#include "regen_manager.h"
#include "party_manager.h"
#include "login_server.h"
#include "log.h"
#include "server_log_channels.h"
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <filesystem>
#include <utility>

using namespace hb::shared::net;
using namespace hb::server::net;
using namespace hb::server::config;
using namespace hb::shared::action;
using namespace hb::shared::direction;
using namespace hb::shared::item;
using hb::log_channel;
using namespace hb::server::npc;
using namespace hb::server::skill;
using namespace hb::server::msg;

namespace hb::server::game_boot
{

void construct_set_defaults(CGame& game)
{
	game.m_client_timeout = ClientTimeout;
	game.m_stamina_regen_interval = SpUpTime;
	game.m_poison_damage_interval = PoisonTime;
	game.m_health_regen_interval = HpUpTime;
	game.m_mana_regen_interval = MpUpTime;
	game.m_hunger_consume_interval = HungerTime;
	game.m_summon_creature_duration = SummonTime;
	game.m_autosave_interval = AutoSaveTime;

	game.m_base_stat_value = 10;
	game.m_max_creation_stat_value = 4;
	game.m_creation_stat_points = 10;
	game.m_base_stat_total = game.m_base_stat_value * 6 + game.m_creation_stat_points;
	game.m_levelup_stat_gain = TotalLevelUpPoint;
	game.m_max_level = hb::shared::limits::PlayerMaxLevel;
	game.m_max_stat_value = 0; // Calculated after config load

	game.m_minimum_hit_ratio = MinimumHitRatio;
	game.m_maximum_hit_ratio = MaximumHitRatio;

	game.m_nighttime_duration = NightTime;
	game.m_grand_magic_mana_consumption = GmgManaConsumeUnit;
	game.m_max_summon_points = MaxSummonPoints;
	game.m_max_bank_items = hb::shared::limits::DefaultBankItems; // Default soft cap
}

void construct_clear_lists(CGame& game)
{
	game.m_is_drop_table_available = false;
	game.m_drop_tables.clear();

	for(int i = 0; i < MaxClients; i++)
		game.m_client_list[i] = 0;

	for(int i = 0; i < MaxMaps; i++)
		game.m_map_list[i] = 0;

	for(int i = 0; i < MaxItemTypes; i++)
		game.m_item_config_list[i] = 0;

	for(int i = 0; i < MaxNpcTypes; i++)
		game.m_npc_config_list[i] = 0;
}

void construct_create_managers(CGame& game)
{
	game.m_entity_manager = new CEntityManager();

	// get reference to EntityManager's entity array for backward compatibility
	// This allows existing code to access entities via m_npc_list
	game.m_npc_list = game.m_entity_manager->get_entity_array();
	game.m_entity_manager->set_map_list(game.m_map_list, MaxMaps);
	game.m_entity_manager->set_game(&game);

	game.m_fishing_manager = new FishingManager();
	game.m_fishing_manager->set_game(&game);
	game.m_mining_manager = new MiningManager();
	game.m_mining_manager->set_game(&game);
	game.m_crafting_manager = new CraftingManager();
	game.m_crafting_manager->set_game(&game);
	game.m_quest_manager = new QuestManager();
	game.m_quest_manager->set_game(&game);
	game.m_guild_manager = new GuildManager();
	game.m_guild_manager->set_game(&game);
	game.m_delay_event_manager = new DelayEventManager();
	game.m_delay_event_manager->set_game(&game);
	game.m_delay_event_manager->init_arrays();
	game.m_dynamic_object_manager = new DynamicObjectManager();
	game.m_dynamic_object_manager->set_game(&game);
	game.m_dynamic_object_manager->init_arrays();
	game.m_loot_manager = new LootManager();
	game.m_loot_manager->set_game(&game);
	game.m_combat_manager = new CombatManager();
	game.m_item_manager = new ItemManager();
	game.m_magic_manager = new MagicManager();
	game.m_skill_manager = new SkillManager();
	game.m_war_manager = new WarManager();
	game.m_status_effect_manager = new StatusEffectManager();
	game.m_regen_manager = new RegenManager();
	game.m_combat_manager->set_game(&game);
	game.m_item_manager->set_game(&game);
	game.m_magic_manager->set_game(&game);
	game.m_skill_manager->set_game(&game);
	game.m_war_manager->set_game(&game);
	game.m_status_effect_manager->set_game(&game);
	game.m_regen_manager->set_game(&game);
}

void construct_clear_config_lists(CGame& game)
{
	int x;

	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++)
		game.m_magic_config_list[i] = 0;

	for(int i = 0; i < hb::shared::limits::MaxSkillType; i++)
		game.m_skill_config_list[i] = 0;

	for(auto& notice : game.m_notice_msg_list)
		notice.clear();


	for(int i = 0; i < hb::shared::limits::MaxBuildItems; i++)
		game.m_build_item_list[i] = 0;

	for(int i = 0; i < MaxClients; i++) {
		game.m_party_info[i].total_members = 0;
		for (x = 0; x < hb::shared::limits::MaxPartyMembers; x++)
			game.m_party_info[i].index[x] = 0;
	}
}

void construct_reset_counters(CGame& game)
{
	game.m_total_clients = 0;
	game.m_max_clients = 0;
	game.m_total_maps = 0;

	game.m_total_game_server_clients = 0;
	game.m_total_game_server_max_clients = 0;

	game.m_max_user_sys_time.hour = 0;
	game.m_max_user_sys_time.minute = 0;

	game.m_is_server_shutdown = false;
	game.m_shutdown_code = 0;

	game.m_middleland_map_index = -1;
	game.m_aresden_occupy_tiles = 0;
	game.m_elvine_occupy_tiles = 0;

	game.m_cur_msgs = 0;
	game.m_max_msgs = 0;

	game.m_city_status[1].crimes = 0;
	game.m_city_status[1].funds = 0;
	game.m_city_status[1].wins = 0;

	game.m_city_status[2].crimes = 0;
	game.m_city_status[2].funds = 0;
	game.m_city_status[2].wins = 0;

	game.m_auto_rebooting_count = 0;
	game.m_enemy_kill_mode = false;
	game.m_enemy_kill_adjust = 1;
	game.m_raid_time_monday = 0;
	game.m_raid_time_tuesday = 0;
	game.m_raid_time_wednesday = 0;
	game.m_raid_time_thursday = 0;
	game.m_raid_time_friday = 0;
	game.m_raid_time_saturday = 0;
	game.m_raid_time_sunday = 0;
	game.m_char_point_limit = 0;
	game.m_slate_success_rate = 0;
	game.m_force_recall_time = 0;
	game.m_primary_drop_rate = 1.0f;    // 1.0 = normal (10% base), 1.5 = 150%, etc.
	game.m_gold_drop_rate = 1.0f;       // 1.0 = normal (30% base), 1.5 = 150%, etc.
	game.m_secondary_drop_rate = 1.0f;  // 1.0 = normal (5% base), 1.5 = 150%, etc.

	game.m_received_item_list = false;
}

void boot_release_world_lists(CGame& game)
{
	for(int i = 0; i < MaxClients + 1; i++)
		game.m_client_shortcut[i] = 0;

	for(int i = 0; i < MaxClients; i++)
	{
		delete game.m_client_list[i];
		game.m_client_list[i] = nullptr;
	}

	// NPCs live in the entity manager's array; it deletes them and resets its own bookkeeping.
	game.m_entity_manager->clear_all();

	for(int i = 0; i < MaxMaps; i++)
	{
		delete game.m_map_list[i];
		game.m_map_list[i] = nullptr;
	}

	for(int i = 0; i < MaxItemTypes; i++)
		if (game.m_item_config_list[i] != 0) delete game.m_item_config_list[i];

	for(int i = 0; i < MaxNpcTypes; i++)
		if (game.m_npc_config_list[i] != 0) delete game.m_npc_config_list[i];

	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++)
		if (game.m_magic_config_list[i] != 0) delete game.m_magic_config_list[i];

	for(int i = 0; i < hb::shared::limits::MaxSkillType; i++)
		if (game.m_skill_config_list[i] != 0) delete game.m_skill_config_list[i];


	for(int i = 0; i < hb::shared::limits::MaxBuildItems; i++)
		if (game.m_build_item_list[i] != 0) delete game.m_build_item_list[i];
}

void boot_reset_construction_schedule(CGame& game)
{
	for(int i = 0; i < MaxNpcTypes; i++)
		game.m_npc_construction_point[i] = 0;

	for(int i = 0; i < MaxSchedule; i++) {
		game.m_crusade_war_schedule[i].day = -1;
		game.m_crusade_war_schedule[i].hour = -1;
		game.m_crusade_war_schedule[i].minute = -1;
	}

	game.m_npc_construction_point[1] = 100;
	game.m_npc_construction_point[2] = 100;
	game.m_npc_construction_point[3] = 100;
	game.m_npc_construction_point[4] = 100;
	game.m_npc_construction_point[5] = 100;
	game.m_npc_construction_point[6] = 100;

	game.m_npc_construction_point[43] = 1000; // LWB
	game.m_npc_construction_point[44] = 2000; // GHK
	game.m_npc_construction_point[45] = 3000; // GHKABS
	game.m_npc_construction_point[46] = 2000;
	game.m_npc_construction_point[47] = 3000;
	game.m_npc_construction_point[51] = 1500; // Catapult
}

void boot_clear_content_lists(CGame& game)
{
	game.m_is_game_started = false;

	for(int i = 0; i < MaxClients; i++)
		game.m_client_list[i] = 0;

	for(int i = 0; i < MaxMaps; i++)
		game.m_map_list[i] = 0;

	for(int i = 0; i < MaxItemTypes; i++)
		game.m_item_config_list[i] = 0;

	for(int i = 0; i < MaxNpcTypes; i++)
		game.m_npc_config_list[i] = 0;

	for(int i = 0; i < MaxNpcs; i++)
		game.m_npc_list[i] = 0;

	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++)
		game.m_magic_config_list[i] = 0;

	for(int i = 0; i < hb::shared::limits::MaxSkillType; i++)
		game.m_skill_config_list[i] = 0;

	for(auto& notice : game.m_notice_msg_list)
		notice.clear();


	for(int i = 0; i < hb::shared::limits::MaxBuildItems; i++)
		game.m_build_item_list[i] = 0;
}

void boot_reset_crusade_and_banned(CGame& game)
{
	for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++) {
		std::memset(game.m_crusade_structures[i].map_name, 0, sizeof(game.m_crusade_structures[i].map_name));
		game.m_crusade_structures[i].type = 0;
		game.m_crusade_structures[i].x = 0;
		game.m_crusade_structures[i].y = 0;
	}

	for(int i = 0; i < MaxBanned; i++) {
		std::memset(game.m_banned_list[i].banned_ip_address, 0, sizeof(game.m_banned_list[i].banned_ip_address));
	}

	for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++) {
		game.m_middle_crusade_structure_info[i].type = 0;
		game.m_middle_crusade_structure_info[i].side = 0;
		game.m_middle_crusade_structure_info[i].x = 0;
		game.m_middle_crusade_structure_info[i].y = 0;
	}
	game.m_total_middle_crusade_structures = 0;
}

void boot_reset_counters(CGame& game, uint32_t time)
{
	game.m_notice_data = 0;

	game.m_total_clients = 0;
	game.m_max_clients = 0;
	game.m_total_maps = 0;

	game.m_total_game_server_clients = 0;
	game.m_total_game_server_max_clients = 0;

	game.m_max_user_sys_time.hour = 0;
	game.m_max_user_sys_time.minute = 0;

	game.m_is_server_shutdown = false;
	game.m_shutdown_code = 0;

	game.m_middleland_map_index = -1;
	game.m_aresden_map_index = -1;
	game.m_elvine_map_index = -1;
	game.m_godh_map_index = -1;
	game.m_bt_field_map_index = -1;

	game.m_aresden_occupy_tiles = 0;
	game.m_elvine_occupy_tiles = 0;

	game.m_cur_msgs = 0;
	game.m_max_msgs = 0;

	game.m_city_status[1].crimes = 0;
	game.m_city_status[1].funds = 0;
	game.m_city_status[1].wins = 0;

	game.m_city_status[2].crimes = 0;
	game.m_city_status[2].funds = 0;
	game.m_city_status[2].wins = 0;

	game.m_strategic_status = 0;

	game.m_collected_mana[0] = 0;
	game.m_collected_mana[1] = 0;
	game.m_collected_mana[2] = 0;

	game.m_aresden_mana = 0;
	game.m_elvine_mana = 0;

	if (game.m_fishing_manager != nullptr) game.m_fishing_manager->m_fish_time = time;
	game.m_special_event_time = game.m_weather_time = game.m_equip_validation_time = game.m_game_time_1 =
		game.m_game_time_2 = game.m_game_time_3 = game.m_game_time_4 = game.m_game_time_6 = time;

	game.m_is_special_event_time = false;
}

bool boot_load_server_config(CGame& game)
{
	// server.json + server.local.json: loaded by wmain at boot; an auto-reboot re-reads them and keeps the running
	// config when they are refused
	if (game.m_loaded_server_config.document.empty())
	{
		hb::logger::error("Cannot start server: no server configuration was loaded");
		return false;
	}
	if (!game.m_server_config_fresh)
	{
		if (auto reloaded = reload_server_config_files(game.m_loaded_server_config))
			game.m_loaded_server_config = std::move(*reloaded);
	}
	game.m_server_config_fresh = false;
	hb::server::config::apply_server_config(game, game.m_loaded_server_config.values);
	return true;
}

bool boot_load_formulas(CGame& game)
{
	// The formula files (d-044 amendment); the scaling profiles join them from world.db below
	if (!hb::server::load_formula_files(std::filesystem::path(hb::server::formulas_folder), game.m_formula_engine))
	{
		hb::logger::error("Cannot start server: the formula files were refused (see the error above)");
		return false;
	}
	return true;
}

bool boot_load_operator_tables(CGame& game)
{
	// The operator tables: player.db, through database_set's player connection (HH-0146)
	{
		hb::server::db::player_db* operator_db = hb::server::db::open_player_database();
		if (operator_db == nullptr) {
			hb::logger::error("Cannot start server: the player database is unavailable");
			return false;
		}
		if (!load_banned_list_config(operator_db, &game)) {
			hb::logger::error("Cannot start server: banned list unavailable in {}", hb::server::db::player_database_file());
			return false;
		}
		load_admin_config(operator_db, &game);
		load_command_permissions(operator_db, &game);
	}
	return true;
}

bool boot_load_scaling_and_levels(CGame& game, hb::server::db::content_source& configDb, const std::string& configDbPath)
{
	if (!load_scaling_profiles(configDb, game.m_formula_engine))
	{
		hb::logger::error("Cannot start server: scaling_profiles unreadable in {}", configDbPath);
		return false;
	}

	auto vr = game.m_formula_engine.validate();
	if (!vr.success)
	{
		hb::logger::error("Formula validation failed. Press Enter to exit...");
		std::string dummy;
		std::getline(std::cin, dummy);
		return false;
	}

	for (int i = 1; i < level_exp_table_size; i++)
		game.m_level_exp_table[i] = hb::server::player_progression::get_level_exp(game, i);
	return true;
}

void boot_reset_runtime_state(CGame& game, uint32_t time)
{
	hb::time::local_time SysTime{};

	game.m_on_exit_process = false;
	game.m_shutdown_start_time = 0;
	game.m_shutdown_delay_ms = 0;
	game.m_shutdown_next_milestone = 0;
	game.m_shutdown_message[0] = '\0';

	for(int i = 0; i <= 100; i++) {
		game.m_skill_progress_threshold[i] = game.m_skill_manager->calc_skill_ssn_point(i);
	}

	SysTime = hb::time::local_time::now();
	if (SysTime.minute >= game.m_nighttime_duration)
		game.m_day_or_night = 2;
	else game.m_day_or_night = 1;

	game.m_notice_data = 0;
	game.m_notice_data_size = 0;

	game.m_map_sector_info_time = time;
	game.m_map_sector_info_update_count = 0;

	game.m_crusade_count = 0;
	game.m_is_crusade_mode = false;
	game.m_is_apocalypse_mode = false;
	game.m_crusade_guid = 0;
	game.m_crusade_winner_side = 0;
	game.m_last_crusade_winner = 0;
	game.m_last_heldenian_winner = 0;
	game.m_last_crusade_date = -1;
	game.m_final_shutdown_count = 0;
	// 2.20 set this only on the one game server named in WarSchedule.cfg; this server holds every map, so it always
	// runs the events.crusade schedule (HH-0260).
	game.m_is_crusade_war_starter = true;
	game.m_latest_crusade_date = -1;

	game.m_heldenian_initiated = false;
	game.m_heldenian_type = false;
	game.m_is_heldenian_mode = false;
	game.m_heldenian_running = false;
	game.m_heldenian_aresden_left_tower = 0;
	game.m_heldenian_mode_type = -1;
	game.m_last_heldenian_winner = -1;
	game.m_heldenian_aresden_left_tower = 0;
	game.m_heldenian_elvine_left_tower = 0;
	game.m_heldenian_aresden_dead = 0;
	game.m_heldenian_elvine_dead = 0;
}

bool boot_load_item_and_build_configs(CGame& game, hb::server::db::content_source& configDb)
{
	game.m_is_item_available = false;
	if (has_game_config_rows(configDb, "items")) {
		game.m_is_item_available = load_item_configs(configDb, game.m_item_config_list, MaxItemTypes);
	}
	if (!game.m_is_item_available) {
		hb::logger::error("Cannot start server: item configs missing in world.db");
		return false;
	}

	// Load character creation items (optional — empty table means no starter items)
	if (has_game_config_rows(configDb, "character_creation_items")) {
		load_creation_items(configDb, game.m_creation_items);
	}
	if (game.m_creation_items.empty()) {
		hb::logger::warn("No character creation items configured in world.db");
	}

	// Load color palette (optional — migration script seeds the table)
	if (has_game_config_rows(configDb, "color_palette")) {
		load_color_palette(configDb, game.m_color_palette);
	}
	if (game.m_color_palette.empty()) {
		hb::logger::warn("No color palette entries found in world.db");
	}

	// Load attribute type multipliers (optional — migration script seeds the tables)
	if (has_game_config_rows(configDb, "attribute_prefix_types")) {
		load_attribute_prefix_types(configDb, game.m_attribute_prefix_types);
	}
	if (has_game_config_rows(configDb, "attribute_secondary_types")) {
		load_attribute_secondary_types(configDb, game.m_attribute_secondary_types);
	}
	hb::server::config_distribution::build_multiplier_lookup(game);

	// The server's text, sent to clients as the Localization config set; a missing key shows as the key
	if (!load_localization(configDb, game.m_localization)) {
		hb::logger::error("Cannot start server: the localization table cannot be read from world.db");
		return false;
	}
	if (game.m_localization.empty()) {
		hb::logger::warn("No localization entries found in world.db");
	}

	game.m_is_build_item_available = false;
	if (has_game_config_rows(configDb, "builditem_configs")) {
		game.m_is_build_item_available = load_build_item_configs(configDb, &game);
	}
	if (!game.m_is_build_item_available) {
		hb::logger::error("Cannot start server: build item configs missing in world.db");
		return false;
	}
	return true;
}

bool boot_load_npc_and_drop_configs(CGame& game, hb::server::db::content_source& configDb)
{
	hb::server::config_distribution::build_magic_manual_index(game);

	game.m_is_npc_available = false;
	if (has_game_config_rows(configDb, "npc_configs")) {
		game.m_is_npc_available = load_npc_configs(configDb, &game);
	}
	if (!game.m_is_npc_available) {
		hb::logger::error("Cannot start server: NPC configs missing in world.db");
		return false;
	}

	game.m_is_drop_table_available = false;
	if (has_game_config_rows(configDb, "drop_tables") && has_game_config_rows(configDb, "drop_entries")) {
		game.m_is_drop_table_available = load_drop_tables(configDb, &game);
	}
	if (!game.m_is_drop_table_available) {
		hb::logger::error("Cannot start server: drop tables missing in world.db");
		return false;
	}

	{
		int missingDrops = 0;
		for(int i = 0; i < MaxNpcTypes; i++) {
			const CNpc* npc = game.m_npc_config_list[i];
			if (npc == nullptr) {
				continue;
			}
			if (npc->m_drop_table_id == 0 &&
				(npc->m_exp_dice_max > 0 || npc->m_gold_dice_max > 0)) {
				hb::logger::warn("NPC missing drop table: {} (exp {}-{}, gold {}-{})", npc->m_npc_name, static_cast<unsigned int>(npc->m_exp_dice_min), static_cast<unsigned int>(npc->m_exp_dice_max), static_cast<unsigned int>(npc->m_gold_dice_min), static_cast<unsigned int>(npc->m_gold_dice_max));
				missingDrops++;
			}
		}
		if (missingDrops > 0) {
			hb::logger::warn("NPCs missing drop tables: {}", missingDrops);
		}
	}
	return true;
}

bool boot_load_magic_skill_quest_configs(CGame& game, hb::server::db::content_source& configDb)
{
	game.m_is_magic_available = false;
	if (has_game_config_rows(configDb, "magic_configs")) {
		game.m_is_magic_available = load_magic_configs(configDb, &game);
	}
	if (!game.m_is_magic_available) {
		hb::logger::error("Cannot start server: magic configs missing in world.db");
		return false;
	}

	game.m_is_skill_available = false;
	if (has_game_config_rows(configDb, "skill_configs")) {
		game.m_is_skill_available = load_skill_configs(configDb, &game);
	}
	if (!game.m_is_skill_available) {
		hb::logger::error("Cannot start server: skill configs missing in world.db");
		return false;
	}

	game.m_is_quest_available = false;
	if (has_game_config_rows(configDb, "quest_configs")) {
		game.m_is_quest_available = load_quest_configs(configDb, &game);
	}
	if (!game.m_is_quest_available) {
		hb::logger::error("Cannot start server: quest configs missing in world.db");
		return false;
	}

	game.m_is_portion_available = false;
	if (has_game_config_rows(configDb, "potion_configs") || has_game_config_rows(configDb, "crafting_configs")) {
		game.m_is_portion_available = load_portion_configs(configDb, &game);
	}
	if (!game.m_is_portion_available) {
		hb::logger::error("Cannot start server: potion/crafting configs missing in world.db");
		return false;
	}
	return true;
}

void boot_log_content_counts(CGame& game)
{
	{
		int item_count = 0;
		for (int i = 0; i < MaxItemTypes; i++)
			if (game.m_item_config_list[i] != nullptr) item_count++;
		int build_item_count = 0;
		for (int i = 0; i < hb::shared::limits::MaxBuildItems; i++)
			if (game.m_build_item_list[i] != nullptr) build_item_count++;
		int npc_count = 0;
		for (int i = 0; i < MaxNpcTypes; i++)
			if (game.m_npc_config_list[i] != nullptr) npc_count++;
		int magic_count = 0;
		for (int i = 0; i < hb::shared::limits::MaxMagicType; i++)
			if (game.m_magic_config_list[i] != nullptr) magic_count++;
		int skill_count = 0;
		for (int i = 0; i < hb::shared::limits::MaxSkillType; i++)
			if (game.m_skill_config_list[i] != nullptr) skill_count++;
		int quest_count = 0;
		for (int i = 0; i < MaxQuestType; i++)
			if (game.m_quest_manager->m_quest_config_list[i] != nullptr) quest_count++;
		int potion_count = 0;
		for (int i = 0; i < MaxPortionTypes; i++)
			if (game.m_crafting_manager->m_portion_config_list[i] != nullptr) potion_count++;

		hb::logger::log("- {} items, {} build items", item_count, build_item_count);
		hb::logger::log("- {} NPCs, {} drop tables", npc_count, (int)game.m_drop_tables.size());
		hb::logger::log("- {} magic, {} skills", magic_count, skill_count);
		hb::logger::log("- {} quests, {} potions", quest_count, potion_count);
		hb::logger::log("- {} admins, {} command permission overrides", game.m_admin_count, (int)game.m_command_permissions.size());
	}
}

void boot_load_optional_content(CGame& game, hb::server::db::content_source& configDb, uint32_t time)
{
	// Load shop configurations (optional - server works without shops)
	game.m_is_shop_data_available = false;
	if (has_game_config_rows(configDb, "npc_shop_mapping") || has_game_config_rows(configDb, "shop_items")) {
		load_shop_configs(configDb, &game);
	}
	if (!game.m_is_shop_data_available) {
		hb::logger::warn("Shop data not configured, NPCs will not have shop inventories");
	}

	// Load summon creature thresholds (optional)
	if (has_game_config_rows(configDb, "summon_thresholds")) {
		load_summon_thresholds(configDb, &game);
	}
	if (game.m_summon_thresholds.empty()) {
		hb::logger::warn("Summon thresholds not configured, Summon spell will have no creature pool");
	}

	// The city hall teleport list (optional: the menu lists nothing without it)
	if (!game.m_teleport_list_manager.load(configDb)) {
		hb::logger::warn("Teleport list not loaded, the city hall teleport menu will be empty");
	}

	hb::server::notice_manager::read_notify_msg_list_file(game, game.m_loaded_server_config.values.notices.rotating_file);
	game.m_notice_time = time;
}

bool boot_load_active_maps(CGame& game, hb::server::db::content_source& configDb)
{
	// Load active maps (must be before map config loading below)
	hb::logger::log("Loading active maps from world.db");
	if (!has_game_config_rows(configDb, "active_maps")) {
		hb::logger::error("Cannot start server: active_maps missing in world.db");
		return false;
	}
	if (!load_active_maps(configDb, &game)) {
		hb::logger::error("Cannot start server: the active maps could not be loaded");
		return false;
	}
	return true;
}

void boot_load_map_configs(CGame& game, hb::server::db::content_source& configDb)
{
	// Load map configurations (display names, no-attack areas, static NPCs)
	// Must be after NPC configs are loaded (spawn_map_npcs needs m_npc_config_list)
	{
		for (int i = 0; i < MaxMaps; i++)
		{
			if (game.m_map_list[i] != 0)
			{
				if (memcmp(game.m_map_list[i]->m_name, "fightzone", 9) == 0)
					game.m_map_list[i]->m_is_fight_zone = true;
				if (memcmp(game.m_map_list[i]->m_name, "icebound", 8) == 0)
					game.m_map_list[i]->m_is_snow_enabled = true;

				if (load_map_config(configDb, game.m_map_list[i]->m_name, game.m_map_list[i])) {
					game.m_map_list[i]->setup_no_attack_area();
					game.m_entity_manager->spawn_map_npcs_from_database(configDb, i);
				}
				else {
					hb::logger::warn("- Failed to load map config for: {}", game.m_map_list[i]->m_name);
				}
			}
		}
	}
}

} // namespace hb::server::game_boot
