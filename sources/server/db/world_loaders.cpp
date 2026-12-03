#include "world_loaders.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "../item.h"
#include "formula_engine.h"
#include "../build_item.h"
#include "../game.h"
#include "../item_manager.h"
#include "../crafting_manager.h"
#include "../quest_manager.h"
#include "../magic.h"
#include "../npc.h"
#include "../portion.h"
#include "../quest.h"
#include "../skill.h"
#include "log.h"
#include "packet/packet_config_cache.h"
#include "packet/packet_notify.h"
#include "text_copy.h"
#include "../string_compat.h"
#include "../map.h"
using namespace hb::server::config;

/// <summary>False, with a warning, for a row that names an item with a +N it cannot be made with; a row without one passes.</summary>
/// <tags>content load, made with</tags>
static bool is_makeable(const CGame& game, std::string_view table, int item_id, int made_plus)
{
	if (made_plus == 0) return true;
	if (item_id >= 0 && item_id < MaxItemTypes && game.m_item_config_list[item_id] != nullptr
		&& game.m_item_config_list[item_id]->can_be_made(made_plus)) return true;
	hb::logger::warn("{}: item {} cannot be made with +{}, row skipped", table, item_id, made_plus);
	return false;
}

/// <summary>Builds a config's catalog key when its stored unique name and English text are valid.</summary>
static std::string localized_config_name_key(std::string_view classification, std::string_view unique_name,
	std::string_view english_name, int id)
{
	constexpr std::string_view suffix = ".name";
	const std::size_t max_size = hb::net::notice_wire::max_key_size - classification.size() - 1 - suffix.size();
	if (unique_name.empty() || unique_name.size() > max_size
		|| unique_name.find_first_not_of(hb::net::notice_wire::identifier_characters) != std::string_view::npos)
	{
		hb::logger::warn("{}: invalid unique_name for config ID {}", classification, id);
		return {};
	}

	std::string key = std::format("{}.{}{}", classification, unique_name, suffix);
	if (english_name.find_first_not_of(" \t\n\r\f\v") == std::string_view::npos
		|| english_name.find('\0') != std::string_view::npos)
	{
		hb::logger::warn("{}: missing or invalid enUS text for config ID {} ({})", classification, id, key);
		return {};
	}
	return key;
}

using item_config_set = std::array<std::unique_ptr<CItem>, MaxItemTypes>;

/// <summary>Reads candidate item configs and their canonical English selector labels.</summary>
static bool read_item_configs(hb::server::db::content_source& db, item_config_set& configs)
{
	constexpr std::string_view sql =
		"SELECT item_id, unique_name, localization.enUS, item_type, item_sub_type, equip_pos, weapon_class,"
		" item_effect_type, item_effect_value1, item_effect_value2, item_effect_value3,"
		" item_effect_value4, item_effect_value5, item_effect_value6,"
		" durability, special_effect, sell_price, weight, swing_speed,"
		" level_requirement, gender_requirement,"
		" special_effect_value1, special_effect_value2, related_skill,"
		" hide_armor, is_skirt, stackable, is_dyeable, armor_class, set_id,"
		" item_color, display_id, plus_max,"
		" plus1_level, plus1_durability, plus1_price, plus1_weight,"
		" plus2_level, plus2_durability, plus2_price, plus2_weight,"
		" plus3_level, plus3_durability, plus3_price, plus3_weight"
		" FROM items LEFT JOIN localization ON"
		" typeof(items.unique_name) = 'text' AND localization.key = 'item.' || items.unique_name || '.name'"
		" ORDER BY item_id;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	while (stmt->step())
	{
		int col = 0;
		int item_id = stmt->column_int(col++);
		if (item_id <= 0 || item_id >= MaxItemTypes)
		{
			continue;
		}

		const auto unique_name = stmt->column_string(col++);
		const auto english_name = stmt->column_string(col++);
		auto name_key = localized_config_name_key("item", unique_name, english_name, item_id);
		if (name_key.empty()) return false;

		auto item = std::make_unique<CItem>();
		item->m_id_num = static_cast<short>(item_id);
		item->m_name_key = std::move(name_key);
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
		item->m_plus_max = static_cast<char>(std::clamp(stmt->column_int(col++), 0, hb::shared::item::max_made_plus));
		for (hb::shared::item::plus_numbers& plus : item->m_plus_numbers)
		{
			plus.level = static_cast<short>(stmt->column_int(col++));
			plus.durability = static_cast<uint16_t>(stmt->column_int(col++));
			plus.price = static_cast<uint32_t>(stmt->column_int(col++));
			plus.weight = static_cast<uint16_t>(stmt->column_int(col++));
		}

		hb::server::db::copy_text(item->m_name, english_name);
		configs[item_id] = std::move(item);
	}
	return !stmt->failed();
}

/// <summary>Publishes a checked item config set while preserving game ownership.</summary>
static void publish_item_configs(CGame& game, item_config_set& configs)
{
	for (std::size_t id = 0; id < configs.size(); ++id)
	{
		delete game.m_item_config_list[id];
		game.m_item_config_list[id] = configs[id].release();
	}
}

bool load_item_configs(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr) return false;
	item_config_set configs;
	if (!read_item_configs(db, configs)) return false;
	publish_item_configs(*game, configs);
	return true;
}

bool load_active_maps(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr)
	{
		return false;
	}

	auto stmt = db.prepare("SELECT map_name FROM active_maps WHERE active = 1 ORDER BY map_index;");
	if (!stmt)
	{
		return false;
	}

	int totalMaps = 0;
	auto countStmt = db.prepare("SELECT COUNT(*) FROM active_maps;");
	if (countStmt)
	{
		if (countStmt->step())
			totalMaps = countStmt->column_int(0);
		countStmt.reset();
	}

	int mapsLoaded = 0;
	while (stmt->step())
	{
		if (stmt->is_null(0))
		{
			continue;
		}
		std::string name(stmt->column_string(0));
		if (!hb::server::map::register_map(*game, name.data()))
		{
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

using npc_config_set = std::array<std::unique_ptr<CNpc>, MaxNpcTypes>;

/// <summary>Reads checked NPC configs without replacing the running config set.</summary>
static bool read_npc_configs(hb::server::db::content_source& db, npc_config_set& configs)
{
	constexpr std::string_view sql =
		"SELECT npc_id, unique_name, localization.enUS, npc_type, hp_min, hp_max, hold_resist, defense_ratio, hit_ratio, min_bravery,"
		" exp_min, exp_max, gold_min, gold_max, min_damage, max_damage,"
		" npc_size, side, action_limit, action_time, resist_magic, magic_level,"
		" day_of_week_limit, chat_msg_presence, target_search_range, regen_time,"
		" attribute, abs_damage, max_mana, magic_hit_ratio, attack_range, drop_table_id"
		" FROM npc_configs LEFT JOIN localization ON"
		" typeof(npc_configs.unique_name) = 'text' AND localization.key = 'npc.' || npc_configs.unique_name || '.name'"
		" ORDER BY npc_id;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	while (stmt->step())
	{
		int col = 0;
		int npc_id = stmt->column_int(col++);
		if (npc_id < 0 || npc_id >= MaxNpcTypes)
		{
			continue;
		}

		const auto unique_name = stmt->column_string(col++);
		const auto english_name = stmt->column_string(col++);
		auto name_key = localized_config_name_key("npc", unique_name, english_name, npc_id);
		if (name_key.empty()) return false;

		auto npc = std::make_unique<CNpc>("     ");
		npc->m_name_key = std::move(name_key);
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

		hb::server::db::copy_text(npc->m_npc_name, english_name);
		configs[npc_id] = std::move(npc);
	}
	return !stmt->failed();
}

/// <summary>Publishes the NPC config set after a successful load.</summary>
static void publish_npc_configs(CGame& game, npc_config_set& configs)
{
	for (std::size_t index = 0; index < configs.size(); ++index)
	{
		delete game.m_npc_config_list[index];
		game.m_npc_config_list[index] = configs[index].release();
	}
}

bool load_npc_configs(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr) return false;
	npc_config_set configs;
	if (!read_npc_configs(db, configs)) return false;
	publish_npc_configs(*game, configs);
	return true;
}

bool load_drop_tables(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr)
	{
		return false;
	}

	game->m_drop_tables.clear();

	constexpr std::string_view tableSql = "SELECT drop_table_id, name, description FROM drop_tables ORDER BY drop_table_id;";
	auto stmt = db.prepare(tableSql);
	if (!stmt)
	{
		return false;
	}

	while (stmt->step())
	{
		DropTable table = {};
		table.id = stmt->column_int(0);
		hb::server::db::copy_text(table.name, stmt->column_string(1));
		hb::server::db::copy_text(table.description, stmt->column_string(2));
		game->m_drop_tables[table.id] = table;
	}
	stmt.reset();

	constexpr std::string_view entrySql =
		"SELECT drop_table_id, tier, item_id, weight, min_count, max_count, made_plus"
		" FROM drop_entries ORDER BY drop_table_id, tier;";
	if (!(stmt = db.prepare(entrySql)))
	{
		return false;
	}

	while (stmt->step())
	{
		int tableId = stmt->column_int(0);
		int tier = stmt->column_int(1);
		int item_id = stmt->column_int(2);
		int weight = stmt->column_int(3);
		int min_count = stmt->column_int(4);
		int max_count = stmt->column_int(5);
		const int made_plus = stmt->column_int(6);

		auto it = game->m_drop_tables.find(tableId);
		if (it == game->m_drop_tables.end())
		{
			continue;
		}
		if (tier < 1 || tier > 2)
		{
			continue;
		}
		if (weight <= 0)
		{
			continue;
		}

		if (!is_makeable(*game, "drop_entries", item_id, made_plus))
		{
			continue;
		}

		DropEntry entry = {};
		entry.item_id = item_id;
		entry.weight = weight;
		entry.min_count = min_count;
		entry.max_count = max_count;
		entry.made_plus = made_plus;
		it->second.tierEntries[tier].push_back(entry);
		it->second.total_weight[tier] += weight;
	}
	stmt.reset();

	return !game->m_drop_tables.empty();
}

bool load_shop_configs(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr)
	{
		return false;
	}

	game->m_npc_shop_mappings.clear();
	game->m_shop_data.clear();
	game->m_is_shop_data_available = false;

	hb::logger::log("Loading shop configs from world.db:");

	constexpr std::string_view mappingSql = "SELECT npc_config_id, shop_id, description FROM npc_shop_mapping ORDER BY npc_config_id;";
	auto stmt = db.prepare(mappingSql);
	if (!stmt)
	{
		hb::logger::warn("- Failed to prepare npc_shop_mapping query");
		return false;
	}

	int mappingCount = 0;
	while (stmt->step())
	{
		int npc_config_id = stmt->column_int(0);
		int shop_id = stmt->column_int(1);
		game->m_npc_shop_mappings[npc_config_id] = shop_id;
		mappingCount++;
	}
	stmt.reset();

	constexpr std::string_view itemsSql = "SELECT shop_id, item_id, made_plus FROM shop_items ORDER BY shop_id, sort_order, item_id, made_plus;";
	if (!(stmt = db.prepare(itemsSql)))
	{
		hb::logger::warn("- Failed to prepare shop_items query");
		return false;
	}

	int itemCount = 0;
	while (stmt->step())
	{
		int shop_id = stmt->column_int(0);
		int16_t item_id = static_cast<int16_t>(stmt->column_int(1));
		const int made_plus = stmt->column_int(2);
		if (!is_makeable(*game, "shop_items", item_id, made_plus))
		{
			continue;
		}

		if (game->m_shop_data.find(shop_id) == game->m_shop_data.end())
		{
			ShopData shop = {};
			shop.shop_id = shop_id;
			game->m_shop_data[shop_id] = shop;
		}

		game->m_shop_data[shop_id].items.push_back({ item_id, static_cast<uint8_t>(made_plus) });
		itemCount++;
	}
	stmt.reset();

	if (mappingCount > 0 || itemCount > 0)
	{
		game->m_is_shop_data_available = true;
		for (const auto& [npc_id, shop_id] : game->m_npc_shop_mappings)
		{
			std::string_view npc_name = "Unknown";
			if (npc_id >= 0 && npc_id < MaxNpcTypes && game->m_npc_config_list[npc_id] != nullptr)
				npc_name = game->m_npc_config_list[npc_id]->m_npc_name;
			auto sit = game->m_shop_data.find(shop_id);
			int count = (sit != game->m_shop_data.end()) ? static_cast<int>(sit->second.items.size()) : 0;
			hb::logger::log("- {}: {} items", npc_name, count);
		}
		hb::logger::log("- Total shop items loaded: {}", itemCount);
	}

	return true;
}

bool load_summon_thresholds(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr)
		return false;

	game->m_summon_thresholds.clear();

	constexpr std::string_view sql = "SELECT min_mastery, npc_id, weight FROM summon_thresholds ORDER BY min_mastery, npc_id;";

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

bool load_creation_items(hb::server::db::content_source& db, std::vector<creation_item_entry>& out_items)
{
	if (!db)
	{
		return false;
	}

	out_items.clear();

	constexpr std::string_view sql =
		"SELECT class_type, item_id, count, item_color, durability,"
		" is_equipped, gender_limit, sort_order"
		" FROM character_creation_items"
		" ORDER BY sort_order, class_type, item_id;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		hb::logger::warn("Failed to prepare character_creation_items query");
		return false;
	}

	while (stmt->step())
	{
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

bool load_color_palette(hb::server::db::content_source& db, std::vector<color_palette_entry>& out_entries)
{
	if (!db) return false;

	out_entries.clear();

	constexpr std::string_view sql = "SELECT color_id, r, g, b FROM color_palette ORDER BY color_id;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		hb::logger::warn("Failed to prepare color_palette query");
		return false;
	}

	while (stmt->step())
	{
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

bool load_localization(hb::server::db::content_source& db, std::vector<localization_entry>& out)
{
	if (!db) return false;

	auto stmt = db.prepare(R"(SELECT "key", "enUS" FROM localization ORDER BY "key";)");
	if (!stmt)
	{
		hb::logger::warn("Failed to prepare localization query");
		return false;
	}

	std::vector<localization_entry> entries;
	while (stmt->step())
	{
		entries.push_back({ std::string(stmt->column_string(0)), std::string(stmt->column_string(1)) });
	}

	if (stmt->failed()) return false;
	out = std::move(entries);
	hb::logger::log("- {} localization entries loaded", out.size());
	return true;
}

bool load_attribute_prefix_types(hb::server::db::content_source& db, std::vector<attribute_prefix_type_entry>& out)
{
	if (!db) return false;

	out.clear();

	constexpr std::string_view sql = "SELECT prefix_id, multiplier, min_value, max_value FROM attribute_prefix_types ORDER BY prefix_id;";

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

bool load_attribute_secondary_types(hb::server::db::content_source& db, std::vector<attribute_secondary_type_entry>& out)
{
	if (!db) return false;

	out.clear();

	constexpr std::string_view sql = "SELECT secondary_id, multiplier, min_value, max_value FROM attribute_secondary_types ORDER BY secondary_id;";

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

using magic_config_set = std::array<std::unique_ptr<CMagic>, hb::shared::limits::MaxMagicType>;

/// <summary>Reads a complete candidate magic config set without changing the active set.</summary>
static bool read_magic_configs(hb::server::db::content_source& db, magic_config_set& configs)
{
	constexpr std::string_view sql =
		"SELECT magic_id, unique_name, localization.enUS, magic_type, delay_time, last_time, value1, value2, value3,"
		" value4, value5, value6, value7, value8, value9, value10, value11, value12,"
		" int_limit, gold_cost, category, attribute"
		" FROM magic_configs LEFT JOIN localization ON"
		" typeof(magic_configs.unique_name) = 'text' AND localization.key = 'magic.' || magic_configs.unique_name || '.name'"
		" ORDER BY magic_id;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	while (stmt->step())
	{
		int col = 0;
		int magic_id = stmt->column_int(col++);
		if (magic_id < 0 || magic_id >= hb::shared::limits::MaxMagicType)
		{
			continue;
		}

		const auto unique_name = stmt->column_string(col++);
		const auto english_name = stmt->column_string(col++);
		auto name_key = localized_config_name_key("magic", unique_name, english_name, magic_id);
		if (name_key.empty()) return false;

		auto magic = std::make_unique<CMagic>();
		magic->m_name_key = std::move(name_key);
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

		configs[magic_id] = std::move(magic);
	}

	return !stmt->failed();
}

/// <summary>Publishes a checked magic config set while keeping the existing game ownership convention.</summary>
static void publish_magic_configs(CGame& game, magic_config_set& configs)
{
	for (std::size_t index = 0; index < configs.size(); ++index)
	{
		delete game.m_magic_config_list[index];
		game.m_magic_config_list[index] = configs[index].release();
	}
}

bool load_magic_configs(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr) return false;
	magic_config_set configs;
	if (!read_magic_configs(db, configs)) return false;
	publish_magic_configs(*game, configs);
	return true;
}

using skill_config_set = std::array<std::unique_ptr<CSkill>, hb::shared::limits::MaxSkillType>;

/// <summary>Reads a complete candidate skill config set without changing the active set.</summary>
static bool read_skill_configs(hb::server::db::content_source& db, skill_config_set& configs)
{
	constexpr std::string_view sql =
		"SELECT skill_id, unique_name, localization.enUS, skill_type, value1, value2, value3, value4, value5, value6,"
		" is_useable, use_method"
		" FROM skill_configs LEFT JOIN localization ON"
		" typeof(skill_configs.unique_name) = 'text' AND localization.key = 'skill.' || skill_configs.unique_name || '.name'"
		" ORDER BY skill_id;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	while (stmt->step())
	{
		int col = 0;
		int skill_id = stmt->column_int(col++);
		if (skill_id < 0 || skill_id >= hb::shared::limits::MaxSkillType)
		{
			continue;
		}

		const auto unique_name = stmt->column_string(col++);
		const auto english_name = stmt->column_string(col++);
		auto name_key = localized_config_name_key("skill", unique_name, english_name, skill_id);
		if (name_key.empty()) return false;

		auto skill = std::make_unique<CSkill>();
		skill->m_name_key = std::move(name_key);
		skill->m_type = (short)stmt->column_int(col++);
		skill->m_value_1 = (short)stmt->column_int(col++);
		skill->m_value_2 = (short)stmt->column_int(col++);
		skill->m_value_3 = (short)stmt->column_int(col++);
		skill->m_value_4 = (short)stmt->column_int(col++);
		skill->m_value_5 = (short)stmt->column_int(col++);
		skill->m_value_6 = (short)stmt->column_int(col++);
		skill->m_is_useable = (stmt->column_int(col++) != 0);
		skill->m_use_method = (char)stmt->column_int(col++);

		configs[skill_id] = std::move(skill);
	}

	return !stmt->failed();
}

/// <summary>Publishes a checked skill config set while keeping the existing game ownership convention.</summary>
static void publish_skill_configs(CGame& game, skill_config_set& configs)
{
	for (std::size_t index = 0; index < configs.size(); ++index)
	{
		delete game.m_skill_config_list[index];
		game.m_skill_config_list[index] = configs[index].release();
	}
}

bool load_skill_configs(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr) return false;
	skill_config_set configs;
	if (!read_skill_configs(db, configs)) return false;
	publish_skill_configs(*game, configs);
	return true;
}

/// <summary>Checks that the full catalog can be represented by the existing wire format.</summary>
static bool valid_reload_catalog(const std::vector<localization_entry>& catalog)
{
	if (catalog.empty() || catalog.size() > std::numeric_limits<std::uint16_t>::max()) return false;

	constexpr std::size_t entry_capacity = hb::shared::limits::ConfigPageSize
		- sizeof(hb::net::PacketLocalizationConfigHeader) - sizeof(hb::net::PacketLocalizationEntryHeader);
	return std::ranges::all_of(catalog, [](const localization_entry& entry)
	{
		return hb::net::notice_wire::valid_key(entry.key) && !entry.text.empty()
			&& entry.text.find('\0') == std::string::npos
			&& entry.text.size() <= entry_capacity - entry.key.size();
	});
}

/// <summary>Reloads the named config sets and their server catalog as one checked world snapshot.</summary>
bool reload_localized_configs(hb::server::db::content_source& db, CGame& game, bool items, bool magic, bool skills, bool npcs)
{
	std::vector<localization_entry> catalog;
	item_config_set item_configs;
	magic_config_set spell_configs;
	skill_config_set skill_configs;
	npc_config_set npc_configs;
	if (!db.read_snapshot([&]
	{
		return load_localization(db, catalog) && valid_reload_catalog(catalog)
			&& (!items || read_item_configs(db, item_configs))
			&& (!magic || read_magic_configs(db, spell_configs)) && (!skills || read_skill_configs(db, skill_configs))
			&& (!npcs || read_npc_configs(db, npc_configs));
	}))
	{
		hb::logger::warn("Localized config reload could not read or validate the world snapshot: {}",
			db.last_error().empty() ? "empty or invalid catalog or config rows" : db.last_error());
		return false;
	}

	std::unordered_set<std::string_view> keys;
	for (const auto& entry : catalog)
	{
		if (!keys.insert(entry.key).second)
		{
			hb::logger::warn("Localized config reload failed: duplicate key {}", entry.key);
			return false;
		}
	}
	const auto has_name = [&](const auto& config)
	{
		return config == nullptr || keys.contains(config->m_name_key);
	};
	if ((items && !std::ranges::all_of(item_configs, has_name))
		|| (magic && !std::ranges::all_of(spell_configs, has_name))
		|| (skills && !std::ranges::all_of(skill_configs, has_name))
		|| (npcs && !std::ranges::all_of(npc_configs, has_name)))
	{
		hb::logger::warn("Localized config reload failed: a candidate name is absent from the catalog");
		return false;
	}

	// Clients still draw their previous config entries while the new pages arrive.
	// Keep only those old names which the incoming catalog omits.
	std::unordered_set<std::string_view> prior_names;
	const auto record_prior_name = [&](const auto* config)
	{
		if (config != nullptr && !config->m_name_key.empty() && !keys.contains(config->m_name_key))
			prior_names.insert(config->m_name_key);
	};
	std::ranges::for_each(game.m_item_config_list, record_prior_name);
	std::ranges::for_each(game.m_magic_config_list, record_prior_name);
	std::ranges::for_each(game.m_skill_config_list, record_prior_name);
	std::ranges::for_each(game.m_npc_config_list, record_prior_name);
	// Death and other instance notices retain the NPC label assigned at spawn.
	if (game.m_npc_list != nullptr)
	{
		for (int i = 0; i < MaxNpcs; ++i) record_prior_name(game.m_npc_list[i]);
	}
	for (const auto& entry : game.m_localization)
	{
		if (prior_names.erase(entry.key) != 0) catalog.push_back(entry);
	}
	if (!prior_names.empty() || !valid_reload_catalog(catalog))
	{
		hb::logger::warn("Localized config reload failed: an active name cannot be retained");
		return false;
	}
	std::ranges::sort(catalog, {}, &localization_entry::key);

	game.m_localization = std::move(catalog);
	if (items) publish_item_configs(game, item_configs);
	if (magic) publish_magic_configs(game, spell_configs);
	if (skills) publish_skill_configs(game, skill_configs);
	if (npcs) publish_npc_configs(game, npc_configs);
	return true;
}

bool load_quest_configs(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr)
	{
		return false;
	}

	for(int i = 0; i < hb::server::config::MaxQuestType; i++)
	{
		delete game->m_quest_manager->m_quest_config_list[i];
		game->m_quest_manager->m_quest_config_list[i] = nullptr;
	}

	constexpr std::string_view sql =
		"SELECT quest_index, side, quest_type, target_config_id, max_count, quest_from, min_level, max_level,"
		" required_skill_num, required_skill_level, time_limit, assign_type,"
		" reward_type1, reward_amount1, reward_type2, reward_amount2, reward_type3, reward_amount3,"
		" contribution, contribution_limit, response_mode, target_name, target_x, target_y, target_range,"
		" quest_id, req_contribution"
		" FROM quest_configs ORDER BY quest_index;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	while (stmt->step())
	{
		int col = 0;
		int questIndex = stmt->column_int(col++);
		if (questIndex < 0 || questIndex >= hb::server::config::MaxQuestType)
		{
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
		hb::server::db::copy_text(quest->m_target_name, stmt->column_string(col++));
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

bool load_portion_configs(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr)
	{
		return false;
	}

	for (int i = 0; i < hb::server::config::MaxPortionTypes; i++)
	{
		delete game->m_crafting_manager->m_portion_config_list[i];
		game->m_crafting_manager->m_portion_config_list[i] = nullptr;
		delete game->m_crafting_manager->m_crafting_config_list[i];
		game->m_crafting_manager->m_crafting_config_list[i] = nullptr;
	}

	constexpr std::string_view potionSql =
		"SELECT potion_id, result_item_id, array0, array1, array2, array3, array4, array5, array6,"
		" array7, array8, array9, array10, array11, skill_limit, difficulty"
		" FROM potion_configs ORDER BY potion_id;";
	constexpr std::string_view craftingSql =
		"SELECT crafting_id, result_item_id, array0, array1, array2, array3, array4, array5, array6,"
		" array7, array8, array9, array10, array11, skill_limit, difficulty"
		" FROM crafting_configs ORDER BY crafting_id;";

	auto stmt = db.prepare(potionSql);
	if (!stmt)
	{
		return false;
	}

	while (stmt->step())
	{
		int col = 0;
		int potionId = stmt->column_int(col++);
		if (potionId < 0 || potionId >= hb::server::config::MaxPortionTypes)
		{
			continue;
		}
		CPortion* potion = new CPortion();
		potion->m_result_item_id = stmt->column_int(col++);
		for(int a = 0; a < 12; a++)
		{
			potion->m_array[a] = (short)stmt->column_int(col++);
		}
		potion->m_skill_limit = stmt->column_int(col++);
		potion->m_difficulty = stmt->column_int(col++);
		game->m_crafting_manager->m_portion_config_list[potionId] = potion;
	}

	stmt.reset();
	if (!(stmt = db.prepare(craftingSql)))
	{
		return false;
	}

	while (stmt->step())
	{
		int col = 0;
		int craftingId = stmt->column_int(col++);
		if (craftingId < 0 || craftingId >= hb::server::config::MaxPortionTypes)
		{
			continue;
		}
		CPortion* crafting = new CPortion();
		crafting->m_result_item_id = stmt->column_int(col++);
		for(int a = 0; a < 12; a++)
		{
			crafting->m_array[a] = (short)stmt->column_int(col++);
		}
		crafting->m_skill_limit = stmt->column_int(col++);
		crafting->m_difficulty = stmt->column_int(col++);
		game->m_crafting_manager->m_crafting_config_list[craftingId] = crafting;
	}

	stmt.reset();

	for (int i = 0; i < hb::server::config::MaxPortionTypes; i++)
	{
		const CPortion* potion = game->m_crafting_manager->m_portion_config_list[i];
		if (potion != nullptr && !game->m_item_manager->item_config_exists(potion->m_result_item_id))
		{
			hb::logger::error("Potion recipe {} result item ID {} is invalid", i, potion->m_result_item_id);
		}
		const CPortion* crafting = game->m_crafting_manager->m_crafting_config_list[i];
		if (crafting != nullptr && !game->m_item_manager->item_config_exists(crafting->m_result_item_id))
		{
			hb::logger::error("Crafting recipe {} result item ID {} is invalid", i, crafting->m_result_item_id);
		}
	}
	return true;
}

bool load_build_item_configs(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr)
	{
		return false;
	}

	for(int i = 0; i < hb::shared::limits::MaxBuildItems; i++)
	{
		delete game->m_build_item_list[i];
		game->m_build_item_list[i] = nullptr;
	}

	constexpr std::string_view sql =
		"SELECT build_id, name, skill_limit, material_id1, material_count1, material_value1,"
		" material_id2, material_count2, material_value2, material_id3, material_count3, material_value3,"
		" material_id4, material_count4, material_value4, material_id5, material_count5, material_value5,"
		" material_id6, material_count6, material_value6, average_value, max_skill, attribute, item_id"
		" FROM builditem_configs ORDER BY build_id;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	while (stmt->step())
	{
		int col = 0;
		int buildId = stmt->column_int(col++);
		if (buildId < 0 || buildId >= hb::shared::limits::MaxBuildItems)
		{
			continue;
		}

		CBuildItem* build = new CBuildItem();
		hb::server::db::copy_text(build->m_name, stmt->column_string(col++));
		build->m_skill_limit = stmt->column_int(col++);
		for(int a = 0; a < 6; a++)
		{
			build->m_material_item_id[a] = stmt->column_int(col++);
			build->m_material_item_count[a] = stmt->column_int(col++);
			build->m_material_item_value[a] = stmt->column_int(col++);
		}
		build->m_average_value = stmt->column_int(col++);
		build->m_max_skill = stmt->column_int(col++);
		build->m_attribute = (uint16_t)stmt->column_int(col++);
		int storedItemId = stmt->column_int(col++);

		// The recipe result ID is authoritative. Older rows can still resolve their canonical English selector.
		if (storedItemId > 0 && storedItemId < MaxItemTypes && game->m_item_config_list[storedItemId] != nullptr)
		{
			build->m_item_id = static_cast<short>(storedItemId);
		}
		else
		{
			CItem tempItem;
			if (game->m_item_manager->init_item_attr(&tempItem, build->m_name))
			{
				build->m_item_id = tempItem.m_id_num;
			}
			else
			{
				hb::logger::log("BuildItem '{}' has invalid item_id {}", build->m_name, storedItemId);
				delete build;
				continue; // Skip this build item instead of failing completely
			}
		}

		if (!is_makeable(*game, "builditem_configs", build->m_item_id, build->made_plus()))
		{
			delete build;
			continue;
		}

		build->m_max_value = 0;
		for(int a = 0; a < 6; a++)
		{
			build->m_max_value += (build->m_material_item_value[a] * 100);
		}

		game->m_build_item_list[buildId] = build;
	}

	stmt.reset();
	return true;
}

bool load_crusade_config(hb::server::db::content_source& db, CGame* game)
{
	if (!db || game == nullptr)
	{
		return false;
	}

	for(int i = 0; i < hb::shared::limits::MaxCrusadeStructures; i++)
	{
		std::fill(std::begin(game->m_crusade_structures[i].map_name), std::end(game->m_crusade_structures[i].map_name), '\0');
		game->m_crusade_structures[i].type = 0;
		game->m_crusade_structures[i].x = 0;
		game->m_crusade_structures[i].y = 0;
	}

	constexpr std::string_view sql =
		"SELECT structure_id, map_name, structure_type, pos_x, pos_y"
		" FROM crusade_structures ORDER BY structure_id;";

	auto stmt = db.prepare(sql);
	if (!stmt)
	{
		return false;
	}

	while (stmt->step())
	{
		int col = 0;
		int structureId = stmt->column_int(col++);
		if (structureId < 0 || structureId >= hb::shared::limits::MaxCrusadeStructures)
		{
			continue;
		}
		hb::server::db::copy_text(game->m_crusade_structures[structureId].map_name, stmt->column_string(col++));
		game->m_crusade_structures[structureId].type = (char)stmt->column_int(col++);
		game->m_crusade_structures[structureId].x = stmt->column_int(col++);
		game->m_crusade_structures[structureId].y = stmt->column_int(col++);
	}

	stmt.reset();
	return true;
}

bool has_game_config_rows(hb::server::db::content_source& db, std::string_view tableName)
{
	if (!db || tableName.empty())
	{
		return false;
	}

	auto stmt = db.prepare(std::format("SELECT 1 FROM {} LIMIT 1;", tableName));
	if (!stmt)
	{
		return false;
	}

	bool hasRow = (stmt->step());
	stmt.reset();
	return hasRow;
}

bool load_scaling_profiles(hb::server::db::content_source& db, hb::shared::formula_engine& engine)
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
		if (stmt->is_null(0)) continue;
		const std::string profile_id(stmt->column_string(0));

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

