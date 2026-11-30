#include "player_schema.h"

#include "table_builder.h"
#include "world_model.h"
#include "world_schema.h"

#include "log.h"

#include <schemata/model/model.h>
#include <schemata/sql/dialect.h>

#include <exception>
#include <string>
#include <utility>

namespace hb::server::db
{
	namespace player_schema
	{
		// The collation alias of every account and character name column.
		const std::string name_collation = "nocase";

		/// <summary>Adds the v6 item columns shared by character_items and character_bank_items, after character_name and slot.</summary>
		void item_columns(table_builder& t)
		{
			t.integer("item_id");
			t.integer("count");
			t.integer("touch_effect_type");
			t.integer("touch_effect_value1");
			t.integer("touch_effect_value2");
			t.integer("touch_effect_value3");
			t.integer("item_color");
			t.integer("spec_effect_value1");
			t.integer("spec_effect_value2");
			t.integer("spec_effect_value3");
			t.integer("cur_durability");
			t.integer("custom_made").defaults("0");
			t.integer("prefix_type").defaults("0");
			t.integer("prefix_value").defaults("0");
			t.integer("secondary_type").defaults("0");
			t.integer("secondary_value").defaults("0");
			t.integer("enchant_bonus").defaults("0");
		}

		/// <summary>Starts a table keyed by (character_name, index) whose rows go with the character.</summary>
		table_builder character_child(std::string table, std::string index_column)
		{
			table_builder t{std::move(table)};
			t.text("character_name").key().collate(name_collation);
			t.integer(std::move(index_column)).key();
			t.references("character_name", "characters", "character_name", schemata::ReferentialAction::cascade);
			return t;
		}

		schemata::Model build()
		{
			schemata::Model model;
			model.collation(name_collation, schemata::Dialect::sqlite, "NOCASE");
			{
				table_builder t{"accounts"};
				t.text("account_name").key().collate(name_collation);
				t.text("password_hash");
				t.text("password_salt");
				t.text("email");
				t.text("created_at");
				t.text("password_changed_at");
				t.text("last_ip");
				model.add_table(t.take());
			}
			{
				// Column for column the v6 characters table, its spellings included (timeleft_firm_staminar) and the
				// appearance columns it holds twice (underwear_type/hair_color/hair_style/skin_color and
				// underwear/haircolor/hairstyle).
				table_builder t{"characters"};
				t.text("character_name").key().collate(name_collation);
				t.text("account_name").collate(name_collation);
				t.text("created_at");
				t.integer("underwear_type").defaults("0");
				t.integer("hair_color").defaults("0");
				t.integer("hair_style").defaults("0");
				t.integer("skin_color").defaults("0");
				t.integer("level");
				t.integer("exp");
				t.text("map_name");
				t.integer("map_x");
				t.integer("map_y");
				t.integer("hp");
				t.integer("mp");
				t.integer("sp");
				t.integer("str");
				t.integer("vit");
				t.integer("dex");
				t.integer("intl");
				t.integer("mag");
				t.integer("chr");
				t.integer("gender");
				t.integer("skin");
				t.integer("hairstyle");
				t.integer("haircolor");
				t.integer("underwear");
				t.text("profile").defaults("''");
				t.text("location").defaults("''");
				t.integer("rating").defaults("0");
				t.integer("luck").defaults("0");
				t.integer("lu_pool").defaults("0");
				t.integer("enemy_kill_count").defaults("0");
				t.integer("pk_count").defaults("0");
				t.integer("reward_gold").defaults("0");
				t.integer("downskill_index").defaults("-1");
				t.integer("id_num1").defaults("0");
				t.integer("id_num2").defaults("0");
				t.integer("id_num3").defaults("0");
				t.integer("hunger_status").defaults("100");
				t.integer("timeleft_rating").defaults("0");
				t.integer("timeleft_force_recall").defaults("0");
				t.integer("timeleft_firm_staminar").defaults("0");
				t.integer("penalty_block_year").defaults("0");
				t.integer("penalty_block_month").defaults("0");
				t.integer("penalty_block_day").defaults("0");
				t.integer("quest_number").defaults("0");
				t.integer("quest_id").defaults("0");
				t.integer("current_quest_count").defaults("0");
				t.integer("quest_reward_type").defaults("0");
				t.integer("quest_reward_amount").defaults("0");
				t.integer("contribution").defaults("0");
				t.integer("war_contribution").defaults("0");
				t.integer("quest_completed").defaults("0");
				t.integer("special_event_id").defaults("0");
				t.integer("super_attack_left").defaults("0");
				t.integer("special_ability_time").defaults("0");
				t.text("locked_map_name").defaults("''");
				t.integer("locked_map_time").defaults("0");
				t.integer("crusade_job").defaults("0");
				t.integer("crusade_guid").defaults("0");
				t.integer("construct_point").defaults("0");
				t.integer("dead_penalty_time").defaults("0");
				t.integer("party_id").defaults("0");
				t.integer("gizon_item_upgrade_left").defaults("0");
				t.references("account_name", "accounts", "account_name", schemata::ReferentialAction::cascade);
				t.index("idx_characters_account", {"account_name"});
				model.add_table(t.take());
			}
			{
				table_builder t = character_child("character_items", "slot");
				item_columns(t);
				t.integer("pos_x");
				t.integer("pos_y");
				t.integer("is_equipped");
				model.add_table(t.take());
			}
			{
				table_builder t = character_child("character_bank_items", "slot");
				item_columns(t);
				model.add_table(t.take());
			}
			{
				table_builder t = character_child("character_item_positions", "slot");
				t.integer("pos_x");
				t.integer("pos_y");
				model.add_table(t.take());
			}
			{
				table_builder t = character_child("character_item_equips", "slot");
				t.integer("is_equipped");
				model.add_table(t.take());
			}
			{
				table_builder t = character_child("character_magic_mastery", "magic_index");
				t.integer("mastery_value");
				model.add_table(t.take());
			}
			{
				table_builder t = character_child("character_skill_mastery", "skill_index");
				t.integer("mastery_value");
				model.add_table(t.take());
			}
			{
				table_builder t = character_child("character_skill_ssn", "skill_index");
				t.integer("ssn_value");
				model.add_table(t.take());
			}
			{
				// One account's blocked accounts; the old per-account file had no owner column.
				table_builder t{"block_list"};
				t.text("account_name").key().collate(name_collation);
				t.text("blocked_account_name").key();
				t.text("blocked_character_name");
				t.references("account_name", "accounts", "account_name", schemata::ReferentialAction::cascade);
				model.add_table(t.take());
			}
			{
				// Operator tables (d-044), until HH-0146 in the generated gamedata.db; written by server commands.
				table_builder t{"admins"};
				t.text("account_name").key();
				t.text("character_name");
				t.text("approved_ip").defaults("'0.0.0.0'");
				t.integer("admin_level").defaults("1");
				model.add_table(t.take());
			}
			{
				table_builder t{"admin_command_permissions"};
				t.text("command").key().collate(name_collation);
				t.integer("admin_level").defaults("1000");
				t.text("description").defaults("''");
				model.add_table(t.take());
			}
			{
				table_builder t{"banned_list"};
				t.text("ip_address").key();
				model.add_table(t.take());
			}
			model.add_table(environment_stamp_table());
			return model;
		}
	} // namespace player_schema

	const schemata::Model& player_model()
	{
		static const schemata::Model model = player_schema::build();
		return model;
	}

	bool ensure_player(schemata::driver::Connection& connection)
	{
		try
		{
			return ensure_model(connection, schema_kind::player, player_model());
		}
		catch (const std::exception& failure)
		{
			hb::logger::error("database: player ensure refused: {}", failure.what());
			return false;
		}
	}

} // namespace hb::server::db
