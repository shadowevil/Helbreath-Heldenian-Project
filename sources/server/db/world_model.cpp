#include "world_model.h"

#include "table_builder.h"
#include "packet/packet_notify.h"

#include <cstddef>
#include <format>
#include <string_view>

#include <schemata/model/model.h>

// The world model (HH-0144). Generated once from the CREATE TABLEs in sources/database/{gamedata,mapinfo}/ and kept
// by hand from here on: a column missing here does not exist in world.db. Tables are as before, column for column
// (names, types, NOT NULL, defaults, CHECKs, keys, indexes), so the loaders in world_loaders.cpp and
// map_loaders.cpp read world.db as they read the old files. One change: summon_thresholds lost its key to
// npc_configs_old, a table that no longer exists anywhere.

namespace hb::server::db
{
	namespace world_model_def
	{
		/// <summary>Adds the single segment used to construct a config's localization key.</summary>
		static void add_localized_unique_name(table_builder& table, std::string_view classification)
		{
			const std::size_t max_size = hb::net::notice_wire::max_key_size - classification.size()
				- std::string_view("..name").size();
			table.text("unique_name").check(std::format(
				"typeof(unique_name) = 'text' AND length(unique_name) BETWEEN 1 AND {}"
				" AND unique_name NOT GLOB '*[^a-z0-9_]*'"
				" AND instr(unique_name, char(0)) = 0", max_size));
		}

		/// <summary>Builds the whole world model: the gamedata.db tables first, then the mapinfo.db tables.</summary>
		schemata::Model build()
		{
			schemata::Model model;

			{
				table_builder t("active_maps");
				t.integer("map_index").key();
				t.text("map_name");
				t.integer("active").defaults("0");
				model.add_table(t.take());
			}
			{
				table_builder t("attribute_pool_entries");
				t.integer("pool_id").key();
				t.integer("is_secondary").key();
				t.integer("type_id").key();
				t.integer("weight");
				t.references("pool_id", "attribute_pools", "pool_id", schemata::ReferentialAction::no_action);
				model.add_table(t.take());
			}
			{
				table_builder t("attribute_pools");
				t.integer("pool_id").key();
				t.text("name");
				t.integer("secondary_chance").defaults("40");
				model.add_table(t.take());
			}
			{
				table_builder t("attribute_prefix_types");
				t.integer("prefix_id").key();
				t.text("name");
				t.text("display_name");
				t.text("effect_label");
				t.text("effect_format");
				t.integer("min_value").defaults("0");
				t.integer("max_value").defaults("0");
				t.integer("weapon_color").defaults("0");
				t.integer("multiplier").defaults("1");
				model.add_table(t.take());
			}
			{
				table_builder t("attribute_secondary_types");
				t.integer("secondary_id").key();
				t.text("name");
				t.text("effect_label");
				t.text("effect_format");
				t.integer("min_value").defaults("0");
				t.integer("max_value").defaults("0");
				t.integer("multiplier").defaults("1");
				model.add_table(t.take());
			}
			{
				table_builder t("builditem_configs");
				t.integer("build_id").key();
				t.text("name");
				t.integer("skill_limit");
				t.integer("material_id1");
				t.integer("material_count1");
				t.integer("material_value1");
				t.integer("material_id2");
				t.integer("material_count2");
				t.integer("material_value2");
				t.integer("material_id3");
				t.integer("material_count3");
				t.integer("material_value3");
				t.integer("material_id4");
				t.integer("material_count4");
				t.integer("material_value4");
				t.integer("material_id5");
				t.integer("material_count5");
				t.integer("material_value5");
				t.integer("material_id6");
				t.integer("material_count6");
				t.integer("material_value6");
				t.integer("average_value");
				t.integer("max_skill");
				t.integer("attribute");
				t.integer("item_id");
				model.add_table(t.take());
			}
			{
				table_builder t("character_creation_items");
				t.integer("class_type").key();
				t.integer("item_id").key();
				t.integer("count").defaults("1");
				t.integer("item_color").defaults("0");
				t.integer("durability").defaults("0");
				t.integer("is_equipped").defaults("0");
				t.integer("gender_limit").key().defaults("0");
				t.integer("sort_order").defaults("0");
				model.add_table(t.take());
			}
			{
				table_builder t("color_palette");
				t.integer("color_id").key();
				t.integer("r");
				t.integer("g");
				t.integer("b");
				model.add_table(t.take());
			}
			{
				table_builder t("crafting_configs");
				t.integer("crafting_id").key();
				t.text("name");
				t.integer("array0");
				t.integer("array1");
				t.integer("array2");
				t.integer("array3");
				t.integer("array4");
				t.integer("array5");
				t.integer("array6");
				t.integer("array7");
				t.integer("array8");
				t.integer("array9");
				t.integer("array10");
				t.integer("array11");
				t.integer("skill_limit");
				t.integer("difficulty");
				model.add_table(t.take());
			}
			{
				table_builder t("crusade_structures");
				t.integer("structure_id").key();
				t.text("map_name");
				t.integer("structure_type");
				t.integer("pos_x");
				t.integer("pos_y");
				model.add_table(t.take());
			}
			{
				table_builder t("drop_entries");
				t.integer("drop_table_id").key();
				t.integer("tier").key();
				t.integer("item_id").key();
				t.integer("made_plus").key().defaults("0");
				t.integer("weight");
				t.integer("min_count");
				t.integer("max_count");
				model.add_table(t.take());
			}
			{
				table_builder t("drop_tables");
				t.integer("drop_table_id").key();
				t.text("name");
				t.text("description");
				model.add_table(t.take());
			}
			{
				table_builder t("items");
				t.integer("item_id").key();
				add_localized_unique_name(t, "item");
				t.integer("item_type").defaults("0");
				t.integer("item_sub_type").defaults("0");
				t.integer("equip_pos").defaults("0");
				t.integer("weapon_class").defaults("0");
				t.integer("item_effect_type").defaults("0");
				t.integer("item_effect_value1").defaults("0");
				t.integer("item_effect_value2").defaults("0");
				t.integer("item_effect_value3").defaults("0");
				t.integer("item_effect_value4").defaults("0");
				t.integer("item_effect_value5").defaults("0");
				t.integer("item_effect_value6").defaults("0");
				t.integer("durability").defaults("0");
				t.integer("special_effect").defaults("0");
				t.integer("sell_price").defaults("0");
				t.integer("weight").defaults("0");
				t.integer("swing_speed").defaults("0");
				t.integer("level_requirement").defaults("0");
				t.integer("gender_requirement").defaults("0");
				t.integer("special_effect_value1").defaults("0");
				t.integer("special_effect_value2").defaults("0");
				t.integer("related_skill").defaults("0");
				t.integer("hide_armor").defaults("0");
				t.integer("is_skirt").defaults("0");
				t.integer("stackable").defaults("0");
				t.integer("is_dyeable").defaults("0");
				t.integer("set_id").defaults("0");
				t.integer("item_color").defaults("0");
				t.integer("display_id").defaults("-1");
				t.integer("armor_class").defaults("0");
				t.integer("attribute_pool_id").null();
				t.integer("plus1_level").defaults("0");
				t.integer("plus1_durability").defaults("0");
				t.integer("plus1_price").defaults("0");
				t.integer("plus1_weight").defaults("0");
				t.integer("plus2_level").defaults("0");
				t.integer("plus2_durability").defaults("0");
				t.integer("plus2_price").defaults("0");
				t.integer("plus2_weight").defaults("0");
				t.integer("plus3_level").defaults("0");
				t.integer("plus3_durability").defaults("0");
				t.integer("plus3_price").defaults("0");
				t.integer("plus3_weight").defaults("0");
				t.integer("plus_max").defaults("0");
				model.add_table(t.take());
			}
			{
				// The server's player-facing text (HH-0601): a dotted snake_case key and its text, one column per locale
				table_builder t("localization");
				t.text("key").key();
				t.text("enUS");
				model.add_table(t.take());
			}
			{
				table_builder t("magic_configs");
				t.integer("magic_id").key();
				add_localized_unique_name(t, "magic");
				t.integer("magic_type");
				t.integer("delay_time");
				t.integer("last_time");
				t.integer("value1");
				t.integer("value2");
				t.integer("value3");
				t.integer("value4");
				t.integer("value5");
				t.integer("value6");
				t.integer("value7");
				t.integer("value8");
				t.integer("value9");
				t.integer("value10");
				t.integer("value11");
				t.integer("value12");
				t.integer("int_limit");
				t.integer("gold_cost");
				t.integer("category");
				t.integer("attribute");
				model.add_table(t.take());
			}
			{
				table_builder t("npc_configs");
				t.integer("npc_id").key();
				add_localized_unique_name(t, "npc");
				t.integer("npc_type");
				t.integer("hp_min");
				t.integer("hp_max");
				t.integer("hold_resist").defaults("0");
				t.integer("defense_ratio");
				t.integer("hit_ratio");
				t.integer("min_bravery");
				t.integer("exp_min");
				t.integer("exp_max");
				t.integer("gold_min");
				t.integer("gold_max");
				t.integer("min_damage");
				t.integer("max_damage");
				t.integer("npc_size");
				t.integer("side");
				t.integer("action_limit");
				t.integer("action_time");
				t.integer("resist_magic");
				t.integer("magic_level");
				t.integer("day_of_week_limit");
				t.integer("chat_msg_presence");
				t.integer("target_search_range");
				t.integer("regen_time");
				t.integer("attribute");
				t.integer("abs_damage");
				t.integer("max_mana");
				t.integer("magic_hit_ratio");
				t.integer("attack_range");
				t.integer("drop_table_id").defaults("0");
				model.add_table(t.take());
			}
			{
				table_builder t("npc_shop_mapping");
				t.integer("npc_config_id").key();
				t.integer("shop_id");
				t.text("description").null();
				model.add_table(t.take());
			}
			{
				table_builder t("potion_configs");
				t.integer("potion_id").key();
				t.text("name");
				t.integer("array0");
				t.integer("array1");
				t.integer("array2");
				t.integer("array3");
				t.integer("array4");
				t.integer("array5");
				t.integer("array6");
				t.integer("array7");
				t.integer("array8");
				t.integer("array9");
				t.integer("array10");
				t.integer("array11");
				t.integer("skill_limit");
				t.integer("difficulty");
				model.add_table(t.take());
			}
			{
				table_builder t("quest_configs");
				t.integer("quest_index").key();
				t.integer("side");
				t.integer("quest_type");
				t.integer("target_config_id");
				t.integer("max_count");
				t.integer("quest_from");
				t.integer("min_level");
				t.integer("max_level");
				t.integer("required_skill_num");
				t.integer("required_skill_level");
				t.integer("time_limit");
				t.integer("assign_type");
				t.integer("reward_type1");
				t.integer("reward_amount1");
				t.integer("reward_type2");
				t.integer("reward_amount2");
				t.integer("reward_type3");
				t.integer("reward_amount3");
				t.integer("contribution");
				t.integer("contribution_limit");
				t.integer("response_mode");
				t.text("target_name");
				t.integer("target_x");
				t.integer("target_y");
				t.integer("target_range");
				t.integer("quest_id");
				t.integer("req_contribution");
				model.add_table(t.take());
			}
			{
				table_builder t("scaling_profiles");
				t.text("profile_id").key();
				t.integer("bracket_min").key();
				t.integer("bracket_max");
				t.real("multiplier").defaults("1.0");
				model.add_table(t.take());
			}
			{
				table_builder t("shop_items");
				t.integer("shop_id").key();
				t.integer("item_id").key();
				t.integer("made_plus").key().defaults("0");
				t.integer("sort_order").defaults("0");
				model.add_table(t.take());
			}
			{
				table_builder t("skill_configs");
				t.integer("skill_id").key();
				add_localized_unique_name(t, "skill");
				t.integer("skill_type");
				t.integer("value1");
				t.integer("value2");
				t.integer("value3");
				t.integer("value4");
				t.integer("value5");
				t.integer("value6");
				t.integer("is_useable").defaults("0");
				t.integer("use_method").defaults("0");
				model.add_table(t.take());
			}
			{
				table_builder t("summon_thresholds");
				t.integer("threshold_id").key().autoincrement();
				t.integer("min_mastery");
				t.integer("npc_id");
				t.integer("weight").defaults("1");
				model.add_table(t.take());
			}
			{
				// The city hall teleport list (HH-0280, the 3.82 TeleportList.cfg). teleport_id is the index the
				// client gets in the list and sends back to buy the teleport. source_location is a map's location
				// name (3.82), not a map name; dest_x / dest_y of -1 land on the map's initial point.
				table_builder t("teleport_destinations");
				t.integer("teleport_id").key();
				t.text("npc_name").check("length(npc_name) <= 20");
				t.text("source_location").check("length(source_location) <= 10");
				t.text("dest_map").check("length(dest_map) <= 10");
				t.integer("dest_x");
				t.integer("dest_y");
				t.integer("cost").check("cost >= 0");
				t.integer("min_level");
				t.integer("max_level").check("max_level >= min_level");
				t.text("side").check("side IN ('aresden', 'elvine', 'both', 'all', 'heldenian')");
				t.integer("hunter_allowed").check("hunter_allowed IN (0, 1)");
				t.integer("neutral_allowed").check("neutral_allowed IN (0, 1)");
				t.integer("criminal_allowed").check("criminal_allowed IN (0, 1)");
				model.add_table(t.take());
			}

			{
				table_builder t("map_apocalypse_boss");
				t.text("map_name").key();
				t.integer("npc_id");
				t.integer("tile_x");
				t.integer("tile_y");
				t.integer("tile_w");
				t.integer("tile_h");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				model.add_table(t.take());
			}
			{
				table_builder t("map_dynamic_gate");
				t.text("map_name").key();
				t.integer("gate_type");
				t.integer("tile_x");
				t.integer("tile_y");
				t.integer("tile_w");
				t.integer("tile_h");
				t.text("dest_map").check("length(dest_map) <= 10");
				t.integer("dest_x");
				t.integer("dest_y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				model.add_table(t.take());
			}
			{
				table_builder t("map_energy_sphere_creation");
				t.text("map_name").key();
				t.integer("point_index").key();
				t.integer("sphere_type");
				t.integer("x");
				t.integer("y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_sphere_creation_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_energy_sphere_goal");
				t.text("map_name").key();
				t.integer("point_index").key();
				t.integer("result");
				t.integer("aresden_x");
				t.integer("aresden_y");
				t.integer("elvine_x");
				t.integer("elvine_y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_sphere_goal_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_fish_points");
				t.text("map_name").key();
				t.integer("point_index").key();
				t.integer("x");
				t.integer("y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_fish_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_heldenian_gate_doors");
				t.text("map_name").key();
				t.integer("door_index").key();
				t.integer("direction");
				t.integer("x");
				t.integer("y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_heldenian_doors_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_heldenian_towers");
				t.text("map_name").key();
				t.integer("tower_index").key();
				t.integer("type_id");
				t.integer("side");
				t.integer("x");
				t.integer("y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_heldenian_towers_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_initial_points");
				t.text("map_name").key();
				t.integer("point_index").key();
				t.integer("x");
				t.integer("y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_initial_points_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_item_events");
				t.text("map_name").key();
				t.integer("event_index").key();
				t.text("item_name").check("length(item_name) <= 20");
				t.integer("amount");
				t.integer("total_num");
				t.integer("event_month");
				t.integer("event_day");
				t.integer("event_type").defaults("0");
				t.text("mob_list").defaults("''");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_item_events_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_mineral_points");
				t.text("map_name").key();
				t.integer("point_index").key();
				t.integer("x");
				t.integer("y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_mineral_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_no_attack_areas");
				t.text("map_name").key();
				t.integer("area_index").key().check("area_index >= 0 AND area_index < 50");
				t.integer("tile_x");
				t.integer("tile_y");
				t.integer("tile_w");
				t.integer("tile_h");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_no_attack_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_npc_avoid_rects");
				t.text("map_name").key();
				t.integer("rect_index").key().check("rect_index >= 0 AND rect_index < 50");
				t.integer("tile_x");
				t.integer("tile_y");
				t.integer("tile_w");
				t.integer("tile_h");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_npc_avoid_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_npcs");
				t.integer("id").key().autoincrement();
				t.text("map_name");
				t.integer("npc_config_id");
				t.integer("move_type");
				t.text("waypoint_list").defaults("''");
				t.text("name_prefix").defaults("''");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_npcs_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_spot_mob_generators");
				t.text("map_name").key();
				t.integer("generator_index").key().check("generator_index >= 0 AND generator_index < 100");
				t.integer("generator_type").check("generator_type IN (1, 2)");
				t.integer("tile_x").defaults("0");
				t.integer("tile_y").defaults("0");
				t.integer("tile_w").defaults("0");
				t.integer("tile_h").defaults("0");
				t.text("waypoints").defaults("''");
				t.integer("npc_config_id");
				t.integer("max_mobs");
				t.integer("prob_sa").defaults("15");
				t.integer("kind_sa").defaults("1");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_spot_mob_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_strategic_points");
				t.text("map_name").key();
				t.integer("point_index").key();
				t.integer("side");
				t.integer("point_value");
				t.integer("x");
				t.integer("y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_strategic_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_strike_points");
				t.text("map_name").key();
				t.integer("point_index").key();
				t.integer("x");
				t.integer("y");
				t.integer("hp");
				t.integer("effect_x1");
				t.integer("effect_y1");
				t.integer("effect_x2");
				t.integer("effect_y2");
				t.integer("effect_x3");
				t.integer("effect_y3");
				t.integer("effect_x4");
				t.integer("effect_y4");
				t.integer("effect_x5");
				t.integer("effect_y5");
				t.text("related_map_name").check("length(related_map_name) <= 10");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_strike_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_teleport_locations");
				t.text("map_name").key();
				t.integer("teleport_index").key();
				t.integer("src_x");
				t.integer("src_y");
				t.text("dest_map_name").check("length(dest_map_name) <= 10");
				t.integer("dest_x");
				t.integer("dest_y");
				t.integer("direction").check("direction >= 0 AND direction <= 8");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_teleport_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("map_waypoints");
				t.text("map_name").key();
				t.integer("waypoint_index").key();
				t.integer("x");
				t.integer("y");
				t.references("map_name", "maps", "map_name", schemata::ReferentialAction::cascade);
				t.index("idx_waypoints_map", {"map_name"});
				model.add_table(t.take());
			}
			{
				table_builder t("maps");
				t.text("map_name").key().check("length(map_name) <= 10");
				t.text("location_name").defaults("''").check("length(location_name) <= 10");
				t.integer("maximum_object").defaults("1000");
				t.integer("level_limit").defaults("0");
				t.integer("upper_level_limit").defaults("0");
				t.integer("map_type").defaults("0");
				t.integer("random_mob_generator_enabled").defaults("0");
				t.integer("random_mob_generator_level").defaults("0");
				t.integer("mineral_generator_enabled").defaults("0");
				t.integer("mineral_generator_level").defaults("0");
				t.integer("max_fish").defaults("0");
				t.integer("max_mineral").defaults("0");
				t.integer("fixed_day_mode").defaults("0");
				t.integer("recall_impossible").defaults("0");
				t.integer("apocalypse_map").defaults("0");
				t.integer("apocalypse_mob_gen_type").defaults("0");
				t.integer("citizen_limit").defaults("0");
				t.integer("is_fight_zone").defaults("0");
				t.integer("heldenian_map").defaults("0");
				t.integer("heldenian_mode_map").defaults("0");
				t.integer("mob_event_amount").defaults("15");
				t.integer("energy_sphere_auto_creation").defaults("0");
				t.integer("pk_mode").defaults("0");
				t.integer("attack_enabled").defaults("1");
				model.add_table(t.take());
			}

			model.add_table(environment_stamp_table());

			return model;
		}
	} // namespace

	schemata::Table environment_stamp_table()
	{
		// BRACES, NOT PARENTHESES: `t(std::string(name))` is the most vexing parse.
		table_builder t{std::string(environment_table)};
		t.integer("id").key().check("id = 1");
		// hb::shared::version::channel_name(): "DEV", "TEST" or "PROD"
		t.text("channel");
		// Unix seconds
		t.integer("created_at");
		return t.take();
	}

	const schemata::Model& world_model()
	{
		static const schemata::Model model = world_model_def::build();
		return model;
	}

} // namespace hb::server::db
