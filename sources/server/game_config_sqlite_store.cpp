#include "game_config_sqlite_store.h"

#include <cstdio>
#include <cstring>
#include <unordered_map>

#include "item.h"
#include "formula_engine.h"
#include "build_item.h"
#include "game.h"
#include "item_manager.h"
#include "crafting_manager.h"
#include "quest_manager.h"
#include "magic.h"
#include "npc.h"
#include "portion.h"
#include "quest.h"
#include "skill.h"
#include "log.h"
#include "string_compat.h"
using namespace hb::server::config;

namespace
{
    // A column's text copied into a fixed buffer (NULL as an empty string, truncated to fit)
    void CopyColumnText(const hb::server::db::content_statement& stmt, int col, char* dest, size_t destSize)
    {
        const unsigned char* text = stmt.column_text(col);
        if (text == nullptr) {
            if (destSize > 0) {
                dest[0] = 0;
            }
            return;
        }
        std::snprintf(dest, destSize, "%s", reinterpret_cast<const char*>(text));
    }
}

bool LoadItemConfigs(hb::server::db::content_source& db, CItem** itemList, int maxItems)
{
    if (!db || itemList == nullptr || maxItems <= 0) {
        return false;
    }

    const char* sql =
        "SELECT item_id, name, item_type, item_sub_type, equip_pos, weapon_class,"
        " item_effect_type, item_effect_value1, item_effect_value2, item_effect_value3,"
        " item_effect_value4, item_effect_value5, item_effect_value6,"
        " durability, special_effect, sell_price, weight, swing_speed,"
        " level_requirement, gender_requirement,"
        " special_effect_value1, special_effect_value2, related_skill,"
        " hide_armor, is_skirt, stackable, is_dyeable, armor_class, set_id,"
        " item_color, display_id"
        " FROM items ORDER BY item_id;";

    auto stmt = db.prepare(sql);
    if (!stmt) {
        return false;
    }

    while (stmt->step()) {
        int col = 0;
        int item_id = stmt->column_int(col++);
        if (item_id < 0 || item_id >= maxItems) {
            continue;
        }

        if (itemList[item_id] != nullptr) {
            delete itemList[item_id];
            itemList[item_id] = nullptr;
        }

        CItem* item = new CItem();
        item->m_id_num = (short)item_id;
        CopyColumnText(*stmt, col++, item->m_name, sizeof(item->m_name));
        item->m_item_type = (char)stmt->column_int(col++);
        item->m_item_sub_type = (char)stmt->column_int(col++);
        item->m_equip_pos = (char)stmt->column_int(col++);
        item->m_weapon_class = (char)stmt->column_int(col++);
        item->m_item_effect_type = (short)stmt->column_int(col++);
        item->m_item_effect_value1 = (short)stmt->column_int(col++);
        item->m_item_effect_value2 = (short)stmt->column_int(col++);
        item->m_item_effect_value3 = (short)stmt->column_int(col++);
        item->m_item_effect_value4 = (short)stmt->column_int(col++);
        item->m_item_effect_value5 = (short)stmt->column_int(col++);
        item->m_item_effect_value6 = (short)stmt->column_int(col++);
        item->m_durability = (uint16_t)stmt->column_int(col++);
        item->m_special_effect = (short)stmt->column_int(col++);
        item->m_sell_price = (uint32_t)stmt->column_int(col++);
        item->m_weight = (uint16_t)stmt->column_int(col++);
        item->m_swing_speed = (char)stmt->column_int(col++);
        item->m_level_requirement = (short)stmt->column_int(col++);
        item->m_gender_requirement = (char)stmt->column_int(col++);
        item->m_special_effect_value1 = (short)stmt->column_int(col++);
        item->m_special_effect_value2 = (short)stmt->column_int(col++);
        item->m_related_skill = (short)stmt->column_int(col++);
        item->m_hide_armor = (char)stmt->column_int(col++);
        item->m_is_skirt = (char)stmt->column_int(col++);
        item->m_stackable = (char)stmt->column_int(col++);
        item->m_is_dyeable = (char)stmt->column_int(col++);
        item->m_armor_class = (char)stmt->column_int(col++);
        item->m_set_id = (int16_t)stmt->column_int(col++);
        item->m_instance.item_color = (char)stmt->column_int(col++);
        item->m_display_id = (short)stmt->column_int(col++);

        itemList[item_id] = item;
    }

    stmt.reset();
    return true;
}

bool LoadActiveMaps(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    auto stmt = db.prepare("SELECT map_name FROM active_maps WHERE active = 1 ORDER BY map_index;");
    if (!stmt) {
        return false;
    }

    // Count total maps in database
    int totalMaps = 0;
    auto countStmt = db.prepare("SELECT COUNT(*) FROM active_maps;");
    if (countStmt) {
        if (countStmt->step())
            totalMaps = countStmt->column_int(0);
        countStmt.reset();
    }

    int mapsLoaded = 0;
    while (stmt->step()) {
        const unsigned char* nameText = stmt->column_text(0);
        if (nameText == nullptr) {
            continue;
        }
        const char* name = reinterpret_cast<const char*>(nameText);
        if (!game->register_map(const_cast<char*>(name))) {
            hb::logger::error("Map load failed: {}", name);
            stmt.reset();
            return false;
        }
        mapsLoaded++;
    }

    stmt.reset();
    hb::logger::log("- {}/{} maps active", mapsLoaded, totalMaps);
    return true;
}

bool LoadNpcConfigs(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    for(int i = 0; i < MaxNpcTypes; i++) {
        delete game->m_npc_config_list[i];
        game->m_npc_config_list[i] = nullptr;
    }

    const char* sql =
        "SELECT npc_id, name, npc_type, hp_min, hp_max, hold_resist, defense_ratio, hit_ratio, min_bravery,"
        " exp_min, exp_max, gold_min, gold_max, min_damage, max_damage,"
        " npc_size, side, action_limit, action_time, resist_magic, magic_level,"
        " day_of_week_limit, chat_msg_presence, target_search_range, regen_time,"
        " attribute, abs_damage, max_mana, magic_hit_ratio, attack_range, drop_table_id"
        " FROM npc_configs ORDER BY npc_id;";

    auto stmt = db.prepare(sql);
    if (!stmt) {
        return false;
    }

    while (stmt->step()) {
        int col = 0;
        int npcId = stmt->column_int(col++);
        if (npcId < 0 || npcId >= MaxNpcTypes) {
            continue;
        }

        CNpc* npc = new CNpc(" ");
        std::memset(npc->m_npc_name, 0, sizeof(npc->m_npc_name));
        CopyColumnText(*stmt, col++, npc->m_npc_name, sizeof(npc->m_npc_name));
        npc->m_type = (short)stmt->column_int(col++);
        npc->m_hp_min = stmt->column_int(col++);
        npc->m_hp_max = stmt->column_int(col++);
        npc->m_hold_resist = stmt->column_int(col++);
        npc->m_defense_ratio = stmt->column_int(col++);
        npc->m_hit_ratio = stmt->column_int(col++);
        npc->m_min_bravery = stmt->column_int(col++);
        npc->m_exp_dice_min = stmt->column_int(col++);
        npc->m_exp_dice_max = stmt->column_int(col++);
        npc->m_gold_dice_min = stmt->column_int(col++);
        npc->m_gold_dice_max = stmt->column_int(col++);
        npc->m_min_damage = stmt->column_int(col++);
        npc->m_max_damage = stmt->column_int(col++);
        npc->m_size = (char)stmt->column_int(col++);
        npc->m_side = (char)stmt->column_int(col++);
        npc->m_action_limit = (char)stmt->column_int(col++);
        npc->m_action_time = (uint32_t)stmt->column_int(col++);
        npc->m_resist_magic = (char)stmt->column_int(col++);
        npc->m_magic_level = (char)stmt->column_int(col++);
        npc->m_day_of_week_limit = (char)stmt->column_int(col++);
        npc->m_chat_msg_presence = (char)stmt->column_int(col++);
        npc->m_target_search_range = (char)stmt->column_int(col++);
        npc->m_regen_time = (uint32_t)stmt->column_int(col++);
        npc->m_attribute = (char)stmt->column_int(col++);
        npc->m_abs_damage = stmt->column_int(col++);
        npc->m_max_mana = stmt->column_int(col++);
        npc->m_magic_hit_ratio = stmt->column_int(col++);
        npc->m_attack_range = stmt->column_int(col++);
        npc->m_drop_table_id = stmt->column_int(col++);

        game->m_npc_config_list[npcId] = npc;
    }

    stmt.reset();
    return true;
}

bool LoadDropTables(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    game->m_drop_tables.clear();

    const char* tableSql = "SELECT drop_table_id, name, description FROM drop_tables ORDER BY drop_table_id;";
    auto stmt = db.prepare(tableSql);
    if (!stmt) {
        return false;
    }

    while (stmt->step()) {
        DropTable table = {};
        table.id = stmt->column_int(0);
        std::memset(table.name, 0, sizeof(table.name));
        std::memset(table.description, 0, sizeof(table.description));
        CopyColumnText(*stmt, 1, table.name, sizeof(table.name));
        CopyColumnText(*stmt, 2, table.description, sizeof(table.description));
        std::memset(table.total_weight, 0, sizeof(table.total_weight));
        game->m_drop_tables[table.id] = table;
    }
    stmt.reset();

    const char* entrySql =
        "SELECT drop_table_id, tier, item_id, weight, min_count, max_count"
        " FROM drop_entries ORDER BY drop_table_id, tier;";
    if (!(stmt = db.prepare(entrySql))) {
        return false;
    }

    while (stmt->step()) {
        int tableId = stmt->column_int(0);
        int tier = stmt->column_int(1);
        int item_id = stmt->column_int(2);
        int weight = stmt->column_int(3);
        int min_count = stmt->column_int(4);
        int max_count = stmt->column_int(5);

        auto it = game->m_drop_tables.find(tableId);
        if (it == game->m_drop_tables.end()) {
            continue;
        }
        if (tier < 1 || tier > 2) {
            continue;
        }
        if (weight <= 0) {
            continue;
        }

        DropEntry entry = {};
        entry.item_id = item_id;
        entry.weight = weight;
        entry.min_count = min_count;
        entry.max_count = max_count;
        it->second.tierEntries[tier].push_back(entry);
        it->second.total_weight[tier] += weight;
    }
    stmt.reset();

    return !game->m_drop_tables.empty();
}

bool LoadShopConfigs(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    game->m_npc_shop_mappings.clear();
    game->m_shop_data.clear();
    game->m_is_shop_data_available = false;

    hb::logger::log("Loading shop configs from world.db:");

    // Load NPC -> shop mappings
    const char* mappingSql = "SELECT npc_config_id, shop_id, description FROM npc_shop_mapping ORDER BY npc_config_id;";
    auto stmt = db.prepare(mappingSql);
    if (!stmt) {
        hb::logger::warn("- Failed to prepare npc_shop_mapping query");
        return false;
    }

    int mappingCount = 0;
    while (stmt->step()) {
        int npc_config_id = stmt->column_int(0);
        int shop_id = stmt->column_int(1);
        game->m_npc_shop_mappings[npc_config_id] = shop_id;
        mappingCount++;
    }
    stmt.reset();

    // Load shop items
    const char* itemsSql = "SELECT shop_id, item_id FROM shop_items ORDER BY shop_id, sort_order, item_id;";
    if (!(stmt = db.prepare(itemsSql))) {
        hb::logger::warn("- Failed to prepare shop_items query");
        return false;
    }

    int itemCount = 0;
    while (stmt->step()) {
        int shop_id = stmt->column_int(0);
        int16_t item_id = static_cast<int16_t>(stmt->column_int(1));

        // Create shop if it doesn't exist
        if (game->m_shop_data.find(shop_id) == game->m_shop_data.end()) {
            ShopData shop = {};
            shop.shop_id = shop_id;
            game->m_shop_data[shop_id] = shop;
        }

        game->m_shop_data[shop_id].item_ids.push_back(item_id);
        itemCount++;
    }
    stmt.reset();

    if (mappingCount > 0 || itemCount > 0) {
        game->m_is_shop_data_available = true;
        for (const auto& [npc_id, shop_id] : game->m_npc_shop_mappings) {
            const char* npc_name = "Unknown";
            if (npc_id >= 0 && npc_id < MaxNpcTypes && game->m_npc_config_list[npc_id] != nullptr)
                npc_name = game->m_npc_config_list[npc_id]->m_npc_name;
            auto sit = game->m_shop_data.find(shop_id);
            int count = (sit != game->m_shop_data.end()) ? static_cast<int>(sit->second.item_ids.size()) : 0;
            hb::logger::log("- {}: {} items", npc_name, count);
        }
        hb::logger::log("- Total shop items loaded: {}", itemCount);
    }

    return true;
}

bool LoadSummonThresholds(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr)
        return false;

    game->m_summon_thresholds.clear();

    const char* sql = "SELECT min_mastery, npc_id, weight FROM summon_thresholds ORDER BY min_mastery, npc_id;";

    auto stmt = db.prepare(sql);
    if (!stmt)
        return false;

    while (stmt->step())
    {
        summon_threshold_entry entry;
        entry.min_mastery = stmt->column_int(0);
        entry.npc_id = stmt->column_int(1);
        entry.weight = stmt->column_int(2);
        game->m_summon_thresholds.push_back(entry);
    }

    stmt.reset();
    return !game->m_summon_thresholds.empty();
}

bool LoadCreationItems(hb::server::db::content_source& db, std::vector<creation_item_entry>& out_items)
{
    if (!db) {
        return false;
    }

    out_items.clear();

    const char* sql =
        "SELECT class_type, item_id, count, item_color, durability,"
        " is_equipped, gender_limit, sort_order"
        " FROM character_creation_items"
        " ORDER BY sort_order, class_type, item_id;";

    auto stmt = db.prepare(sql);
    if (!stmt) {
        hb::logger::warn("Failed to prepare character_creation_items query");
        return false;
    }

    while (stmt->step()) {
        creation_item_entry entry = {};
        int col = 0;
        entry.class_type    = stmt->column_int(col++);
        entry.item_id       = stmt->column_int(col++);
        entry.count         = stmt->column_int(col++);
        entry.item_color    = stmt->column_int(col++);
        entry.durability      = stmt->column_int(col++);
        entry.is_equipped   = stmt->column_int(col++);
        entry.gender_limit  = stmt->column_int(col++);
        entry.sort_order    = stmt->column_int(col++);
        out_items.push_back(entry);
    }

    stmt.reset();
    hb::logger::log("- {} character creation items loaded", (int)out_items.size());
    return true;
}

bool LoadColorPalette(hb::server::db::content_source& db, std::vector<color_palette_entry>& out_entries)
{
    if (!db) return false;

    out_entries.clear();

    const char* sql = "SELECT color_id, r, g, b FROM color_palette ORDER BY color_id;";

    auto stmt = db.prepare(sql);
    if (!stmt) {
        hb::logger::warn("Failed to prepare color_palette query");
        return false;
    }

    while (stmt->step()) {
        color_palette_entry entry = {};
        entry.color_id = static_cast<uint8_t>(stmt->column_int(0));
        entry.r        = static_cast<uint8_t>(stmt->column_int(1));
        entry.g        = static_cast<uint8_t>(stmt->column_int(2));
        entry.b        = static_cast<uint8_t>(stmt->column_int(3));
        out_entries.push_back(entry);
    }

    stmt.reset();
    hb::logger::log("- {} color palette entries loaded", (int)out_entries.size());
    return true;
}

bool LoadAttributePrefixTypes(hb::server::db::content_source& db, std::vector<attribute_prefix_type_entry>& out)
{
    if (!db) return false;

    out.clear();

    const char* sql = "SELECT prefix_id, multiplier, min_value, max_value FROM attribute_prefix_types ORDER BY prefix_id;";

    auto stmt = db.prepare(sql);
    if (!stmt)
    {
        hb::logger::warn("Failed to prepare attribute_prefix_types query");
        return false;
    }

    while (stmt->step())
    {
        attribute_prefix_type_entry entry = {};
        entry.prefix_id  = static_cast<uint8_t>(stmt->column_int(0));
        entry.multiplier = static_cast<uint8_t>(stmt->column_int(1));
        entry.min_value  = static_cast<uint8_t>(stmt->column_int(2));
        entry.max_value  = static_cast<uint8_t>(stmt->column_int(3));
        out.push_back(entry);
    }

    stmt.reset();
    hb::logger::log("- {} attribute prefix types loaded", (int)out.size());
    return true;
}

bool LoadAttributeSecondaryTypes(hb::server::db::content_source& db, std::vector<attribute_secondary_type_entry>& out)
{
    if (!db) return false;

    out.clear();

    const char* sql = "SELECT secondary_id, multiplier, min_value, max_value FROM attribute_secondary_types ORDER BY secondary_id;";

    auto stmt = db.prepare(sql);
    if (!stmt)
    {
        hb::logger::warn("Failed to prepare attribute_secondary_types query");
        return false;
    }

    while (stmt->step())
    {
        attribute_secondary_type_entry entry = {};
        entry.secondary_id = static_cast<uint8_t>(stmt->column_int(0));
        entry.multiplier   = static_cast<uint8_t>(stmt->column_int(1));
        entry.min_value    = static_cast<uint8_t>(stmt->column_int(2));
        entry.max_value    = static_cast<uint8_t>(stmt->column_int(3));
        out.push_back(entry);
    }

    stmt.reset();
    hb::logger::log("- {} attribute secondary types loaded", (int)out.size());
    return true;
}

bool LoadMagicConfigs(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    for(int i = 0; i < hb::shared::limits::MaxMagicType; i++) {
        delete game->m_magic_config_list[i];
        game->m_magic_config_list[i] = nullptr;
    }

    const char* sql =
        "SELECT magic_id, name, magic_type, delay_time, last_time, value1, value2, value3,"
        " value4, value5, value6, value7, value8, value9, value10, value11, value12,"
        " int_limit, gold_cost, category, attribute"
        " FROM magic_configs ORDER BY magic_id;";

    auto stmt = db.prepare(sql);
    if (!stmt) {
        return false;
    }

    while (stmt->step()) {
        int col = 0;
        int magicId = stmt->column_int(col++);
        if (magicId < 0 || magicId >= hb::shared::limits::MaxMagicType) {
            continue;
        }

        CMagic* magic = new CMagic();
        CopyColumnText(*stmt, col++, magic->m_name, sizeof(magic->m_name));
        magic->m_type = (short)stmt->column_int(col++);
        magic->m_delay_time = (uint32_t)stmt->column_int(col++);
        magic->m_last_time = (uint32_t)stmt->column_int(col++);
        magic->m_value_1 = (short)stmt->column_int(col++);
        magic->m_value_2 = (short)stmt->column_int(col++);
        magic->m_value_3 = (short)stmt->column_int(col++);
        magic->m_value_4 = (short)stmt->column_int(col++);
        magic->m_value_5 = (short)stmt->column_int(col++);
        magic->m_value_6 = (short)stmt->column_int(col++);
        magic->m_value_7 = (short)stmt->column_int(col++);
        magic->m_value_8 = (short)stmt->column_int(col++);
        magic->m_value_9 = (short)stmt->column_int(col++);
        magic->m_value_10 = (short)stmt->column_int(col++);
        magic->m_value_11 = (short)stmt->column_int(col++);
        magic->m_value_12 = (short)stmt->column_int(col++);
        magic->m_intelligence_limit = (short)stmt->column_int(col++);
        magic->m_gold_cost = stmt->column_int(col++);
        magic->m_category = (char)stmt->column_int(col++);
        magic->m_attribute = stmt->column_int(col++);

        game->m_magic_config_list[magicId] = magic;
    }

    stmt.reset();
    return true;
}

bool LoadSkillConfigs(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    for(int i = 0; i < hb::shared::limits::MaxSkillType; i++) {
        delete game->m_skill_config_list[i];
        game->m_skill_config_list[i] = nullptr;
    }

    const char* sql =
        "SELECT skill_id, name, skill_type, value1, value2, value3, value4, value5, value6,"
        " is_useable, use_method"
        " FROM skill_configs ORDER BY skill_id;";

    auto stmt = db.prepare(sql);
    if (!stmt) {
        return false;
    }

    while (stmt->step()) {
        int col = 0;
        int skillId = stmt->column_int(col++);
        if (skillId < 0 || skillId >= hb::shared::limits::MaxSkillType) {
            continue;
        }

        CSkill* skill = new CSkill();
        CopyColumnText(*stmt, col++, skill->m_name, sizeof(skill->m_name));
        skill->m_type = (short)stmt->column_int(col++);
        skill->m_value_1 = (short)stmt->column_int(col++);
        skill->m_value_2 = (short)stmt->column_int(col++);
        skill->m_value_3 = (short)stmt->column_int(col++);
        skill->m_value_4 = (short)stmt->column_int(col++);
        skill->m_value_5 = (short)stmt->column_int(col++);
        skill->m_value_6 = (short)stmt->column_int(col++);
        skill->m_is_useable = (stmt->column_int(col++) != 0);
        skill->m_use_method = (char)stmt->column_int(col++);

        game->m_skill_config_list[skillId] = skill;
    }

    stmt.reset();
    return true;
}

bool LoadQuestConfigs(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    for(int i = 0; i < hb::server::config::MaxQuestType; i++) {
        delete game->m_quest_manager->m_quest_config_list[i];
        game->m_quest_manager->m_quest_config_list[i] = nullptr;
    }

    const char* sql =
        "SELECT quest_index, side, quest_type, target_config_id, max_count, quest_from, min_level, max_level,"
        " required_skill_num, required_skill_level, time_limit, assign_type,"
        " reward_type1, reward_amount1, reward_type2, reward_amount2, reward_type3, reward_amount3,"
        " contribution, contribution_limit, response_mode, target_name, target_x, target_y, target_range,"
        " quest_id, req_contribution"
        " FROM quest_configs ORDER BY quest_index;";

    auto stmt = db.prepare(sql);
    if (!stmt) {
        return false;
    }

    while (stmt->step()) {
        int col = 0;
        int questIndex = stmt->column_int(col++);
        if (questIndex < 0 || questIndex >= hb::server::config::MaxQuestType) {
            continue;
        }

        CQuest* quest = new CQuest();
        quest->m_side = (char)stmt->column_int(col++);
        quest->m_type = stmt->column_int(col++);
        quest->m_target_config_id = stmt->column_int(col++);
        quest->m_max_count = stmt->column_int(col++);
        quest->m_from = stmt->column_int(col++);
        quest->m_min_level = stmt->column_int(col++);
        quest->m_max_level = stmt->column_int(col++);
        quest->m_required_skill_num = stmt->column_int(col++);
        quest->m_required_skill_level = stmt->column_int(col++);
        quest->m_time_limit = stmt->column_int(col++);
        quest->m_assign_type = stmt->column_int(col++);
        quest->m_reward_type[1] = stmt->column_int(col++);
        quest->m_reward_amount[1] = stmt->column_int(col++);
        quest->m_reward_type[2] = stmt->column_int(col++);
        quest->m_reward_amount[2] = stmt->column_int(col++);
        quest->m_reward_type[3] = stmt->column_int(col++);
        quest->m_reward_amount[3] = stmt->column_int(col++);
        quest->m_contribution = stmt->column_int(col++);
        quest->m_contribution_limit = stmt->column_int(col++);
        quest->m_response_mode = stmt->column_int(col++);
        CopyColumnText(*stmt, col++, quest->m_target_name, sizeof(quest->m_target_name));
        quest->m_x = stmt->column_int(col++);
        quest->m_y = stmt->column_int(col++);
        quest->m_range = stmt->column_int(col++);
        quest->m_quest_id = stmt->column_int(col++);
        quest->m_req_contribution = stmt->column_int(col++);

        game->m_quest_manager->m_quest_config_list[questIndex] = quest;
    }

    stmt.reset();
    return true;
}

bool LoadPortionConfigs(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    for(int i = 0; i < hb::server::config::MaxPortionTypes; i++) {
        delete game->m_crafting_manager->m_portion_config_list[i];
        game->m_crafting_manager->m_portion_config_list[i] = nullptr;
        delete game->m_crafting_manager->m_crafting_config_list[i];
        game->m_crafting_manager->m_crafting_config_list[i] = nullptr;
    }

    const char* potionSql =
        "SELECT potion_id, name, array0, array1, array2, array3, array4, array5, array6,"
        " array7, array8, array9, array10, array11, skill_limit, difficulty"
        " FROM potion_configs ORDER BY potion_id;";
    const char* craftingSql =
        "SELECT crafting_id, name, array0, array1, array2, array3, array4, array5, array6,"
        " array7, array8, array9, array10, array11, skill_limit, difficulty"
        " FROM crafting_configs ORDER BY crafting_id;";

    auto stmt = db.prepare(potionSql);
    if (!stmt) {
        return false;
    }

    while (stmt->step()) {
        int col = 0;
        int potionId = stmt->column_int(col++);
        if (potionId < 0 || potionId >= hb::server::config::MaxPortionTypes) {
            continue;
        }
        CPortion* potion = new CPortion();
        CopyColumnText(*stmt, col++, potion->m_name, sizeof(potion->m_name));
        for(int a = 0; a < 12; a++) {
            potion->m_array[a] = (short)stmt->column_int(col++);
        }
        potion->m_skill_limit = stmt->column_int(col++);
        potion->m_difficulty = stmt->column_int(col++);
        game->m_crafting_manager->m_portion_config_list[potionId] = potion;
    }

    stmt.reset();
    if (!(stmt = db.prepare(craftingSql))) {
        return false;
    }

    while (stmt->step()) {
        int col = 0;
        int craftingId = stmt->column_int(col++);
        if (craftingId < 0 || craftingId >= hb::server::config::MaxPortionTypes) {
            continue;
        }
        CPortion* crafting = new CPortion();
        CopyColumnText(*stmt, col++, crafting->m_name, sizeof(crafting->m_name));
        for(int a = 0; a < 12; a++) {
            crafting->m_array[a] = (short)stmt->column_int(col++);
        }
        crafting->m_skill_limit = stmt->column_int(col++);
        crafting->m_difficulty = stmt->column_int(col++);
        game->m_crafting_manager->m_crafting_config_list[craftingId] = crafting;
    }

    stmt.reset();
    return true;
}

bool LoadBuildItemConfigs(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    for(int i = 0; i < hb::shared::limits::MaxBuildItems; i++) {
        delete game->m_build_item_list[i];
        game->m_build_item_list[i] = nullptr;
    }

    const char* sql =
        "SELECT build_id, name, skill_limit, material_id1, material_count1, material_value1,"
        " material_id2, material_count2, material_value2, material_id3, material_count3, material_value3,"
        " material_id4, material_count4, material_value4, material_id5, material_count5, material_value5,"
        " material_id6, material_count6, material_value6, average_value, max_skill, attribute, item_id"
        " FROM builditem_configs ORDER BY build_id;";

    auto stmt = db.prepare(sql);
    if (!stmt) {
        return false;
    }

    while (stmt->step()) {
        int col = 0;
        int buildId = stmt->column_int(col++);
        if (buildId < 0 || buildId >= hb::shared::limits::MaxBuildItems) {
            continue;
        }

        CBuildItem* build = new CBuildItem();
        CopyColumnText(*stmt, col++, build->m_name, sizeof(build->m_name));
        build->m_skill_limit = stmt->column_int(col++);
        for(int a = 0; a < 6; a++) {
            build->m_material_item_id[a] = stmt->column_int(col++);
            build->m_material_item_count[a] = stmt->column_int(col++);
            build->m_material_item_value[a] = stmt->column_int(col++);
        }
        build->m_average_value = stmt->column_int(col++);
        build->m_max_skill = stmt->column_int(col++);
        build->m_attribute = (uint16_t)stmt->column_int(col++);
        int storedItemId = stmt->column_int(col++);

        // Use the stored item_id directly instead of looking up by name
        // (names in items table are now display names, not internal names)
        if (storedItemId > 0 && storedItemId < MaxItemTypes && game->m_item_config_list[storedItemId] != nullptr) {
            build->m_item_id = static_cast<short>(storedItemId);
        } else {
            // Fallback to name lookup for backwards compatibility
            CItem tempItem;
            if (game->m_item_manager->init_item_attr(&tempItem, build->m_name)) {
                build->m_item_id = tempItem.m_id_num;
            } else {
                char logMsg[256] = {};
                hb::logger::log("BuildItem '{}' has invalid item_id {}", build->m_name, storedItemId);
                delete build;
                continue; // Skip this build item instead of failing completely
            }
        }

        build->m_max_value = 0;
        for(int a = 0; a < 6; a++) {
            build->m_max_value += (build->m_material_item_value[a] * 100);
        }

        game->m_build_item_list[buildId] = build;
    }

    stmt.reset();
    return true;
}

bool LoadCrusadeConfig(hb::server::db::content_source& db, CGame* game)
{
    if (!db || game == nullptr) {
        return false;
    }

    for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++) {
        std::memset(game->m_crusade_structures[i].map_name, 0, sizeof(game->m_crusade_structures[i].map_name));
        game->m_crusade_structures[i].type = 0;
        game->m_crusade_structures[i].x = 0;
        game->m_crusade_structures[i].y = 0;
    }

    const char* sql =
        "SELECT structure_id, map_name, structure_type, pos_x, pos_y"
        " FROM crusade_structures ORDER BY structure_id;";

    auto stmt = db.prepare(sql);
    if (!stmt) {
        return false;
    }

    while (stmt->step()) {
        int col = 0;
        int structureId = stmt->column_int(col++);
        if (structureId < 0 || structureId >= hb::shared::limits::MaxCrusadeStructures) {
            continue;
        }
        CopyColumnText(*stmt, col++, game->m_crusade_structures[structureId].map_name,
            sizeof(game->m_crusade_structures[structureId].map_name));
        game->m_crusade_structures[structureId].type = (char)stmt->column_int(col++);
        game->m_crusade_structures[structureId].x = stmt->column_int(col++);
        game->m_crusade_structures[structureId].y = stmt->column_int(col++);
    }

    stmt.reset();
    return true;
}

bool HasGameConfigRows(hb::server::db::content_source& db, const char* tableName)
{
    if (!db || tableName == nullptr || tableName[0] == 0) {
        return false;
    }

    char sql[256] = {};
    std::snprintf(sql, sizeof(sql), "SELECT 1 FROM %s LIMIT 1;", tableName);
    auto stmt = db.prepare(sql);
    if (!stmt) {
        return false;
    }

    bool hasRow = (stmt->step());
    stmt.reset();
    return hasRow;
}

bool LoadScalingProfiles(hb::server::db::content_source& db, hb::shared::formula_engine& engine)
{
    if (!db) return false;

    auto stmt = db.prepare("SELECT profile_id, bracket_min, bracket_max, multiplier FROM scaling_profiles ORDER BY profile_id, bracket_min;");
    if (!stmt)
    {
        return false;
    }

    std::unordered_map<std::string, hb::shared::scaling_profile> profile_map;
    while (stmt->step())
    {
        const unsigned char* pid = stmt->column_text(0);
        if (!pid) continue;
        std::string profile_id = reinterpret_cast<const char*>(pid);

        hb::shared::scaling_bracket bracket;
        bracket.bracket_min = stmt->column_int(1);
        bracket.bracket_max = stmt->column_int(2);
        bracket.multiplier = stmt->column_double(3);

        profile_map[profile_id].profile_id = profile_id;
        profile_map[profile_id].brackets.push_back(bracket);
    }
    stmt.reset();

    for (auto& [id, profile] : profile_map)
        engine.add_scaling_profile(profile);

    return true;
}

