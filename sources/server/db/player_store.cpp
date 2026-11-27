#include "account_sqlite_store.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "client.h"
#include "net_constants.h"
#include "log.h"
#include "time_utils.h"

// Every account, character and block list lives in player.db (HH-0146), on database_set's player connection
// (db/player_database.h); names are matched without case, as player_schema.cpp declares them.
using namespace hb::server::db;

namespace
{
    bool PrepareAndBindText(player_stmt& stmt, int idx, const char* value)
    {
        return stmt.bind_text(idx, value) == player_ok;
    }

    // True when the query, given one text parameter, returns a row; the first column copied to out when given.
    bool QueryOneText(const char* sql, const char* value, char* out = nullptr, size_t outSize = 0)
    {
        account_db* db = open_player_database();
        if (db == nullptr || value == nullptr || value[0] == '\0') {
            return false;
        }
        auto stmt = db->prepare(sql);
        if (!stmt) {
            hb::logger::error("SQLite: prepare failed: {}", db->last_error());
            return false;
        }
        bool found = false;
        if (PrepareAndBindText(*stmt, 1, value) && stmt->step() == player_row) {
            found = true;
            if (out != nullptr) {
                player_copy_text(*stmt, 0, out, outSize);
            }
        }
        stmt.reset();
        return found;
    }
} // end anonymous namespace

bool LoadAccountRecord(account_db* db, const char* account_name, AccountDbAccountData& outData)
{
    if (db == nullptr || account_name == nullptr) {
        return false;
    }

    const char* sql =
        "SELECT account_name, password_hash, password_salt, email, created_at, password_changed_at, last_ip "
        "FROM accounts WHERE account_name = ? COLLATE NOCASE;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, account_name);
    bool ok = false;
    if (stmt->step() == player_row) {
        std::memset(&outData, 0, sizeof(outData));
        player_copy_text(*stmt, 0, outData.name, sizeof(outData.name));
        player_copy_text(*stmt, 1, outData.password_hash, sizeof(outData.password_hash));
        player_copy_text(*stmt, 2, outData.password_salt, sizeof(outData.password_salt));
        player_copy_text(*stmt, 3, outData.email, sizeof(outData.email));
        player_copy_text(*stmt, 4, outData.created_at, sizeof(outData.created_at));
        player_copy_text(*stmt, 5, outData.password_changed_at, sizeof(outData.password_changed_at));
        player_copy_text(*stmt, 6, outData.last_ip, sizeof(outData.last_ip));
        ok = true;
    }

    stmt.reset();
    return ok;
}

bool UpdateAccountPassword(account_db* db, const char* account_name, const char* passwordHash, const char* passwordSalt)
{
    if (db == nullptr || account_name == nullptr || passwordHash == nullptr || passwordSalt == nullptr) {
        return false;
    }

    hb::time::local_time sysTime{};
    sysTime = hb::time::local_time::now();
    char timestamp[32] = {};
    hb::time::format_timestamp(sysTime, timestamp, sizeof(timestamp));

    const char* sql =
        "UPDATE accounts SET password_hash = ?, password_salt = ?, password_changed_at = ? WHERE account_name = ? COLLATE NOCASE;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    bool ok = true;
    ok &= PrepareAndBindText(*stmt, 1, passwordHash);
    ok &= PrepareAndBindText(*stmt, 2, passwordSalt);
    ok &= PrepareAndBindText(*stmt, 3, timestamp);
    ok &= PrepareAndBindText(*stmt, 4, account_name);

    if (ok) {
        ok = stmt->step() == player_done;
    }

    stmt.reset();
    return ok;
}

bool ListCharacterSummaries(account_db* db, const char* account_name, std::vector<AccountDbCharacterSummary>& outChars)
{
    if (db == nullptr || account_name == nullptr) {
        return false;
    }

    const char* sql =
        "SELECT character_name, underwear_type, hair_color, hair_style, skin_color, gender, skin, level, exp, map_name "
        "FROM characters WHERE account_name = ? COLLATE NOCASE ORDER BY character_name;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, account_name);
    outChars.clear();
    while (stmt->step() == player_row) {
        AccountDbCharacterSummary row = {};
        player_copy_text(*stmt, 0, row.character_name, sizeof(row.character_name));
        row.appearance.underwear_type = static_cast<uint8_t>(stmt->column_int(1));
        row.appearance.hair_color = static_cast<uint8_t>(stmt->column_int(2));
        row.appearance.hair_style = static_cast<uint8_t>(stmt->column_int(3));
        row.appearance.skin_color = static_cast<uint8_t>(stmt->column_int(4));
        row.sex = static_cast<uint16_t>(stmt->column_int(5));
        row.skin = static_cast<uint16_t>(stmt->column_int(6));
        row.level = static_cast<uint16_t>(stmt->column_int(7));
        row.exp = static_cast<uint32_t>(stmt->column_int(8));
        player_copy_text(*stmt, 9, row.map_name, sizeof(row.map_name));
        outChars.push_back(row);
    }

    stmt.reset();
    return true;
}

bool LoadCharacterState(account_db* db, const char* character_name, AccountDbCharacterState& outState)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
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
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, character_name);
    bool ok = false;
    if (stmt->step() == player_row) {
        std::memset(&outState, 0, sizeof(outState));
        int col = 0;
        player_copy_text(*stmt, col++, outState.account_name, sizeof(outState.account_name));
        player_copy_text(*stmt, col++, outState.character_name, sizeof(outState.character_name));
        player_copy_text(*stmt, col++, outState.profile, sizeof(outState.profile));
        player_copy_text(*stmt, col++, outState.location, sizeof(outState.location));
        player_copy_text(*stmt, col++, outState.map_name, sizeof(outState.map_name));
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
        player_copy_text(*stmt, col++, outState.locked_map_name, sizeof(outState.locked_map_name));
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

bool LoadCharacterItems(account_db* db, const char* character_name, std::vector<AccountDbItemRow>& outItems)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "SELECT slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2, "
        "touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3, "
        "cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value, "
        "enchant_bonus, pos_x, pos_y, is_equipped "
        "FROM character_items WHERE character_name = ? COLLATE NOCASE ORDER BY slot;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, character_name);
    outItems.clear();
    while (stmt->step() == player_row) {
        AccountDbItemRow row = {};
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
    return true;
}

bool LoadCharacterBankItems(account_db* db, const char* character_name, std::vector<AccountDbBankItemRow>& outItems)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "SELECT slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2, "
        "touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3, "
        "cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value, "
        "enchant_bonus "
        "FROM character_bank_items WHERE character_name = ? COLLATE NOCASE ORDER BY slot;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, character_name);
    outItems.clear();
    while (stmt->step() == player_row) {
        AccountDbBankItemRow row = {};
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
    return true;
}

bool LoadCharacterItemPositions(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outPositionsX, std::vector<AccountDbIndexedValue>& outPositionsY)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "SELECT slot, pos_x, pos_y FROM character_item_positions WHERE character_name = ? COLLATE NOCASE ORDER BY slot;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, character_name);
    outPositionsX.clear();
    outPositionsY.clear();
    while (stmt->step() == player_row) {
        AccountDbIndexedValue pos_x = {};
        AccountDbIndexedValue pos_y = {};
        pos_x.index = stmt->column_int(0);
        pos_x.value = stmt->column_int(1);
        pos_y.index = pos_x.index;
        pos_y.value = stmt->column_int(2);
        outPositionsX.push_back(pos_x);
        outPositionsY.push_back(pos_y);
    }

    stmt.reset();
    return true;
}

bool LoadCharacterItemEquips(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outEquips)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "SELECT slot, is_equipped FROM character_item_equips WHERE character_name = ? COLLATE NOCASE ORDER BY slot;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, character_name);
    outEquips.clear();
    while (stmt->step() == player_row) {
        AccountDbIndexedValue equip = {};
        equip.index = stmt->column_int(0);
        equip.value = stmt->column_int(1);
        outEquips.push_back(equip);
    }

    stmt.reset();
    return true;
}

bool LoadCharacterMagicMastery(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outMastery)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "SELECT magic_index, mastery_value FROM character_magic_mastery WHERE character_name = ? COLLATE NOCASE ORDER BY magic_index;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, character_name);
    outMastery.clear();
    while (stmt->step() == player_row) {
        AccountDbIndexedValue row = {};
        row.index = stmt->column_int(0);
        row.value = stmt->column_int(1);
        outMastery.push_back(row);
    }

    stmt.reset();
    return true;
}

bool LoadCharacterSkillMastery(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outMastery)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "SELECT skill_index, mastery_value FROM character_skill_mastery WHERE character_name = ? COLLATE NOCASE ORDER BY skill_index;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, character_name);
    outMastery.clear();
    while (stmt->step() == player_row) {
        AccountDbIndexedValue row = {};
        row.index = stmt->column_int(0);
        row.value = stmt->column_int(1);
        outMastery.push_back(row);
    }

    stmt.reset();
    return true;
}

bool LoadCharacterSkillSSN(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outValues)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "SELECT skill_index, ssn_value FROM character_skill_ssn WHERE character_name = ? COLLATE NOCASE ORDER BY skill_index;";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, character_name);
    outValues.clear();
    while (stmt->step() == player_row) {
        AccountDbIndexedValue row = {};
        row.index = stmt->column_int(0);
        row.value = stmt->column_int(1);
        outValues.push_back(row);
    }

    stmt.reset();
    return true;
}

bool LoadEquippedItemAppearances(account_db* db, const char* character_name, std::vector<AccountDbEquippedItem>& outItems)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql = "SELECT item_id, item_color FROM character_items WHERE character_name = ? COLLATE NOCASE AND is_equipped = 1;";
    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    PrepareAndBindText(*stmt, 1, character_name);
    outItems.clear();
    while (stmt->step() == player_row) {
        AccountDbEquippedItem item = {};
        item.item_id = stmt->column_int(0);
        item.item_color = stmt->column_int(1);
        outItems.push_back(item);
    }

    stmt.reset();
    return true;
}

bool InsertCharacterState(account_db* db, const AccountDbCharacterState& state)
{
    if (db == nullptr) {
        return false;
    }

    hb::time::local_time sysTime{};
    sysTime = hb::time::local_time::now();
    char timestamp[32] = {};
    hb::time::format_timestamp(sysTime, timestamp, sizeof(timestamp));

    const char* sql =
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
    if (!stmt) {
        return false;
    }

    int col = 1;
    bool ok = true;
    ok &= PrepareAndBindText(*stmt, col++, state.account_name);
    ok &= PrepareAndBindText(*stmt, col++, state.character_name);
    ok &= PrepareAndBindText(*stmt, col++, timestamp);
    ok &= PrepareAndBindText(*stmt, col++, state.profile);
    ok &= PrepareAndBindText(*stmt, col++, state.location);
    ok &= PrepareAndBindText(*stmt, col++, state.map_name);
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
    ok &= PrepareAndBindText(*stmt, col++, state.locked_map_name);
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

    if (ok) {
        ok = stmt->step() == player_done;
    }

    stmt.reset();
    return ok;
}

bool InsertCharacterItems(account_db* db, const char* character_name, const std::vector<AccountDbItemRow>& items)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "INSERT INTO character_items("
        " character_name, slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2,"
        " touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3,"
        " cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value,"
        " enchant_bonus, pos_x, pos_y, is_equipped"
        ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    for (const auto& item : items) {
        stmt->reset();
        int col = 1;
        bool ok = true;
        ok &= PrepareAndBindText(*stmt, col++, character_name);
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
        if (!ok || stmt->step() != player_done) {
            stmt.reset();
            return false;
        }
    }

    stmt.reset();
    return true;
}

bool InsertCharacterBankItems(account_db* db, const char* character_name, const std::vector<AccountDbBankItemRow>& items)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "INSERT INTO character_bank_items("
        " character_name, slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2,"
        " touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3,"
        " cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value,"
        " enchant_bonus"
        ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    for (const auto& item : items) {
        stmt->reset();
        int col = 1;
        bool ok = true;
        ok &= PrepareAndBindText(*stmt, col++, character_name);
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
        if (!ok || stmt->step() != player_done) {
            stmt.reset();
            return false;
        }
    }

    stmt.reset();
    return true;
}

bool InsertCharacterItemPositions(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& positionsX, const std::vector<AccountDbIndexedValue>& positionsY)
{
    if (db == nullptr || character_name == nullptr || positionsX.size() != positionsY.size()) {
        return false;
    }

    const char* sql =
        "INSERT INTO character_item_positions(character_name, slot, pos_x, pos_y) VALUES(?,?,?,?);";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    for (size_t i = 0; i < positionsX.size(); i++) {
        stmt->reset();
        bool ok = true;
        ok &= PrepareAndBindText(*stmt, 1, character_name);
        ok &= (stmt->bind_int(2, positionsX[i].index) == player_ok);
        ok &= (stmt->bind_int(3, positionsX[i].value) == player_ok);
        ok &= (stmt->bind_int(4, positionsY[i].value) == player_ok);
        if (!ok || stmt->step() != player_done) {
            stmt.reset();
            return false;
        }
    }

    stmt.reset();
    return true;
}

bool InsertCharacterItemEquips(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& equips)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "INSERT INTO character_item_equips(character_name, slot, is_equipped) VALUES(?,?,?);";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    for (const auto& equip : equips) {
        stmt->reset();
        bool ok = true;
        ok &= PrepareAndBindText(*stmt, 1, character_name);
        ok &= (stmt->bind_int(2, equip.index) == player_ok);
        ok &= (stmt->bind_int(3, equip.value) == player_ok);
        if (!ok || stmt->step() != player_done) {
            stmt.reset();
            return false;
        }
    }

    stmt.reset();
    return true;
}

bool InsertCharacterMagicMastery(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& mastery)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "INSERT INTO character_magic_mastery(character_name, magic_index, mastery_value) VALUES(?,?,?);";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    for (const auto& entry : mastery) {
        stmt->reset();
        bool ok = true;
        ok &= PrepareAndBindText(*stmt, 1, character_name);
        ok &= (stmt->bind_int(2, entry.index) == player_ok);
        ok &= (stmt->bind_int(3, entry.value) == player_ok);
        if (!ok || stmt->step() != player_done) {
            stmt.reset();
            return false;
        }
    }

    stmt.reset();
    return true;
}

bool InsertCharacterSkillMastery(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& mastery)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "INSERT INTO character_skill_mastery(character_name, skill_index, mastery_value) VALUES(?,?,?);";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    for (const auto& entry : mastery) {
        stmt->reset();
        bool ok = true;
        ok &= PrepareAndBindText(*stmt, 1, character_name);
        ok &= (stmt->bind_int(2, entry.index) == player_ok);
        ok &= (stmt->bind_int(3, entry.value) == player_ok);
        if (!ok || stmt->step() != player_done) {
            stmt.reset();
            return false;
        }
    }

    stmt.reset();
    return true;
}

bool InsertCharacterSkillSSN(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& values)
{
    if (db == nullptr || character_name == nullptr) {
        return false;
    }

    const char* sql =
        "INSERT INTO character_skill_ssn(character_name, skill_index, ssn_value) VALUES(?,?,?);";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    for (const auto& entry : values) {
        stmt->reset();
        bool ok = true;
        ok &= PrepareAndBindText(*stmt, 1, character_name);
        ok &= (stmt->bind_int(2, entry.index) == player_ok);
        ok &= (stmt->bind_int(3, entry.value) == player_ok);
        if (!ok || stmt->step() != player_done) {
            stmt.reset();
            return false;
        }
    }

    stmt.reset();
    return true;
}

bool InsertAccountRecord(account_db* db, const AccountDbAccountData& data)
{
    if (db == nullptr) {
        return false;
    }

    const char* sql =
        "INSERT INTO accounts("
        " account_name, password_hash, password_salt, email, created_at, password_changed_at, last_ip"
        ") VALUES(?,?,?,?,?,?,?);";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        char logMsg[512] = {};
        hb::logger::error("SQLite: account insert prepare failed: {}", db->last_error());
        return false;
    }

    bool ok =
        PrepareAndBindText(*stmt, 1, data.name) &&
        PrepareAndBindText(*stmt, 2, data.password_hash) &&
        PrepareAndBindText(*stmt, 3, data.password_salt) &&
        PrepareAndBindText(*stmt, 4, data.email) &&
        PrepareAndBindText(*stmt, 5, data.created_at) &&
        PrepareAndBindText(*stmt, 6, data.password_changed_at) &&
        PrepareAndBindText(*stmt, 7, data.last_ip);

    if (ok) {
        ok = stmt->step() == player_done;
    }

    if (!ok) {
        char logMsg[512] = {};
        hb::logger::error("SQLite: account insert failed: {}", db->last_error());
    }

    stmt.reset();
    return ok;
}

bool InsertCharacterRecord(account_db* db, const AccountDbCharacterData& data)
{
    if (db == nullptr) {
        return false;
    }

    const char* sql =
        "INSERT INTO characters("
        " character_name, account_name, created_at,"
        " underwear_type, hair_color, hair_style, skin_color,"
        " level, exp, map_name, map_x, map_y, hp, mp, sp, str, vit, dex, intl, mag, chr,"
        " gender, skin, hairstyle, haircolor, underwear"
        ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

    auto stmt = db->prepare(sql);
    if (!stmt) {
        char logMsg[512] = {};
        hb::logger::error("SQLite: character insert prepare failed: {}", db->last_error());
        return false;
    }

    int idx = 1;
    bool ok = true;
    ok &= PrepareAndBindText(*stmt, idx++, data.character_name);
    ok &= PrepareAndBindText(*stmt, idx++, data.account_name);
    ok &= PrepareAndBindText(*stmt, idx++, data.created_at);
    ok &= (stmt->bind_int(idx++, data.appearance.underwear_type) == player_ok);
    ok &= (stmt->bind_int(idx++, data.appearance.hair_color) == player_ok);
    ok &= (stmt->bind_int(idx++, data.appearance.hair_style) == player_ok);
    ok &= (stmt->bind_int(idx++, data.appearance.skin_color) == player_ok);
    ok &= (stmt->bind_int(idx++, data.level) == player_ok);
    ok &= (stmt->bind_int(idx++, static_cast<int>(data.exp)) == player_ok);
    ok &= PrepareAndBindText(*stmt, idx++, data.map_name);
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

    if (ok) {
        ok = stmt->step() == player_done;
    }

    if (!ok) {
        char logMsg[512] = {};
        hb::logger::error("SQLite: character insert failed: {}", db->last_error());
    }

    stmt.reset();
    return ok;
}

bool DeleteCharacterData(account_db* db, const char* account_name, const char* character_name)
{
    if (db == nullptr || account_name == nullptr || character_name == nullptr) {
        return false;
    }

    // Scoped to the owning account: player.db holds every account's characters in one table, and the child rows
    // cascade from this delete.
    const char* sql = "DELETE FROM characters WHERE character_name = ? COLLATE NOCASE AND account_name = ? COLLATE NOCASE;";
    auto stmt = db->prepare(sql);
    if (!stmt) {
        return false;
    }

    bool ok = PrepareAndBindText(*stmt, 1, character_name) && PrepareAndBindText(*stmt, 2, account_name) &&
        stmt->step() == player_done && db->changes() == 1;
    stmt.reset();
    return ok;
}

bool SaveCharacterSnapshot(account_db* db, const CClient* client)
{
    if (db == nullptr || client == nullptr) {
        hb::logger::error("SQLite: save snapshot failed, null db or client");
        return false;
    }

    // Helper: capture the real SQLite error before ROLLBACK clears it
    auto FailAndRollback = [&](const char* stage) {
        char logMsg[512] = {};
        hb::logger::error("SQLite: save snapshot failed at [{}]: {}", stage, db->last_error());
        player_rollback(db);
    };

    if (!player_begin(db)) {
        hb::logger::error("SQLite: save snapshot BEGIN failed");
        return false;
    }

    hb::time::local_time sysTime{};
    sysTime = hb::time::local_time::now();
    char timestamp[32] = {};
    hb::time::format_timestamp(sysTime, timestamp, sizeof(timestamp));

    const char* upsertSql =
        "INSERT OR REPLACE INTO characters("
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
        ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

    auto stmt = db->prepare(upsertSql);
    if (!stmt) {
        char logMsg[512] = {};
        hb::logger::error("SQLite: save snapshot upsert prepare failed: {}", db->last_error());
        player_rollback(db);
        return false;
    }

    int idx = 1;
    bool ok = true;
    ok &= PrepareAndBindText(*stmt, idx++, client->m_account_name);
    ok &= PrepareAndBindText(*stmt, idx++, client->m_char_name);
    ok &= PrepareAndBindText(*stmt, idx++, timestamp);
    ok &= PrepareAndBindText(*stmt, idx++, client->m_profile);
    ok &= PrepareAndBindText(*stmt, idx++, client->m_location);
    ok &= PrepareAndBindText(*stmt, idx++, client->m_map_name);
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
    ok &= PrepareAndBindText(*stmt, idx++, client->m_locked_map_name);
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

    if (!ok) {
        char logMsg[512] = {};
        hb::logger::error("SQLite: save snapshot upsert bind failed at idx {}: {}", idx - 1, db->last_error());
        stmt.reset();
        player_rollback(db);
        return false;
    }

    int stepRc = stmt->step();
    if (stepRc != player_done) {
        char logMsg[512] = {};
        hb::logger::error("SQLite: save snapshot upsert step failed (rc={}): {}", stepRc, db->last_error());
        stmt.reset();
        player_rollback(db);
        return false;
    }
    stmt.reset();

    const char* deleteItemsSql = "DELETE FROM character_items WHERE character_name = ? COLLATE NOCASE;";
    const char* deleteBankSql = "DELETE FROM character_bank_items WHERE character_name = ? COLLATE NOCASE;";
    const char* deletePosSql = "DELETE FROM character_item_positions WHERE character_name = ? COLLATE NOCASE;";
    const char* deleteEquipSql = "DELETE FROM character_item_equips WHERE character_name = ? COLLATE NOCASE;";
    const char* deleteMagicSql = "DELETE FROM character_magic_mastery WHERE character_name = ? COLLATE NOCASE;";
    const char* deleteSkillSql = "DELETE FROM character_skill_mastery WHERE character_name = ? COLLATE NOCASE;";
    const char* deleteSsnSql = "DELETE FROM character_skill_ssn WHERE character_name = ? COLLATE NOCASE;";

    const char* deleteStatements[] = {
        deleteItemsSql, deleteBankSql, deletePosSql, deleteEquipSql, deleteMagicSql, deleteSkillSql, deleteSsnSql
    };

    for (const char* deleteSql : deleteStatements) {
        if (!(stmt = db->prepare(deleteSql))) {
            char logMsg[512] = {};
            hb::logger::error("SQLite: save snapshot delete prepare failed: {} | SQL: {}", db->last_error(), deleteSql);
            player_rollback(db);
            return false;
        }
        PrepareAndBindText(*stmt, 1, client->m_char_name);
        int rc = stmt->step();
        stmt.reset();
        if (rc != player_done) {
            char logMsg[512] = {};
            hb::logger::error("SQLite: save snapshot delete step failed (rc={}): {} | SQL: {}", rc, db->last_error(), deleteSql);
            player_rollback(db);
            return false;
        }
    }

    const char* insertItemSql =
        "INSERT INTO character_items("
        " character_name, slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2,"
        " touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3,"
        " cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value,"
        " enchant_bonus, pos_x, pos_y, is_equipped"
        ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

    if (!(stmt = db->prepare(insertItemSql))) {
        char logMsg[512] = {};
        hb::logger::error("SQLite: save snapshot item insert prepare failed: {}", db->last_error());
        player_rollback(db);
        return false;
    }

    for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
        if (client->m_item_list[i] == nullptr) {
            continue;
        }
        stmt->reset();
        int col = 1;
        ok = true;
        ok &= PrepareAndBindText(*stmt, col++, client->m_char_name);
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

        if (ok) {
            int rc = stmt->step();
            ok = rc == player_done;
            if (!ok) {
                char logMsg[512] = {};
                hb::logger::error("SQLite: save snapshot item[{}] step failed (rc={}): {}", i, rc, db->last_error());
            }
        } else {
            char logMsg[256] = {};
            hb::logger::error("SQLite: save snapshot item[{}] bind failed", i);
        }
        if (!ok) {
            stmt.reset();
            player_rollback(db);
            return false;
        }
    }
    stmt.reset();

    const char* insertBankSql =
        "INSERT INTO character_bank_items("
        " character_name, slot, item_id, count, touch_effect_type, touch_effect_value1, touch_effect_value2,"
        " touch_effect_value3, item_color, spec_effect_value1, spec_effect_value2, spec_effect_value3,"
        " cur_durability, custom_made, prefix_type, prefix_value, secondary_type, secondary_value,"
        " enchant_bonus"
        ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";

    if (!(stmt = db->prepare(insertBankSql))) {
        FailAndRollback("bank_items prepare");
        return false;
    }

    for(int i = 0; i < hb::shared::limits::MaxBankItems; i++) {
        if (client->m_item_in_bank_list[i] == nullptr) {
            continue;
        }
        stmt->reset();
        int col = 1;
        ok = true;
        ok &= PrepareAndBindText(*stmt, col++, client->m_char_name);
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

        if (ok) {
            ok = stmt->step() == player_done;
        }
        if (!ok) {
            stmt.reset();
            FailAndRollback("bank_items step/bind");
            return false;
        }
    }
    stmt.reset();

    const char* insertPosSql =
        "INSERT INTO character_item_positions(character_name, slot, pos_x, pos_y)"
        " VALUES(?,?,?,?);";
    if (!(stmt = db->prepare(insertPosSql))) {
        FailAndRollback("item_positions prepare");
        return false;
    }
    for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
        stmt->reset();
        ok = true;
        ok &= PrepareAndBindText(*stmt, 1, client->m_char_name);
        ok &= (stmt->bind_int(2, i) == player_ok);
        ok &= (stmt->bind_int(3, client->m_item_pos_list[i].x) == player_ok);
        ok &= (stmt->bind_int(4, client->m_item_pos_list[i].y) == player_ok);
        if (ok) {
            ok = stmt->step() == player_done;
        }
        if (!ok) {
            stmt.reset();
            FailAndRollback("item_positions step/bind");
            return false;
        }
    }
    stmt.reset();

    const char* insertEquipSql =
        "INSERT INTO character_item_equips(character_name, slot, is_equipped)"
        " VALUES(?,?,?);";
    if (!(stmt = db->prepare(insertEquipSql))) {
        FailAndRollback("item_equips prepare");
        return false;
    }
    for(int i = 0; i < hb::shared::limits::MaxItems; i++) {
        stmt->reset();
        ok = true;
        ok &= PrepareAndBindText(*stmt, 1, client->m_char_name);
        ok &= (stmt->bind_int(2, i) == player_ok);
        ok &= (stmt->bind_int(3, client->m_is_item_equipped[i] ? 1 : 0) == player_ok);
        if (ok) {
            ok = stmt->step() == player_done;
        }
        if (!ok) {
            stmt.reset();
            FailAndRollback("item_equips step/bind");
            return false;
        }
    }
    stmt.reset();

    const char* insertMagicSql =
        "INSERT INTO character_magic_mastery(character_name, magic_index, mastery_value)"
        " VALUES(?,?,?);";
    if (!(stmt = db->prepare(insertMagicSql))) {
        FailAndRollback("magic_mastery prepare");
        return false;
    }
    for(int i = 0; i < hb::shared::limits::MaxMagicType; i++) {
        stmt->reset();
        ok = true;
        ok &= PrepareAndBindText(*stmt, 1, client->m_char_name);
        ok &= (stmt->bind_int(2, i) == player_ok);
        ok &= (stmt->bind_int(3, client->m_magic_mastery[i]) == player_ok);
        if (ok) {
            ok = stmt->step() == player_done;
        }
        if (!ok) {
            stmt.reset();
            FailAndRollback("magic_mastery step/bind");
            return false;
        }
    }
    stmt.reset();

    const char* insertSkillSql =
        "INSERT INTO character_skill_mastery(character_name, skill_index, mastery_value)"
        " VALUES(?,?,?);";
    if (!(stmt = db->prepare(insertSkillSql))) {
        FailAndRollback("skill_mastery prepare");
        return false;
    }
    for(int i = 0; i < hb::shared::limits::MaxSkillType; i++) {
        stmt->reset();
        ok = true;
        ok &= PrepareAndBindText(*stmt, 1, client->m_char_name);
        ok &= (stmt->bind_int(2, i) == player_ok);
        ok &= (stmt->bind_int(3, client->m_skill_mastery[i]) == player_ok);
        if (ok) {
            ok = stmt->step() == player_done;
        }
        if (!ok) {
            stmt.reset();
            FailAndRollback("skill_mastery step/bind");
            return false;
        }
    }
    stmt.reset();

    const char* insertSsnSql =
        "INSERT INTO character_skill_ssn(character_name, skill_index, ssn_value)"
        " VALUES(?,?,?);";
    if (!(stmt = db->prepare(insertSsnSql))) {
        FailAndRollback("skill_ssn prepare");
        return false;
    }
    for(int i = 0; i < hb::shared::limits::MaxSkillType; i++) {
        stmt->reset();
        ok = true;
        ok &= PrepareAndBindText(*stmt, 1, client->m_char_name);
        ok &= (stmt->bind_int(2, i) == player_ok);
        ok &= (stmt->bind_int(3, client->m_skill_progress[i]) == player_ok);
        if (ok) {
            ok = stmt->step() == player_done;
        }
        if (!ok) {
            stmt.reset();
            FailAndRollback("skill_ssn step/bind");
            return false;
        }
    }
    stmt.reset();

    if (!player_commit(db)) {
        FailAndRollback("COMMIT");
        return false;
    }
    return true;
}

bool CharacterNameExistsGlobally(const char* character_name)
{
    return QueryOneText("SELECT 1 FROM characters WHERE character_name = ? COLLATE NOCASE LIMIT 1", character_name);
}

bool AccountNameExists(const char* account_name)
{
    return QueryOneText("SELECT 1 FROM accounts WHERE account_name = ? COLLATE NOCASE LIMIT 1", account_name);
}

bool LoadBlockList(account_db* db, const char* account_name, std::vector<std::pair<std::string, std::string>>& outBlocks)
{
    outBlocks.clear();
    if (db == nullptr || account_name == nullptr)
        return false;

    const char* sql = "SELECT blocked_account_name, blocked_character_name FROM block_list WHERE account_name = ? COLLATE NOCASE";
    auto stmt = db->prepare(sql);
    if (!stmt)
        return false;

    bool ok = PrepareAndBindText(*stmt, 1, account_name);
    int rc = player_done;
    while (ok && (rc = stmt->step()) == player_row)
    {
        const char* blockedAccount = (const char*)stmt->column_text(0);
        const char* charName = (const char*)stmt->column_text(1);
        if (blockedAccount && charName)
            outBlocks.push_back(std::make_pair(std::string(blockedAccount), std::string(charName)));
    }

    stmt.reset();
    return ok && rc == player_done;
}

bool SaveBlockList(account_db* db, const char* account_name, const std::vector<std::pair<std::string, std::string>>& blocks)
{
    if (db == nullptr || account_name == nullptr)
        return false;
    if (!player_begin(db))
        return false;

    auto stmt = db->prepare("DELETE FROM block_list WHERE account_name = ? COLLATE NOCASE");
    bool ok = stmt != nullptr;
    if (ok)
    {
        ok = PrepareAndBindText(*stmt, 1, account_name) && stmt->step() == player_done;
        stmt.reset();
    }

    const char* sql = "INSERT INTO block_list (account_name, blocked_account_name, blocked_character_name) VALUES (?, ?, ?)";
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
        ok = PrepareAndBindText(*stmt, 1, account_name) && PrepareAndBindText(*stmt, 2, entry.first.c_str()) &&
            PrepareAndBindText(*stmt, 3, entry.second.c_str()) && stmt->step() == player_done;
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

bool ResolveCharacterToAccount(const char* character_name, char* outAccountName, size_t accountNameSize)
{
    if (outAccountName == nullptr || accountNameSize == 0)
        return false;
    return QueryOneText("SELECT account_name FROM characters WHERE character_name = ? COLLATE NOCASE LIMIT 1",
        character_name, outAccountName, accountNameSize);
}

account_stats CountAccountStats()
{
    account_stats stats{0, 0};
    account_db* db = open_player_database();
    if (db == nullptr)
        return stats;

    auto stmt = db->prepare("SELECT COUNT(*) FROM accounts");
    if (stmt) {
        if (stmt->step() == player_row)
            stats.accounts = stmt->column_int(0);
        stmt.reset();
    }

    // per account, as the old per-file count did; an account with no characters has no row here
    const char* sql = "SELECT account_name, COUNT(*) FROM characters GROUP BY account_name ORDER BY account_name";
    if ((stmt = db->prepare(sql))) {
        while (stmt->step() == player_row) {
            const int count = stmt->column_int(1);
            stats.characters += count;
            if (count > hb::shared::limits::MaxCharactersPerAccount) {
                const char* name = (const char*)stmt->column_text(0);
                stats.over_limit.emplace_back(name != nullptr ? name : "", count);
            }
        }
        stmt.reset();
    }

    return stats;
}
