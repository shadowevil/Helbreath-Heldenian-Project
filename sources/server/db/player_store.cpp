#include "player_store.h"

#include <chrono>
#include <format>
#include <span>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../client.h"
#include "net_constants.h"
#include "log.h"
#include "../refusal_log.h"
#include "../time_utils.h"
#include "text_copy.h"

// Every account, character and block list lives in player.db (HH-0146), on database_set's player connection
// (db/player_database.h); names are matched without case, as player_schema.cpp declares them.
using namespace hb::server::db;

namespace hb::server::db::player_store_detail
{
	/// <summary>Binds one text parameter; true when the bind succeeded.</summary>
	bool bind_text_ok(player_stmt& stmt, int index, std::string_view value)
	{
		return stmt.bind_text(index, value) == player_ok;
	}

	/// <summary>Runs the query with one text parameter and returns the first column of its first row.</summary>
	/// <returns>Nullopt when the value is empty, the query fails or no row matches.</returns>
	std::optional<std::string> query_one_text(std::string_view sql, std::string_view value)
	{
		player_db* db = open_player_database();
		if (db == nullptr || value.empty())
		{
			return std::nullopt;
		}
		auto stmt = db->prepare(sql);
		if (!stmt)
		{
			hb::logger::error("SQLite: prepare failed: {}", db->last_error());
			return std::nullopt;
		}
		std::optional<std::string> found;
		if (bind_text_ok(*stmt, 1, value) && stmt->step() == player_row)
		{
			found = std::string(stmt->column_string(0));
		}
		stmt.reset();
		return found;
	}

	/// <summary>Logs a failed lookup, capped: anyone who may try a login can force one while the database is broken.</summary>
	static void log_lookup_failure(std::string_view lookup, std::string_view reason)
	{
		static hb::server::refusal_log_limiter limiter;
		const hb::server::refusal_log_limiter::verdict logged = limiter.note(std::chrono::steady_clock::now());
		if (logged.suppressed > 0)
		{
			hb::logger::error("player db: {} further lookup failure(s) not logged", logged.suppressed);
		}
		if (logged.log)
		{
			hb::logger::error("player db: {} failed: {}", lookup, reason);
		}
	}

	/// <summary>Whether the query with one text parameter has a row; the database's error is logged when it fails.</summary>
	static row_lookup find_row(std::string_view sql, std::string_view value)
	{
		player_db* db = open_player_database();
		if (db == nullptr)
		{
			return row_lookup::failed;
		}
		if (value.empty())
		{
			return row_lookup::missing;
		}

		auto stmt = db->prepare(sql);
		const int step = (stmt && bind_text_ok(*stmt, 1, value)) ? stmt->step() : player_error;
		switch (step)
		{
		case player_row: return row_lookup::found;
		case player_done: return row_lookup::missing;
		default:
			log_lookup_failure("name lookup", db->last_error());
			return row_lookup::failed;
		}
	}
}

using namespace hb::server::db::player_store_detail;

row_lookup find_account(hb::server::db::player_db* db, std::string_view account_name, account_record& outData)
{
	if (db == nullptr)
	{
		return row_lookup::failed;
	}

	constexpr std::string_view sql =
		"SELECT account_name, password_hash, password_salt, email, created_at, password_changed_at, last_ip "
		"FROM accounts WHERE account_name = ? COLLATE NOCASE;";

	auto stmt = db->prepare(sql);
	if (!stmt || !bind_text_ok(*stmt, 1, account_name))
	{
		log_lookup_failure("account lookup", db->last_error());
		return row_lookup::failed;
	}

	const int step = stmt->step();
	if (step == player_row)
	{
		// No password can match such a row, so it is not a wrong password
		if (stmt->column_string(1).empty() || stmt->column_string(2).empty())
		{
			log_lookup_failure("account lookup", std::format("account '{}' has no password hash or salt", hb::server::escape_log_text(stmt->column_string(0))));
			return row_lookup::failed;
		}

		outData = {};
		copy_text(outData.name, stmt->column_string(0));
		copy_text(outData.password_hash, stmt->column_string(1));
		copy_text(outData.password_salt, stmt->column_string(2));
		copy_text(outData.email, stmt->column_string(3));
		copy_text(outData.created_at, stmt->column_string(4));
		copy_text(outData.password_changed_at, stmt->column_string(5));
		copy_text(outData.last_ip, stmt->column_string(6));
		return row_lookup::found;
	}

	if (step == player_done)
	{
		return row_lookup::missing;
	}
	log_lookup_failure("account lookup", db->last_error());
	return row_lookup::failed;
}

bool load_account_record(hb::server::db::player_db* db, std::string_view account_name, account_record& outData)
{
	return find_account(db, account_name, outData) == row_lookup::found;
}

bool update_account_password(hb::server::db::player_db* db, std::string_view account_name, std::string_view passwordHash, std::string_view passwordSalt)
{
	if (db == nullptr)
	{
		return false;
	}

	const std::string timestamp = hb::time::format_timestamp(hb::time::local_time::now());

	constexpr std::string_view sql =
		"UPDATE accounts SET password_hash = ?, password_salt = ?, password_changed_at = ? WHERE account_name = ? COLLATE NOCASE;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	bool ok = true;
	ok &= bind_text_ok(*stmt, 1, passwordHash);
	ok &= bind_text_ok(*stmt, 2, passwordSalt);
	ok &= bind_text_ok(*stmt, 3, timestamp);
	ok &= bind_text_ok(*stmt, 4, account_name);

	if (ok)
	{
		ok = stmt->step() == player_done;
	}

	stmt.reset();
	return ok;
}

bool list_character_summaries(hb::server::db::player_db* db, std::string_view account_name, std::vector<character_summary>& outChars)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT character_name, underwear_type, hair_color, hair_style, skin_color, gender, skin, level, exp, map_name "
		"FROM characters WHERE account_name = ? COLLATE NOCASE ORDER BY character_name;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	if (!bind_text_ok(*stmt, 1, account_name))
	{
		return false;
	}
	outChars.clear();
	int step;
	while ((step = stmt->step()) == player_row)
	{
		character_summary row = {};
		copy_text(row.character_name, stmt->column_string(0));
		row.appearance.underwear_type = static_cast<uint8_t>(stmt->column_int(1));
		row.appearance.hair_color = static_cast<uint8_t>(stmt->column_int(2));
		row.appearance.hair_style = static_cast<uint8_t>(stmt->column_int(3));
		row.appearance.skin_color = static_cast<uint8_t>(stmt->column_int(4));
		row.sex = static_cast<uint16_t>(stmt->column_int(5));
		row.skin = static_cast<uint16_t>(stmt->column_int(6));
		row.level = static_cast<uint16_t>(stmt->column_int(7));
		row.exp = static_cast<uint32_t>(stmt->column_int(8));
		copy_text(row.map_name, stmt->column_string(9));
		outChars.push_back(row);
	}

	stmt.reset();
	if (step != player_done)
	{
		outChars.clear();
		return false;
	}
	return true;
}

bool load_character_state(hb::server::db::player_db* db, std::string_view character_name, character_state& outState)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT account_name, character_name, profile, location, "
		"map_name, map_x, map_y, hp, mp, sp, level, rating, str, intl, vit, dex, mag, chr, luck, exp, "
		"lu_pool, enemy_kill_count, pk_count, reward_gold, downskill_index, id_num1, id_num2, id_num3, "
		"gender, skin, hairstyle, haircolor, underwear, hunger_status, timeleft_rating, "
		"timeleft_force_recall, timeleft_firm_staminar, penalty_block_year, "
		"penalty_block_month, penalty_block_day, quest_number, quest_id, current_quest_count, "
		"quest_reward_type, quest_reward_amount, contribution, war_contribution, quest_completed, "
		"special_event_id, super_attack_left, "
		"special_ability_time, locked_map_name, locked_map_time, crusade_job, crusade_guid, "
		"construct_point, dead_penalty_time, party_id, gizon_item_upgrade_left, "
		"underwear_type, hair_color, hair_style, skin_color "
		"FROM characters WHERE character_name = ? COLLATE NOCASE;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	bind_text_ok(*stmt, 1, character_name);
	bool ok = false;
	if (stmt->step() == player_row)
	{
		outState = {};
		int col = 0;
		copy_text(outState.account_name, stmt->column_string(col++));
		copy_text(outState.character_name, stmt->column_string(col++));
		copy_text(outState.profile, stmt->column_string(col++));
		copy_text(outState.location, stmt->column_string(col++));
		copy_text(outState.map_name, stmt->column_string(col++));
		outState.map_x = stmt->column_int(col++);
		outState.map_y = stmt->column_int(col++);
		outState.hp = stmt->column_int(col++);
		outState.mp = stmt->column_int(col++);
		outState.sp = stmt->column_int(col++);
		outState.level = stmt->column_int(col++);
		outState.rating = stmt->column_int(col++);
		outState.str = stmt->column_int(col++);
		outState.intl = stmt->column_int(col++);
		outState.vit = stmt->column_int(col++);
		outState.dex = stmt->column_int(col++);
		outState.mag = stmt->column_int(col++);
		outState.chr = stmt->column_int(col++);
		outState.luck = stmt->column_int(col++);
		outState.exp = static_cast<uint32_t>(stmt->column_int(col++));
		outState.lu_pool = stmt->column_int(col++);
		outState.enemy_kill_count = stmt->column_int(col++);
		outState.pk_count = stmt->column_int(col++);
		outState.reward_gold = static_cast<uint32_t>(stmt->column_int(col++));
		outState.down_skill_index = stmt->column_int(col++);
		outState.id_num1 = stmt->column_int(col++);
		outState.id_num2 = stmt->column_int(col++);
		outState.id_num3 = stmt->column_int(col++);
		outState.sex = stmt->column_int(col++);
		outState.skin = stmt->column_int(col++);
		outState.hair_style = stmt->column_int(col++);
		outState.hair_color = stmt->column_int(col++);
		outState.underwear = stmt->column_int(col++);
		outState.hunger_status = stmt->column_int(col++);
		outState.timeleft_rating = stmt->column_int(col++);
		outState.timeleft_force_recall = stmt->column_int(col++);
		outState.timeleft_firm_stamina = stmt->column_int(col++);
		outState.penalty_block_year = stmt->column_int(col++);
		outState.penalty_block_month = stmt->column_int(col++);
		outState.penalty_block_day = stmt->column_int(col++);
		outState.quest_number = stmt->column_int(col++);
		outState.quest_id = stmt->column_int(col++);
		outState.current_quest_count = stmt->column_int(col++);
		outState.quest_reward_type = stmt->column_int(col++);
		outState.quest_reward_amount = stmt->column_int(col++);
		outState.contribution = stmt->column_int(col++);
		outState.war_contribution = stmt->column_int(col++);
		outState.quest_completed = stmt->column_int(col++);
		outState.special_event_id = stmt->column_int(col++);
		outState.super_attack_left = stmt->column_int(col++);
		outState.special_ability_time = stmt->column_int(col++);
		copy_text(outState.locked_map_name, stmt->column_string(col++));
		outState.locked_map_time = stmt->column_int(col++);
		outState.crusade_job = stmt->column_int(col++);
		outState.crusade_guid = static_cast<uint32_t>(stmt->column_int(col++));
		outState.construct_point = stmt->column_int(col++);
		outState.dead_penalty_time = stmt->column_int(col++);
		outState.party_id = stmt->column_int(col++);
		outState.gizon_item_upgrade_left = stmt->column_int(col++);
		outState.appearance.underwear_type = static_cast<uint8_t>(stmt->column_int(col++));
		outState.appearance.hair_color = static_cast<uint8_t>(stmt->column_int(col++));
		outState.appearance.hair_style = static_cast<uint8_t>(stmt->column_int(col++));
		outState.appearance.skin_color = static_cast<uint8_t>(stmt->column_int(col++));
		ok = true;
	}

	stmt.reset();
	return ok;
}

bool load_character_items(hb::server::db::player_db* db, std::string_view character_name, std::vector<item_row>& outItems)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2, "
		"touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3, "
		"cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value, "
		"enchant_bonus, pos_x, pos_y, is_equipped "
		"FROM character_items WHERE character_name = ? COLLATE NOCASE ORDER BY slot;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	if (!bind_text_ok(*stmt, 1, character_name))
	{
		return false;
	}
	outItems.clear();
	int step;
	while ((step = stmt->step()) == player_row)
	{
		item_row row = {};
		int col = 0;
		row.slot = stmt->column_int(col++);
		row.item_id = stmt->column_int(col++);
		row.count = stmt->column_int64(col++);
		row.touch_effect_type = stmt->column_int(col++);
		row.touch_effect_value1 = stmt->column_int(col++);
		row.touch_effect_value2 = stmt->column_int(col++);
		row.touch_effect_value3 = stmt->column_int(col++);
		row.item_color = stmt->column_int(col++);
		row.spec_effect_value1 = stmt->column_int(col++);
		row.spec_effect_value2 = stmt->column_int(col++);
		row.spec_effect_value3 = stmt->column_int(col++);
		row.cur_durability = stmt->column_int(col++);
		row.custom_made = stmt->column_int(col++);
		row.prefix_type = stmt->column_int(col++);
		row.prefix_value = stmt->column_int(col++);
		row.secondary_type = stmt->column_int(col++);
		row.secondary_value = stmt->column_int(col++);
		row.enchant_bonus = stmt->column_int(col++);
		row.pos_x = stmt->column_int(col++);
		row.pos_y = stmt->column_int(col++);
		row.is_equipped = stmt->column_int(col++);
		outItems.push_back(row);
	}

	stmt.reset();
	return step == player_done;
}

bool load_character_bank_items(hb::server::db::player_db* db, std::string_view character_name, std::vector<bank_item_row>& outItems)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2, "
		"touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3, "
		"cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value, "
		"enchant_bonus "
		"FROM character_bank_items WHERE character_name = ? COLLATE NOCASE ORDER BY slot;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	if (!bind_text_ok(*stmt, 1, character_name))
	{
		return false;
	}
	outItems.clear();
	int step;
	while ((step = stmt->step()) == player_row)
	{
		bank_item_row row = {};
		int col = 0;
		row.slot = stmt->column_int(col++);
		row.item_id = stmt->column_int(col++);
		row.count = stmt->column_int64(col++);
		row.touch_effect_type = stmt->column_int(col++);
		row.touch_effect_value1 = stmt->column_int(col++);
		row.touch_effect_value2 = stmt->column_int(col++);
		row.touch_effect_value3 = stmt->column_int(col++);
		row.item_color = stmt->column_int(col++);
		row.spec_effect_value1 = stmt->column_int(col++);
		row.spec_effect_value2 = stmt->column_int(col++);
		row.spec_effect_value3 = stmt->column_int(col++);
		row.cur_durability = stmt->column_int(col++);
		row.custom_made = stmt->column_int(col++);
		row.prefix_type = stmt->column_int(col++);
		row.prefix_value = stmt->column_int(col++);
		row.secondary_type = stmt->column_int(col++);
		row.secondary_value = stmt->column_int(col++);
		row.enchant_bonus = stmt->column_int(col++);
		outItems.push_back(row);
	}

	stmt.reset();
	return step == player_done;
}

bool load_character_item_positions(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outPositionsX, std::vector<indexed_value>& outPositionsY)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT slot, pos_x, pos_y FROM character_item_positions WHERE character_name = ? COLLATE NOCASE ORDER BY slot;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	if (!bind_text_ok(*stmt, 1, character_name))
	{
		return false;
	}
	outPositionsX.clear();
	outPositionsY.clear();
	int step;
	while ((step = stmt->step()) == player_row)
	{
		indexed_value pos_x = {};
		indexed_value pos_y = {};
		pos_x.index = stmt->column_int(0);
		pos_x.value = stmt->column_int(1);
		pos_y.index = pos_x.index;
		pos_y.value = stmt->column_int(2);
		outPositionsX.push_back(pos_x);
		outPositionsY.push_back(pos_y);
	}

	stmt.reset();
	return step == player_done;
}

bool load_character_item_equips(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outEquips)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT slot, is_equipped FROM character_item_equips WHERE character_name = ? COLLATE NOCASE ORDER BY slot;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	if (!bind_text_ok(*stmt, 1, character_name))
	{
		return false;
	}
	outEquips.clear();
	int step;
	while ((step = stmt->step()) == player_row)
	{
		indexed_value equip = {};
		equip.index = stmt->column_int(0);
		equip.value = stmt->column_int(1);
		outEquips.push_back(equip);
	}

	stmt.reset();
	return step == player_done;
}

bool load_character_magic_mastery(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outMastery)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT magic_index, mastery_value FROM character_magic_mastery WHERE character_name = ? COLLATE NOCASE ORDER BY magic_index;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	if (!bind_text_ok(*stmt, 1, character_name))
	{
		return false;
	}
	outMastery.clear();
	int step;
	while ((step = stmt->step()) == player_row)
	{
		indexed_value row = {};
		row.index = stmt->column_int(0);
		row.value = stmt->column_int(1);
		outMastery.push_back(row);
	}

	stmt.reset();
	return step == player_done;
}

bool load_character_skill_mastery(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outMastery)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT skill_index, mastery_value FROM character_skill_mastery WHERE character_name = ? COLLATE NOCASE ORDER BY skill_index;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	if (!bind_text_ok(*stmt, 1, character_name))
	{
		return false;
	}
	outMastery.clear();
	int step;
	while ((step = stmt->step()) == player_row)
	{
		indexed_value row = {};
		row.index = stmt->column_int(0);
		row.value = stmt->column_int(1);
		outMastery.push_back(row);
	}

	stmt.reset();
	return step == player_done;
}

bool load_character_skill_ssn(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outValues)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"SELECT skill_index, ssn_value FROM character_skill_ssn WHERE character_name = ? COLLATE NOCASE ORDER BY skill_index;";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	if (!bind_text_ok(*stmt, 1, character_name))
	{
		return false;
	}
	outValues.clear();
	int step;
	while ((step = stmt->step()) == player_row)
	{
		indexed_value row = {};
		row.index = stmt->column_int(0);
		row.value = stmt->column_int(1);
		outValues.push_back(row);
	}

	stmt.reset();
	return step == player_done;
}

bool load_equipped_item_appearances(hb::server::db::player_db* db, std::string_view character_name, std::vector<equipped_item>& outItems)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql = "SELECT item_id, item_color FROM character_items WHERE character_name = ? COLLATE NOCASE AND is_equipped = 1;";
	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	bind_text_ok(*stmt, 1, character_name);
	outItems.clear();
	while (stmt->step() == player_row)
	{
		equipped_item item = {};
		item.item_id = stmt->column_int(0);
		item.item_color = stmt->column_int(1);
		outItems.push_back(item);
	}

	stmt.reset();
	return true;
}

bool insert_character_state(hb::server::db::player_db* db, const character_state& state)
{
	if (db == nullptr)
	{
		return false;
	}

	const std::string timestamp = hb::time::format_timestamp(hb::time::local_time::now());

	constexpr std::string_view sql =
		"INSERT INTO characters("
		" account_name, character_name, created_at, profile, location, "
		" map_name, map_x, map_y, hp, mp, sp, level, rating, str, intl, vit, dex, mag, chr, luck, exp, "
		" lu_pool, enemy_kill_count, pk_count, reward_gold, downskill_index, id_num1, id_num2, id_num3, "
		" gender, skin, hairstyle, haircolor, underwear, hunger_status, timeleft_rating, "
		" timeleft_force_recall, timeleft_firm_staminar, penalty_block_year, "
		" penalty_block_month, penalty_block_day, quest_number, quest_id, current_quest_count, "
		" quest_reward_type, quest_reward_amount, contribution, war_contribution, quest_completed, "
		" special_event_id, super_attack_left, "
		" special_ability_time, locked_map_name, locked_map_time, crusade_job, crusade_guid, "
		" construct_point, dead_penalty_time, party_id, gizon_item_upgrade_left,"
		" underwear_type, hair_color, hair_style, skin_color"
		") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	int col = 1;
	bool ok = true;
	ok &= bind_text_ok(*stmt, col++, state.account_name);
	ok &= bind_text_ok(*stmt, col++, state.character_name);
	ok &= bind_text_ok(*stmt, col++, timestamp);
	ok &= bind_text_ok(*stmt, col++, state.profile);
	ok &= bind_text_ok(*stmt, col++, state.location);
	ok &= bind_text_ok(*stmt, col++, state.map_name);
	ok &= (stmt->bind_int(col++, state.map_x) == player_ok);
	ok &= (stmt->bind_int(col++, state.map_y) == player_ok);
	ok &= (stmt->bind_int(col++, state.hp) == player_ok);
	ok &= (stmt->bind_int(col++, state.mp) == player_ok);
	ok &= (stmt->bind_int(col++, state.sp) == player_ok);
	ok &= (stmt->bind_int(col++, state.level) == player_ok);
	ok &= (stmt->bind_int(col++, state.rating) == player_ok);
	ok &= (stmt->bind_int(col++, state.str) == player_ok);
	ok &= (stmt->bind_int(col++, state.intl) == player_ok);
	ok &= (stmt->bind_int(col++, state.vit) == player_ok);
	ok &= (stmt->bind_int(col++, state.dex) == player_ok);
	ok &= (stmt->bind_int(col++, state.mag) == player_ok);
	ok &= (stmt->bind_int(col++, state.chr) == player_ok);
	ok &= (stmt->bind_int(col++, state.luck) == player_ok);
	ok &= (stmt->bind_int(col++, static_cast<int>(state.exp)) == player_ok);
	ok &= (stmt->bind_int(col++, state.lu_pool) == player_ok);
	ok &= (stmt->bind_int(col++, state.enemy_kill_count) == player_ok);
	ok &= (stmt->bind_int(col++, state.pk_count) == player_ok);
	ok &= (stmt->bind_int(col++, static_cast<int>(state.reward_gold)) == player_ok);
	ok &= (stmt->bind_int(col++, state.down_skill_index) == player_ok);
	ok &= (stmt->bind_int(col++, state.id_num1) == player_ok);
	ok &= (stmt->bind_int(col++, state.id_num2) == player_ok);
	ok &= (stmt->bind_int(col++, state.id_num3) == player_ok);
	ok &= (stmt->bind_int(col++, state.sex) == player_ok);
	ok &= (stmt->bind_int(col++, state.skin) == player_ok);
	ok &= (stmt->bind_int(col++, state.hair_style) == player_ok);
	ok &= (stmt->bind_int(col++, state.hair_color) == player_ok);
	ok &= (stmt->bind_int(col++, state.underwear) == player_ok);
	ok &= (stmt->bind_int(col++, state.hunger_status) == player_ok);
	ok &= (stmt->bind_int(col++, state.timeleft_rating) == player_ok);
	ok &= (stmt->bind_int(col++, state.timeleft_force_recall) == player_ok);
	ok &= (stmt->bind_int(col++, state.timeleft_firm_stamina) == player_ok);
	ok &= (stmt->bind_int(col++, state.penalty_block_year) == player_ok);
	ok &= (stmt->bind_int(col++, state.penalty_block_month) == player_ok);
	ok &= (stmt->bind_int(col++, state.penalty_block_day) == player_ok);
	ok &= (stmt->bind_int(col++, state.quest_number) == player_ok);
	ok &= (stmt->bind_int(col++, state.quest_id) == player_ok);
	ok &= (stmt->bind_int(col++, state.current_quest_count) == player_ok);
	ok &= (stmt->bind_int(col++, state.quest_reward_type) == player_ok);
	ok &= (stmt->bind_int(col++, state.quest_reward_amount) == player_ok);
	ok &= (stmt->bind_int(col++, state.contribution) == player_ok);
	ok &= (stmt->bind_int(col++, state.war_contribution) == player_ok);
	ok &= (stmt->bind_int(col++, state.quest_completed) == player_ok);
	ok &= (stmt->bind_int(col++, state.special_event_id) == player_ok);
	ok &= (stmt->bind_int(col++, state.super_attack_left) == player_ok);
	ok &= (stmt->bind_int(col++, state.special_ability_time) == player_ok);
	ok &= bind_text_ok(*stmt, col++, state.locked_map_name);
	ok &= (stmt->bind_int(col++, state.locked_map_time) == player_ok);
	ok &= (stmt->bind_int(col++, state.crusade_job) == player_ok);
	ok &= (stmt->bind_int(col++, static_cast<int>(state.crusade_guid)) == player_ok);
	ok &= (stmt->bind_int(col++, state.construct_point) == player_ok);
	ok &= (stmt->bind_int(col++, state.dead_penalty_time) == player_ok);
	ok &= (stmt->bind_int(col++, state.party_id) == player_ok);
	ok &= (stmt->bind_int(col++, state.gizon_item_upgrade_left) == player_ok);
	ok &= (stmt->bind_int(col++, state.appearance.underwear_type) == player_ok);
	ok &= (stmt->bind_int(col++, state.appearance.hair_color) == player_ok);
	ok &= (stmt->bind_int(col++, state.appearance.hair_style) == player_ok);
	ok &= (stmt->bind_int(col++, state.appearance.skin_color) == player_ok);

	if (ok)
	{
		ok = stmt->step() == player_done;
	}

	stmt.reset();
	return ok;
}

bool insert_character_items(hb::server::db::player_db* db, std::string_view character_name, const std::vector<item_row>& items)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"INSERT INTO character_items("
		" character_name, slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2,"
		" touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3,"
		" cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value,"
		" enchant_bonus, pos_x, pos_y, is_equipped"
		") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	for (const auto& item : items)
	{
		stmt->reset();
		int col = 1;
		bool ok = true;
		ok &= bind_text_ok(*stmt, col++, character_name);
		ok &= (stmt->bind_int(col++, item.slot) == player_ok);
		ok &= (stmt->bind_int(col++, item.item_id) == player_ok);
		ok &= (stmt->bind_int64(col++, item.count) == player_ok);
		ok &= (stmt->bind_int(col++, item.touch_effect_type) == player_ok);
		ok &= (stmt->bind_int(col++, item.touch_effect_value1) == player_ok);
		ok &= (stmt->bind_int(col++, item.touch_effect_value2) == player_ok);
		ok &= (stmt->bind_int(col++, item.touch_effect_value3) == player_ok);
		ok &= (stmt->bind_int(col++, item.item_color) == player_ok);
		ok &= (stmt->bind_int(col++, item.spec_effect_value1) == player_ok);
		ok &= (stmt->bind_int(col++, item.spec_effect_value2) == player_ok);
		ok &= (stmt->bind_int(col++, item.spec_effect_value3) == player_ok);
		ok &= (stmt->bind_int(col++, item.cur_durability) == player_ok);
		ok &= (stmt->bind_int(col++, item.custom_made) == player_ok);
		ok &= (stmt->bind_int(col++, item.prefix_type) == player_ok);
		ok &= (stmt->bind_int(col++, item.prefix_value) == player_ok);
		ok &= (stmt->bind_int(col++, item.secondary_type) == player_ok);
		ok &= (stmt->bind_int(col++, item.secondary_value) == player_ok);
		ok &= (stmt->bind_int(col++, item.enchant_bonus) == player_ok);
		ok &= (stmt->bind_int(col++, item.pos_x) == player_ok);
		ok &= (stmt->bind_int(col++, item.pos_y) == player_ok);
		ok &= (stmt->bind_int(col++, item.is_equipped) == player_ok);
		if (!ok || stmt->step() != player_done)
		{
			stmt.reset();
			return false;
		}
	}

	stmt.reset();
	return true;
}

bool insert_character_bank_items(hb::server::db::player_db* db, std::string_view character_name, const std::vector<bank_item_row>& items)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"INSERT INTO character_bank_items("
		" character_name, slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2,"
		" touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3,"
		" cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value,"
		" enchant_bonus"
		") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	for (const auto& item : items)
	{
		stmt->reset();
		int col = 1;
		bool ok = true;
		ok &= bind_text_ok(*stmt, col++, character_name);
		ok &= (stmt->bind_int(col++, item.slot) == player_ok);
		ok &= (stmt->bind_int(col++, item.item_id) == player_ok);
		ok &= (stmt->bind_int64(col++, item.count) == player_ok);
		ok &= (stmt->bind_int(col++, item.touch_effect_type) == player_ok);
		ok &= (stmt->bind_int(col++, item.touch_effect_value1) == player_ok);
		ok &= (stmt->bind_int(col++, item.touch_effect_value2) == player_ok);
		ok &= (stmt->bind_int(col++, item.touch_effect_value3) == player_ok);
		ok &= (stmt->bind_int(col++, item.item_color) == player_ok);
		ok &= (stmt->bind_int(col++, item.spec_effect_value1) == player_ok);
		ok &= (stmt->bind_int(col++, item.spec_effect_value2) == player_ok);
		ok &= (stmt->bind_int(col++, item.spec_effect_value3) == player_ok);
		ok &= (stmt->bind_int(col++, item.cur_durability) == player_ok);
		ok &= (stmt->bind_int(col++, item.custom_made) == player_ok);
		ok &= (stmt->bind_int(col++, item.prefix_type) == player_ok);
		ok &= (stmt->bind_int(col++, item.prefix_value) == player_ok);
		ok &= (stmt->bind_int(col++, item.secondary_type) == player_ok);
		ok &= (stmt->bind_int(col++, item.secondary_value) == player_ok);
		ok &= (stmt->bind_int(col++, item.enchant_bonus) == player_ok);
		if (!ok || stmt->step() != player_done)
		{
			stmt.reset();
			return false;
		}
	}

	stmt.reset();
	return true;
}

bool insert_character_item_positions(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& positionsX, const std::vector<indexed_value>& positionsY)
{
	if (db == nullptr || positionsX.size() != positionsY.size())
	{
		return false;
	}

	constexpr std::string_view sql =
		"INSERT INTO character_item_positions(character_name, slot, pos_x, pos_y) VALUES(?,?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	for (size_t i = 0; i < positionsX.size(); i++)
	{
		stmt->reset();
		bool ok = true;
		ok &= bind_text_ok(*stmt, 1, character_name);
		ok &= (stmt->bind_int(2, positionsX[i].index) == player_ok);
		ok &= (stmt->bind_int(3, positionsX[i].value) == player_ok);
		ok &= (stmt->bind_int(4, positionsY[i].value) == player_ok);
		if (!ok || stmt->step() != player_done)
		{
			stmt.reset();
			return false;
		}
	}

	stmt.reset();
	return true;
}

bool insert_character_item_equips(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& equips)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"INSERT INTO character_item_equips(character_name, slot, is_equipped) VALUES(?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	for (const auto& equip : equips)
	{
		stmt->reset();
		bool ok = true;
		ok &= bind_text_ok(*stmt, 1, character_name);
		ok &= (stmt->bind_int(2, equip.index) == player_ok);
		ok &= (stmt->bind_int(3, equip.value) == player_ok);
		if (!ok || stmt->step() != player_done)
		{
			stmt.reset();
			return false;
		}
	}

	stmt.reset();
	return true;
}

bool insert_character_magic_mastery(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& mastery)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"INSERT INTO character_magic_mastery(character_name, magic_index, mastery_value) VALUES(?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	for (const auto& entry : mastery)
	{
		stmt->reset();
		bool ok = true;
		ok &= bind_text_ok(*stmt, 1, character_name);
		ok &= (stmt->bind_int(2, entry.index) == player_ok);
		ok &= (stmt->bind_int(3, entry.value) == player_ok);
		if (!ok || stmt->step() != player_done)
		{
			stmt.reset();
			return false;
		}
	}

	stmt.reset();
	return true;
}

bool insert_character_skill_mastery(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& mastery)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"INSERT INTO character_skill_mastery(character_name, skill_index, mastery_value) VALUES(?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	for (const auto& entry : mastery)
	{
		stmt->reset();
		bool ok = true;
		ok &= bind_text_ok(*stmt, 1, character_name);
		ok &= (stmt->bind_int(2, entry.index) == player_ok);
		ok &= (stmt->bind_int(3, entry.value) == player_ok);
		if (!ok || stmt->step() != player_done)
		{
			stmt.reset();
			return false;
		}
	}

	stmt.reset();
	return true;
}

bool insert_character_skill_ssn(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& values)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"INSERT INTO character_skill_ssn(character_name, skill_index, ssn_value) VALUES(?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	for (const auto& entry : values)
	{
		stmt->reset();
		bool ok = true;
		ok &= bind_text_ok(*stmt, 1, character_name);
		ok &= (stmt->bind_int(2, entry.index) == player_ok);
		ok &= (stmt->bind_int(3, entry.value) == player_ok);
		if (!ok || stmt->step() != player_done)
		{
			stmt.reset();
			return false;
		}
	}

	stmt.reset();
	return true;
}

bool insert_account_record(hb::server::db::player_db* db, const account_record& data)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"INSERT INTO accounts("
		" account_name, password_hash, password_salt, email, created_at, password_changed_at, last_ip"
		") VALUES(?,?,?,?,?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		hb::logger::error("SQLite: account insert prepare failed: {}", db->last_error());
		return false;
	}

	bool ok =
		bind_text_ok(*stmt, 1, data.name) &&
		bind_text_ok(*stmt, 2, data.password_hash) &&
		bind_text_ok(*stmt, 3, data.password_salt) &&
		bind_text_ok(*stmt, 4, data.email) &&
		bind_text_ok(*stmt, 5, data.created_at) &&
		bind_text_ok(*stmt, 6, data.password_changed_at) &&
		bind_text_ok(*stmt, 7, data.last_ip);

	if (ok)
	{
		ok = stmt->step() == player_done;
	}

	if (!ok)
	{
		hb::logger::error("SQLite: account insert failed: {}", db->last_error());
	}

	stmt.reset();
	return ok;
}

bool insert_character_record(hb::server::db::player_db* db, const character_record& data)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql =
		"INSERT INTO characters("
		" character_name, account_name, created_at,"
		" underwear_type, hair_color, hair_style, skin_color,"
		" level, exp, map_name, map_x, map_y, hp, mp, sp, str, vit, dex, intl, mag, chr,"
		" gender, skin, hairstyle, haircolor, underwear"
		") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		hb::logger::error("SQLite: character insert prepare failed: {}", db->last_error());
		return false;
	}

	int idx = 1;
	bool ok = true;
	ok &= bind_text_ok(*stmt, idx++, data.character_name);
	ok &= bind_text_ok(*stmt, idx++, data.account_name);
	ok &= bind_text_ok(*stmt, idx++, data.created_at);
	ok &= (stmt->bind_int(idx++, data.appearance.underwear_type) == player_ok);
	ok &= (stmt->bind_int(idx++, data.appearance.hair_color) == player_ok);
	ok &= (stmt->bind_int(idx++, data.appearance.hair_style) == player_ok);
	ok &= (stmt->bind_int(idx++, data.appearance.skin_color) == player_ok);
	ok &= (stmt->bind_int(idx++, data.level) == player_ok);
	ok &= (stmt->bind_int(idx++, static_cast<int>(data.exp)) == player_ok);
	ok &= bind_text_ok(*stmt, idx++, data.map_name);
	ok &= (stmt->bind_int(idx++, data.map_x) == player_ok);
	ok &= (stmt->bind_int(idx++, data.map_y) == player_ok);
	ok &= (stmt->bind_int(idx++, data.hp) == player_ok);
	ok &= (stmt->bind_int(idx++, data.mp) == player_ok);
	ok &= (stmt->bind_int(idx++, data.sp) == player_ok);
	ok &= (stmt->bind_int(idx++, data.str) == player_ok);
	ok &= (stmt->bind_int(idx++, data.vit) == player_ok);
	ok &= (stmt->bind_int(idx++, data.dex) == player_ok);
	ok &= (stmt->bind_int(idx++, data.intl) == player_ok);
	ok &= (stmt->bind_int(idx++, data.mag) == player_ok);
	ok &= (stmt->bind_int(idx++, data.chr) == player_ok);
	ok &= (stmt->bind_int(idx++, data.gender) == player_ok);
	ok &= (stmt->bind_int(idx++, data.skin) == player_ok);
	ok &= (stmt->bind_int(idx++, data.hair_style) == player_ok);
	ok &= (stmt->bind_int(idx++, data.hair_color) == player_ok);
	ok &= (stmt->bind_int(idx++, data.underwear) == player_ok);

	if (ok)
	{
		ok = stmt->step() == player_done;
	}

	if (!ok)
	{
		hb::logger::error("SQLite: character insert failed: {}", db->last_error());
	}

	stmt.reset();
	return ok;
}

bool delete_character_data(hb::server::db::player_db* db, std::string_view account_name, std::string_view character_name)
{
	if (db == nullptr)
	{
		return false;
	}

	constexpr std::string_view sql = "DELETE FROM characters WHERE character_name = ? COLLATE NOCASE AND account_name = ? COLLATE NOCASE;";
	auto stmt = db->prepare(sql);
	if (!stmt)
	{
		return false;
	}

	bool ok = bind_text_ok(*stmt, 1, character_name) && bind_text_ok(*stmt, 2, account_name) &&
		stmt->step() == player_done && db->changes() == 1;
	stmt.reset();
	return ok;
}

bool save_character_snapshot(hb::server::db::player_db* db, const CClient* client)
{
	if (db == nullptr || client == nullptr)
	{
		hb::logger::error("SQLite: save snapshot failed, null db or client");
		return false;
	}

	// logs the real SQLite error before the rollback clears it
	auto FailAndRollback = [&](std::string_view stage)
	{
		hb::logger::error("SQLite: save snapshot failed at [{}]: {}", stage, db->last_error());
		player_rollback(db);
	};

	if (!player_begin(db))
	{
		hb::logger::error("SQLite: save snapshot BEGIN failed");
		return false;
	}

	const std::string timestamp = hb::time::format_timestamp(hb::time::local_time::now());

	constexpr std::string_view upsertSql =
		"INSERT INTO characters("
		" account_name, character_name, created_at, profile, location,"
		" map_name, map_x, map_y, hp, mp, sp, level, rating, str, intl, vit, dex, mag, chr, luck, exp,"
		" lu_pool, enemy_kill_count, pk_count, reward_gold, downskill_index, id_num1, id_num2, id_num3,"
		" gender, skin, hairstyle, haircolor, underwear, hunger_status, timeleft_rating,"
		" timeleft_force_recall, timeleft_firm_staminar, penalty_block_year,"
		" penalty_block_month, penalty_block_day, quest_number, quest_id, current_quest_count,"
		" quest_reward_type, quest_reward_amount, contribution, war_contribution, quest_completed,"
		" special_event_id, super_attack_left,"
		" special_ability_time, locked_map_name, locked_map_time, crusade_job, crusade_guid,"
		" construct_point, dead_penalty_time, party_id, gizon_item_upgrade_left,"
		" underwear_type, hair_color, hair_style, skin_color"
		") VALUES(?,?,?,"
		"?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"
		// An upsert, not INSERT OR REPLACE: REPLACE deletes the row first, and every child table cascades on that
		// delete (HH-0185). created_at is left out of the SET list, so it keeps the row's creation time; the save time
		// bound for it is used only when the row is new. character_name is the key and is not rewritten.
		" ON CONFLICT(character_name) DO UPDATE SET"
		" account_name = excluded.account_name, profile = excluded.profile, location = excluded.location,"
		" map_name = excluded.map_name, map_x = excluded.map_x, map_y = excluded.map_y, hp = excluded.hp,"
		" mp = excluded.mp, sp = excluded.sp, level = excluded.level, rating = excluded.rating, str = excluded.str,"
		" intl = excluded.intl, vit = excluded.vit, dex = excluded.dex, mag = excluded.mag, chr = excluded.chr,"
		" luck = excluded.luck, exp = excluded.exp, lu_pool = excluded.lu_pool,"
		" enemy_kill_count = excluded.enemy_kill_count, pk_count = excluded.pk_count,"
		" reward_gold = excluded.reward_gold, downskill_index = excluded.downskill_index,"
		" id_num1 = excluded.id_num1, id_num2 = excluded.id_num2, id_num3 = excluded.id_num3,"
		" gender = excluded.gender, skin = excluded.skin, hairstyle = excluded.hairstyle,"
		" haircolor = excluded.haircolor, underwear = excluded.underwear, hunger_status = excluded.hunger_status,"
		" timeleft_rating = excluded.timeleft_rating, timeleft_force_recall = excluded.timeleft_force_recall,"
		" timeleft_firm_staminar = excluded.timeleft_firm_staminar,"
		" penalty_block_year = excluded.penalty_block_year, penalty_block_month = excluded.penalty_block_month,"
		" penalty_block_day = excluded.penalty_block_day, quest_number = excluded.quest_number,"
		" quest_id = excluded.quest_id, current_quest_count = excluded.current_quest_count,"
		" quest_reward_type = excluded.quest_reward_type, quest_reward_amount = excluded.quest_reward_amount,"
		" contribution = excluded.contribution, war_contribution = excluded.war_contribution,"
		" quest_completed = excluded.quest_completed, special_event_id = excluded.special_event_id,"
		" super_attack_left = excluded.super_attack_left, special_ability_time = excluded.special_ability_time,"
		" locked_map_name = excluded.locked_map_name, locked_map_time = excluded.locked_map_time,"
		" crusade_job = excluded.crusade_job, crusade_guid = excluded.crusade_guid,"
		" construct_point = excluded.construct_point, dead_penalty_time = excluded.dead_penalty_time,"
		" party_id = excluded.party_id, gizon_item_upgrade_left = excluded.gizon_item_upgrade_left,"
		" underwear_type = excluded.underwear_type, hair_color = excluded.hair_color,"
		" hair_style = excluded.hair_style, skin_color = excluded.skin_color;";

	auto stmt = db->prepare(upsertSql);
	if (!stmt)
	{
		hb::logger::error("SQLite: save snapshot upsert prepare failed: {}", db->last_error());
		player_rollback(db);
		return false;
	}

	int idx = 1;
	bool ok = true;
	ok &= bind_text_ok(*stmt, idx++, client->m_account_name);
	ok &= bind_text_ok(*stmt, idx++, client->m_char_name);
	ok &= bind_text_ok(*stmt, idx++, timestamp); // created_at of a new row only
	ok &= bind_text_ok(*stmt, idx++, client->m_profile);
	ok &= bind_text_ok(*stmt, idx++, client->m_location);
	ok &= bind_text_ok(*stmt, idx++, client->m_map_name);
	ok &= (stmt->bind_int(idx++, client->m_x) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_y) == player_ok);
	// A dead character is saved with 30 HP, as 3.82 did, so it logs back in alive at the respawn point (HH-0160)
	constexpr int dead_save_hp = 30;
	ok &= (stmt->bind_int(idx++, client->m_hp > 0 ? client->m_hp : dead_save_hp) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_mp) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_sp) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_level) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_rating) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_str) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_int) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_vit) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_dex) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_mag) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_charisma) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_luck) == player_ok);
	ok &= (stmt->bind_int(idx++, static_cast<int>(client->m_exp)) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_levelup_pool) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_enemy_kill_count) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_player_kill_count) == player_ok);
	ok &= (stmt->bind_int(idx++, static_cast<int>(client->m_reward_gold)) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_down_skill_index) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_char_id_num1) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_char_id_num2) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_char_id_num3) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_sex) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_skin) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_hair_style) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_hair_color) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_underwear) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_hunger_status) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_time_left_rating) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_time_left_force_recall) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_time_left_firm_stamina) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_penalty_block_year) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_penalty_block_month) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_penalty_block_day) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_quest) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_quest_id) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_cur_quest_count) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_quest_reward_type) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_quest_reward_amount) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_contribution) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_war_contribution) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_is_quest_completed ? 1 : 0) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_special_event_id) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_super_attack_left) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_special_ability_time) == player_ok);
	ok &= bind_text_ok(*stmt, idx++, client->m_locked_map_name);
	ok &= (stmt->bind_int(idx++, client->m_locked_map_time) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_crusade_duty) == player_ok);
	ok &= (stmt->bind_int(idx++, static_cast<int>(client->m_crusade_guid)) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_construction_point) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_dead_penalty_time) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_party_id) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_gizon_item_upgrade_left) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_appearance.underwear_type) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_appearance.hair_color) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_appearance.hair_style) == player_ok);
	ok &= (stmt->bind_int(idx++, client->m_appearance.skin_color) == player_ok);

	if (!ok)
	{
		hb::logger::error("SQLite: save snapshot upsert bind failed at idx {}: {}", idx - 1, db->last_error());
		stmt.reset();
		player_rollback(db);
		return false;
	}

	int stepRc = stmt->step();
	if (stepRc != player_done)
	{
		hb::logger::error("SQLite: save snapshot upsert step failed (rc={}): {}", stepRc, db->last_error());
		stmt.reset();
		player_rollback(db);
		return false;
	}
	stmt.reset();

	constexpr std::string_view deleteItemsSql = "DELETE FROM character_items WHERE character_name = ? COLLATE NOCASE;";
	constexpr std::string_view deleteBankSql = "DELETE FROM character_bank_items WHERE character_name = ? COLLATE NOCASE;";
	constexpr std::string_view deletePosSql = "DELETE FROM character_item_positions WHERE character_name = ? COLLATE NOCASE;";
	constexpr std::string_view deleteEquipSql = "DELETE FROM character_item_equips WHERE character_name = ? COLLATE NOCASE;";
	constexpr std::string_view deleteMagicSql = "DELETE FROM character_magic_mastery WHERE character_name = ? COLLATE NOCASE;";
	constexpr std::string_view deleteSkillSql = "DELETE FROM character_skill_mastery WHERE character_name = ? COLLATE NOCASE;";
	constexpr std::string_view deleteSsnSql = "DELETE FROM character_skill_ssn WHERE character_name = ? COLLATE NOCASE;";

	constexpr std::string_view deleteStatements[] =
	{
		deleteItemsSql, deleteBankSql, deletePosSql, deleteEquipSql, deleteMagicSql, deleteSkillSql, deleteSsnSql
	};

	for (const std::string_view deleteSql : deleteStatements)
	{
		if (!(stmt = db->prepare(deleteSql)))
		{
			hb::logger::error("SQLite: save snapshot delete prepare failed: {} | SQL: {}", db->last_error(), deleteSql);
			player_rollback(db);
			return false;
		}
		bind_text_ok(*stmt, 1, client->m_char_name);
		int rc = stmt->step();
		stmt.reset();
		if (rc != player_done)
		{
			hb::logger::error("SQLite: save snapshot delete step failed (rc={}): {} | SQL: {}", rc, db->last_error(), deleteSql);
			player_rollback(db);
			return false;
		}
	}

	constexpr std::string_view insertItemSql =
		"INSERT INTO character_items("
		" character_name, slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2,"
		" touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3,"
		" cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value,"
		" enchant_bonus, pos_x, pos_y, is_equipped"
		") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

	if (!(stmt = db->prepare(insertItemSql)))
	{
		hb::logger::error("SQLite: save snapshot item insert prepare failed: {}", db->last_error());
		player_rollback(db);
		return false;
	}

	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		if (client->m_item_list[i] == nullptr)
		{
			continue;
		}
		stmt->reset();
		int col = 1;
		ok = true;
		ok &= bind_text_ok(*stmt, col++, client->m_char_name);
		ok &= (stmt->bind_int(col++, i) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_id_num) == player_ok);
		ok &= (stmt->bind_int64(col++, static_cast<int64_t>(client->m_item_list[i]->m_instance.count)) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.touch_effect_type) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.touch_effect_value1) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.touch_effect_value2) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.touch_effect_value3) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.item_color) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.special_effect_value1) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.special_effect_value2) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.special_effect_value3) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.cur_durability) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.custom_made ? 1 : 0) == player_ok);
		ok &= (stmt->bind_int(col++, static_cast<int>(client->m_item_list[i]->m_instance.prefix_type)) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.prefix_value) == player_ok);
		ok &= (stmt->bind_int(col++, static_cast<int>(client->m_item_list[i]->m_instance.secondary_type)) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.secondary_value) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_list[i]->m_instance.enchant_bonus) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_pos_list[i].x) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_pos_list[i].y) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_is_item_equipped[i] ? 1 : 0) == player_ok);

		if (ok)
		{
			int rc = stmt->step();
			ok = rc == player_done;
			if (!ok)
			{
				hb::logger::error("SQLite: save snapshot item[{}] step failed (rc={}): {}", i, rc, db->last_error());
			}
		}
		else
		{
			hb::logger::error("SQLite: save snapshot item[{}] bind failed", i);
		}
		if (!ok)
		{
			stmt.reset();
			player_rollback(db);
			return false;
		}
	}
	stmt.reset();

	constexpr std::string_view insertBankSql =
		"INSERT INTO character_bank_items("
		" character_name, slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2,"
		" touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3,"
		" cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value,"
		" enchant_bonus"
		") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

	if (!(stmt = db->prepare(insertBankSql)))
	{
		FailAndRollback("bank_items prepare");
		return false;
	}

	for(int i = 0; i < hb::shared::limits::MaxBankItems; i++)
	{
		if (client->m_item_in_bank_list[i] == nullptr)
		{
			continue;
		}
		stmt->reset();
		int col = 1;
		ok = true;
		ok &= bind_text_ok(*stmt, col++, client->m_char_name);
		ok &= (stmt->bind_int(col++, i) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_id_num) == player_ok);
		ok &= (stmt->bind_int64(col++, static_cast<int64_t>(client->m_item_in_bank_list[i]->m_instance.count)) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.touch_effect_type) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.touch_effect_value1) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.touch_effect_value2) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.touch_effect_value3) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.item_color) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.special_effect_value1) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.special_effect_value2) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.special_effect_value3) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.cur_durability) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.custom_made ? 1 : 0) == player_ok);
		ok &= (stmt->bind_int(col++, static_cast<int>(client->m_item_in_bank_list[i]->m_instance.prefix_type)) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.prefix_value) == player_ok);
		ok &= (stmt->bind_int(col++, static_cast<int>(client->m_item_in_bank_list[i]->m_instance.secondary_type)) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.secondary_value) == player_ok);
		ok &= (stmt->bind_int(col++, client->m_item_in_bank_list[i]->m_instance.enchant_bonus) == player_ok);

		if (ok)
		{
			ok = stmt->step() == player_done;
		}
		if (!ok)
		{
			stmt.reset();
			FailAndRollback("bank_items step/bind");
			return false;
		}
	}
	stmt.reset();

	constexpr std::string_view insertPosSql =
		"INSERT INTO character_item_positions(character_name, slot, pos_x, pos_y)"
		" VALUES(?,?,?,?);";
	if (!(stmt = db->prepare(insertPosSql)))
	{
		FailAndRollback("item_positions prepare");
		return false;
	}
	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		stmt->reset();
		ok = true;
		ok &= bind_text_ok(*stmt, 1, client->m_char_name);
		ok &= (stmt->bind_int(2, i) == player_ok);
		ok &= (stmt->bind_int(3, client->m_item_pos_list[i].x) == player_ok);
		ok &= (stmt->bind_int(4, client->m_item_pos_list[i].y) == player_ok);
		if (ok)
		{
			ok = stmt->step() == player_done;
		}
		if (!ok)
		{
			stmt.reset();
			FailAndRollback("item_positions step/bind");
			return false;
		}
	}
	stmt.reset();

	constexpr std::string_view insertEquipSql =
		"INSERT INTO character_item_equips(character_name, slot, is_equipped)"
		" VALUES(?,?,?);";
	if (!(stmt = db->prepare(insertEquipSql)))
	{
		FailAndRollback("item_equips prepare");
		return false;
	}
	for(int i = 0; i < hb::shared::limits::MaxItems; i++)
	{
		stmt->reset();
		ok = true;
		ok &= bind_text_ok(*stmt, 1, client->m_char_name);
		ok &= (stmt->bind_int(2, i) == player_ok);
		ok &= (stmt->bind_int(3, client->m_is_item_equipped[i] ? 1 : 0) == player_ok);
		if (ok)
		{
			ok = stmt->step() == player_done;
		}
		if (!ok)
		{
			stmt.reset();
			FailAndRollback("item_equips step/bind");
			return false;
		}
	}
	stmt.reset();

	constexpr std::string_view insertMagicSql =
		"INSERT INTO character_magic_mastery(character_name, magic_index, mastery_value)"
		" VALUES(?,?,?);";
	if (!(stmt = db->prepare(insertMagicSql)))
	{
		FailAndRollback("magic_mastery prepare");
		return false;
	}
	for(int i = 0; i < hb::shared::limits::MaxMagicType; i++)
	{
		stmt->reset();
		ok = true;
		ok &= bind_text_ok(*stmt, 1, client->m_char_name);
		ok &= (stmt->bind_int(2, i) == player_ok);
		ok &= (stmt->bind_int(3, client->m_magic_mastery[i]) == player_ok);
		if (ok)
		{
			ok = stmt->step() == player_done;
		}
		if (!ok)
		{
			stmt.reset();
			FailAndRollback("magic_mastery step/bind");
			return false;
		}
	}
	stmt.reset();

	constexpr std::string_view insertSkillSql =
		"INSERT INTO character_skill_mastery(character_name, skill_index, mastery_value)"
		" VALUES(?,?,?);";
	if (!(stmt = db->prepare(insertSkillSql)))
	{
		FailAndRollback("skill_mastery prepare");
		return false;
	}
	for(int i = 0; i < hb::shared::limits::MaxSkillType; i++)
	{
		stmt->reset();
		ok = true;
		ok &= bind_text_ok(*stmt, 1, client->m_char_name);
		ok &= (stmt->bind_int(2, i) == player_ok);
		ok &= (stmt->bind_int(3, client->m_skill_mastery[i]) == player_ok);
		if (ok)
		{
			ok = stmt->step() == player_done;
		}
		if (!ok)
		{
			stmt.reset();
			FailAndRollback("skill_mastery step/bind");
			return false;
		}
	}
	stmt.reset();

	constexpr std::string_view insertSsnSql =
		"INSERT INTO character_skill_ssn(character_name, skill_index, ssn_value)"
		" VALUES(?,?,?);";
	if (!(stmt = db->prepare(insertSsnSql)))
	{
		FailAndRollback("skill_ssn prepare");
		return false;
	}
	for(int i = 0; i < hb::shared::limits::MaxSkillType; i++)
	{
		stmt->reset();
		ok = true;
		ok &= bind_text_ok(*stmt, 1, client->m_char_name);
		ok &= (stmt->bind_int(2, i) == player_ok);
		ok &= (stmt->bind_int(3, client->m_skill_progress[i]) == player_ok);
		if (ok)
		{
			ok = stmt->step() == player_done;
		}
		if (!ok)
		{
			stmt.reset();
			FailAndRollback("skill_ssn step/bind");
			return false;
		}
	}
	stmt.reset();

	if (!player_commit(db))
	{
		FailAndRollback("COMMIT");
		return false;
	}
	return true;
}

row_lookup find_character_name(std::string_view character_name)
{
	return find_row("SELECT 1 FROM characters WHERE character_name = ? COLLATE NOCASE LIMIT 1", character_name);
}

bool character_name_exists_globally(std::string_view character_name)
{
	return find_character_name(character_name) == row_lookup::found;
}

row_lookup find_account_name(std::string_view account_name)
{
	return find_row("SELECT 1 FROM accounts WHERE account_name = ? COLLATE NOCASE LIMIT 1", account_name);
}

bool account_name_exists(std::string_view account_name)
{
	return find_account_name(account_name) == row_lookup::found;
}

bool load_block_list(hb::server::db::player_db* db, std::string_view account_name, std::vector<std::pair<std::string, std::string>>& outBlocks)
{
	outBlocks.clear();
	if (db == nullptr)
		return false;

	constexpr std::string_view sql = "SELECT blocked_account_name, blocked_character_name FROM block_list WHERE account_name = ? COLLATE NOCASE";
	auto stmt = db->prepare(sql);
	if (!stmt)
		return false;

	bool ok = bind_text_ok(*stmt, 1, account_name);
	int rc = player_done;
	while (ok && (rc = stmt->step()) == player_row)
	{
		if (!stmt->is_null(0) && !stmt->is_null(1))
			outBlocks.emplace_back(std::string(stmt->column_string(0)), std::string(stmt->column_string(1)));
	}

	stmt.reset();
	return ok && rc == player_done;
}

bool save_block_list(hb::server::db::player_db* db, std::string_view account_name, const std::vector<std::pair<std::string, std::string>>& blocks)
{
	if (db == nullptr)
		return false;
	if (!player_begin(db))
		return false;

	auto stmt = db->prepare("DELETE FROM block_list WHERE account_name = ? COLLATE NOCASE");
	bool ok = stmt != nullptr;
	if (ok)
	{
		ok = bind_text_ok(*stmt, 1, account_name) && stmt->step() == player_done;
		stmt.reset();
	}

	constexpr std::string_view sql = "INSERT INTO block_list (account_name, blocked_account_name, blocked_character_name) VALUES (?, ?, ?)";
	if (ok)
	{
		stmt = db->prepare(sql);
		ok = stmt != nullptr;
	}

	for (const auto& entry : blocks)
	{
		if (!ok)
			break;
		stmt->reset();
		ok = bind_text_ok(*stmt, 1, account_name) && bind_text_ok(*stmt, 2, entry.first) &&
			bind_text_ok(*stmt, 3, entry.second) && stmt->step() == player_done;
	}
	stmt.reset();

	if (!ok)
	{
		hb::logger::error("SQLite: block list save failed: {}", db->last_error());
		player_rollback(db);
		return false;
	}
	// Schemata's commit() rolls a refused COMMIT back before it throws, so a failure leaves no transaction open.
	return player_commit(db);
}

std::optional<std::string> resolve_character_to_account(std::string_view character_name)
{
	return query_one_text("SELECT account_name FROM characters WHERE character_name = ? COLLATE NOCASE LIMIT 1", character_name);
}

bool resolve_character_to_account(std::string_view character_name, char* outAccountName, size_t accountNameSize)
{
	if (outAccountName == nullptr || accountNameSize == 0)
		return false;
	const std::optional<std::string> account = resolve_character_to_account(character_name);
	if (!account)
		return false;
	hb::server::db::copy_text(std::span<char>(outAccountName, accountNameSize), *account);
	return true;
}

account_stats count_account_stats()
{
	account_stats stats{0, 0};
	hb::server::db::player_db* db = open_player_database();
	if (db == nullptr)
		return stats;

	auto stmt = db->prepare("SELECT COUNT(*) FROM accounts");
	if (stmt)
	{
		if (stmt->step() == player_row)
			stats.accounts = stmt->column_int(0);
		stmt.reset();
	}

	// per account, as the old per-file count did; an account with no characters has no row here
	constexpr std::string_view sql = "SELECT account_name, COUNT(*) FROM characters GROUP BY account_name ORDER BY account_name";
	if ((stmt = db->prepare(sql)))
	{
		while (stmt->step() == player_row)
		{
			const int count = stmt->column_int(1);
			stats.characters += count;
			if (count > hb::shared::limits::MaxCharactersPerAccount)
			{
				stats.over_limit.emplace_back(std::string(stmt->column_string(0)), count);
			}
		}
		stmt.reset();
	}

	return stats;
}
