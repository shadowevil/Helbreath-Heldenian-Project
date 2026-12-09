// bot_game_data.cpp: reads world.db's content tables and the formulas folder, read-only. Notes: bot_game_data.h.

#include "bot_game_data.h"
#include "bot_sqlite.h"
#include "json.hpp"
#include "net_constants.h"
#include "shared_calculations.h"
#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <system_error>

namespace hb::bot_host
{

namespace calc = hb::shared::calc;

/// <summary>The formulas the brain evaluates; the load fails when one is missing.</summary>
constexpr const char* required_formulas[] = {"level_exp", "max_hp", "max_mp", "max_sp", "max_load"};

/// <summary>Columns first..first+count-1 of the row as whole numbers.</summary>
static std::vector<int> int_columns(sqlite3_stmt* row, int first, int count)
{
	std::vector<int> values;
	values.reserve(static_cast<std::size_t>(count));
	for (int column = first; column < first + count; ++column) values.push_back(sqlite3_column_int(row, column));
	return values;
}

/// <summary>The server's random mixes in npc config ids, by generator level (random_mix).</summary>
static const std::map<int, std::vector<mix_entry>>& random_mixes()
{
	static const std::map<int, std::vector<mix_entry>> mixes{
		{1, {{0, 19}, {3, 20}, {1, 45}, {2, 10}, {5, 6}}},
		{2, {{0, 39}, {3, 40}, {4, 21}}},
		{3, {{5, 9.5}, {8, 9.5}, {16, 5}, {10, 8.333}, {11, 8.333}, {9, 8.333}, {13, 7.143}, {12, 3.571}, {17, 3.571}, {30, 3.571},
			{15, 3.571}, {35, 3.571}, {18, 10.4}, {22, 5.2}, {14, 5.2}, {23, 5.2}}},
		{4, {{3, 24.5}, {4, 24.5}, {13, 15}, {12, 15}, {14, 10.5}, {18, 10.5}}},
		{5, {{3, 29}, {5, 15}, {8, 15}, {10, 10}, {9, 10}, {13, 10}, {12, 7}, {14, 2}, {18, 2}}},
		{6, {{10, 14.75}, {11, 14.75}, {17, 20.75}, {12, 20.75}, {13, 12}, {25, 6}, {15, 1.222}, {18, 1.222}, {22, 1.222}, {14, 1.222},
			{30, 1.222}, {35, 1.222}, {23, 1.222}, {21, 1.222}, {5, 1.222}}},
		{7, {{5, 19.6}, {11, 27.3}, {4, 9.8}, {17, 20.59}, {37, 0.16}, {21, 4}}},
		{8, {{8, 34.5}, {10, 34.5}, {13, 12.5}, {12, 12.5}, {14, 6}}},
		{9, {{8, 34.5}, {10, 34.5}, {13, 8.33}, {18, 11.33}, {22, 8.33}, {14, 2}, {28, 1}}},
		{10, {{18, 23}, {10, 23}, {13, 23}, {22, 16.67}, {14, 12.33}, {28, 2}}},
		{11, {{3, 29}, {5, 15}, {8, 15}, {10, 10}, {9, 12}, {4, 10}, {12, 7}, {13, 2}}},
		{12, {{0, 16.33}, {3, 16.33}, {4, 16.33}, {10, 17.5}, {8, 17.5}, {13, 5.33}, {12, 5.33}, {15, 5.33}}},
		{13, {{8, 14}, {14, 25}, {18, 20}, {22, 15}, {31, 20}, {20, 6}}},
		{14, {{31, 29}, {19, 20}, {20, 20}, {24, 20}, {32, 11}}},
		{15, {{31, 34}, {20, 15}, {28, 30}, {38, 21}}},
		{16, {{9, 18.33}, {3, 13}, {4, 13}, {16, 10}, {10, 17.5}, {8, 17.5}, {13, 5.33}, {12, 5.33}}},
		{17, {{20, 7.25}, {13, 7.25}, {1, 7.25}, {10, 7.25}, {16, 10}, {24, 30}, {19, 20}, {32, 11}}},
		{18, {{25, 1}, {33, 10}, {43, 38}, {26, 30}, {29, 10}, {15, 11}}},
		{19, {{33, 10}, {38, 10}, {25, 25}, {31, 25}, {20, 16}}},
		{20, {{40, 1}, {39, 1}, {94, 5}, {38, 11}, {36, 15}, {33, 10}, {26, 10}, {35, 20}, {25, 21}, {20, 5}}},
		{21, {{37, 93}, {46, 1}, {47, 1}, {41, 1}, {44, 1}, {45, 1}, {48, 2}}},
	};
	return mixes;
}

const std::vector<mix_entry>& random_mix(int generator_level)
{
	static const std::vector<mix_entry> none;
	const auto& mixes = random_mixes();
	const auto found = mixes.find(generator_level);
	return found != mixes.end() ? found->second : none;
}

void game_data::build_map_populations()
{
	const auto add = [](std::vector<mix_entry>& population, int npc_config_id, double weight)
	{
		if (weight <= 0.0) return;
		const auto known = std::find_if(population.begin(), population.end(), [npc_config_id](const mix_entry& entry) { return entry.npc_config_id == npc_config_id; });
		if (known != population.end()) known->weight += weight;
		else population.push_back({npc_config_id, weight});
	};
	std::map<std::string, int, std::less<>> generated;
	for (const spot_generator& generator : m_spot_generators)
	{
		generated[generator.map] += std::max(generator.max_mobs, 0);
		add(m_map_populations[generator.map], generator.npc_config_id, generator.max_mobs);
	}
	for (const auto& [name, info] : m_world.maps())
	{
		const std::vector<mix_entry>& mix = random_mix(info.random_level);
		if (!info.random_mobs || mix.empty()) continue;
		double total = 0.0;
		for (const mix_entry& entry : mix) total += entry.weight;
		const auto areas = generated.find(name);
		const double alive = std::max(info.maximum_object - 30 - (areas != generated.end() ? areas->second : 0), 0);
		for (const mix_entry& entry : mix) add(m_map_populations[name], entry.npc_config_id, alive * entry.weight / total);
	}
}

const std::vector<mix_entry>& game_data::map_population(std::string_view map) const
{
	static const std::vector<mix_entry> none;
	const auto found = m_map_populations.find(map);
	return found != m_map_populations.end() ? found->second : none;
}

std::optional<game_data> game_data::load(const std::filesystem::path& world_db, const std::filesystem::path& formulas_dir)
{
	const sqlite_handle db = open_read_only(world_db);
	if (!db) return std::nullopt;

	auto world = world_data::read(db.get());
	if (!world) return std::nullopt;
	game_data data;
	data.m_world = std::move(*world);
	if (!data.read_tables(db.get()) || !data.read_formulas(formulas_dir)) return std::nullopt;
	data.build_map_populations();

	hb::logger::log("Read {}: {} maps, {} teleport rows, {} items, {} npc configs, {} spells, {} skills, {} potions, {} shops, {} paid teleports, "
		"{} spawn spots, {} map npcs; formulas from {} (level table to {})", world_db.string(), data.m_world.map_count(),
		data.m_world.teleport_count(), data.m_items.size(), data.m_npcs.size(), data.m_magics.size(), data.m_skills.size(),
		data.m_potions.size(), data.m_shops.size(), data.m_paid_teleports.size(), data.m_spot_generators.size(), data.m_map_npcs.size(),
		formulas_dir.string(), data.max_level());
	return data;
}

bool game_data::read_tables(sqlite3* db)
{
	return for_each_row(db, "items",
			"SELECT item_id, unique_name, item_type, item_sub_type, equip_pos, weapon_class, item_effect_type, item_effect_value1, "
			"item_effect_value2, item_effect_value3, item_effect_value4, item_effect_value5, item_effect_value6, durability, sell_price, "
			"weight, swing_speed, level_requirement, gender_requirement, related_skill, stackable FROM items",
			[this](sqlite3_stmt* row)
			{
				item_info item;
				item.id = sqlite3_column_int(row, 0);
				item.name = column_text(row, 1);
				item.type = sqlite3_column_int(row, 2);
				item.sub_type = sqlite3_column_int(row, 3);
				item.equip_pos = sqlite3_column_int(row, 4);
				item.weapon_class = sqlite3_column_int(row, 5);
				item.effect_type = sqlite3_column_int(row, 6);
				item.effect_values = int_columns(row, 7, 6);
				item.durability = sqlite3_column_int(row, 13);
				item.sell_price = sqlite3_column_int(row, 14);
				item.weight = sqlite3_column_int(row, 15);
				item.swing_speed = sqlite3_column_int(row, 16);
				item.level_requirement = sqlite3_column_int(row, 17);
				item.gender_requirement = sqlite3_column_int(row, 18);
				item.related_skill = sqlite3_column_int(row, 19);
				item.stackable = sqlite3_column_int(row, 20) != 0;
				m_items[item.id] = std::move(item);
			})
		&& for_each_row(db, "npc_configs",
			"SELECT npc_id, unique_name, npc_type, hp_min, hp_max, exp_min, exp_max, gold_min, gold_max, min_damage, max_damage, side, "
			"attack_range, magic_level, resist_magic, target_search_range, action_time, hit_ratio FROM npc_configs",
			[this](sqlite3_stmt* row)
			{
				npc_info npc;
				npc.id = sqlite3_column_int(row, 0);
				npc.name = column_text(row, 1);
				npc.type = sqlite3_column_int(row, 2);
				npc.hp_min = sqlite3_column_int(row, 3);
				npc.hp_max = sqlite3_column_int(row, 4);
				npc.exp_min = sqlite3_column_int(row, 5);
				npc.exp_max = sqlite3_column_int(row, 6);
				npc.gold_min = sqlite3_column_int(row, 7);
				npc.gold_max = sqlite3_column_int(row, 8);
				npc.min_damage = sqlite3_column_int(row, 9);
				npc.max_damage = sqlite3_column_int(row, 10);
				npc.side = sqlite3_column_int(row, 11);
				npc.attack_range = sqlite3_column_int(row, 12);
				npc.magic_level = sqlite3_column_int(row, 13);
				npc.resist_magic = sqlite3_column_int(row, 14);
				npc.target_search_range = sqlite3_column_int(row, 15);
				npc.action_time = sqlite3_column_int(row, 16);
				npc.hit_ratio = sqlite3_column_int(row, 17);
				m_npcs[npc.id] = std::move(npc);
			})
		&& for_each_row(db, "shop_items", "SELECT shop_id, item_id, made_plus FROM shop_items ORDER BY shop_id, sort_order",
			[this](sqlite3_stmt* row)
			{
				m_shops[sqlite3_column_int(row, 0)].push_back({sqlite3_column_int(row, 1), sqlite3_column_int(row, 2)});
			})
		&& for_each_row(db, "npc_shop_mapping", "SELECT npc_config_id, shop_id FROM npc_shop_mapping",
			[this](sqlite3_stmt* row) { m_npc_shops[sqlite3_column_int(row, 0)] = sqlite3_column_int(row, 1); })
		&& for_each_row(db, "magic_configs",
			"SELECT magic_id, unique_name, magic_type, delay_time, value1, int_limit, gold_cost, category, last_time, value1, value2, value3, "
			"value4, value5, value6, value7, value8, value9, value10, value11, value12 FROM magic_configs",
			[this](sqlite3_stmt* row)
			{
				magic_info magic;
				magic.id = sqlite3_column_int(row, 0);
				magic.name = column_text(row, 1);
				magic.type = sqlite3_column_int(row, 2);
				magic.delay_time = sqlite3_column_int(row, 3);
				magic.mana_cost = sqlite3_column_int(row, 4);
				magic.int_limit = sqlite3_column_int(row, 5);
				magic.gold_cost = sqlite3_column_int(row, 6);
				magic.category = sqlite3_column_int(row, 7);
				magic.last_time = sqlite3_column_int(row, 8);
				magic.values = int_columns(row, 9, 12);
				m_magics[magic.id] = std::move(magic);
			})
		&& for_each_row(db, "skill_configs", "SELECT skill_id, unique_name, skill_type, is_useable, use_method FROM skill_configs",
			[this](sqlite3_stmt* row)
			{
				skill_info skill;
				skill.id = sqlite3_column_int(row, 0);
				skill.name = column_text(row, 1);
				skill.type = sqlite3_column_int(row, 2);
				skill.useable = sqlite3_column_int(row, 3) != 0;
				skill.use_method = sqlite3_column_int(row, 4);
				m_skills[skill.id] = std::move(skill);
			})
		&& for_each_row(db, "potion_configs",
			"SELECT potion_id, result_item_id, array0, array1, array2, array3, array4, array5, array6, array7, array8, array9, array10, "
			"array11, skill_limit, difficulty FROM potion_configs",
			[this](sqlite3_stmt* row)
			{
				potion_info potion;
				potion.id = sqlite3_column_int(row, 0);
				potion.result_item_id = sqlite3_column_int(row, 1);
				potion.ingredients = int_columns(row, 2, 12);
				potion.skill_limit = sqlite3_column_int(row, 14);
				potion.difficulty = sqlite3_column_int(row, 15);
				m_potions.push_back(std::move(potion));
			})
		&& for_each_row(db, "teleport_destinations",
			"SELECT teleport_id, npc_name, source_location, dest_map, dest_x, dest_y, cost, min_level, max_level, side, hunter_allowed, "
			"neutral_allowed, criminal_allowed FROM teleport_destinations",
			[this](sqlite3_stmt* row)
			{
				paid_teleport teleport;
				teleport.id = sqlite3_column_int(row, 0);
				teleport.npc_name = column_text(row, 1);
				teleport.source_location = lowercase_map_name(column_text(row, 2));
				teleport.dest_map = lowercase_map_name(column_text(row, 3));
				teleport.dest_x = sqlite3_column_int(row, 4);
				teleport.dest_y = sqlite3_column_int(row, 5);
				teleport.cost = sqlite3_column_int(row, 6);
				teleport.min_level = sqlite3_column_int(row, 7);
				teleport.max_level = sqlite3_column_int(row, 8);
				teleport.side = lowercase_map_name(column_text(row, 9));
				teleport.hunter_allowed = sqlite3_column_int(row, 10) != 0;
				teleport.neutral_allowed = sqlite3_column_int(row, 11) != 0;
				teleport.criminal_allowed = sqlite3_column_int(row, 12) != 0;
				m_paid_teleports.push_back(std::move(teleport));
			})
		&& for_each_row(db, "map_spot_mob_generators",
			"SELECT map_name, generator_index, generator_type, tile_x, tile_y, tile_w, tile_h, npc_config_id, max_mobs FROM map_spot_mob_generators",
			[this](sqlite3_stmt* row)
			{
				spot_generator spot;
				spot.map = lowercase_map_name(column_text(row, 0));
				spot.index = sqlite3_column_int(row, 1);
				spot.type = sqlite3_column_int(row, 2);
				spot.x = sqlite3_column_int(row, 3);
				spot.y = sqlite3_column_int(row, 4);
				spot.width = sqlite3_column_int(row, 5);
				spot.height = sqlite3_column_int(row, 6);
				spot.npc_config_id = sqlite3_column_int(row, 7);
				spot.max_mobs = sqlite3_column_int(row, 8);
				m_spot_generators.push_back(std::move(spot));
			})
		&& for_each_row(db, "map_npcs", "SELECT map_name, npc_config_id, move_type, name_prefix FROM map_npcs",
			[this](sqlite3_stmt* row)
			{
				map_npc npc;
				npc.map = lowercase_map_name(column_text(row, 0));
				npc.npc_config_id = sqlite3_column_int(row, 1);
				npc.move_type = sqlite3_column_int(row, 2);
				npc.name_prefix = column_text(row, 3);
				m_map_npcs.push_back(std::move(npc));
			})
		&& read_item_names(db)
		&& read_drop_chances(db);
}

bool game_data::read_item_names(sqlite3* db)
{
	constexpr std::string_view prefix = "item.";
	constexpr std::string_view suffix = ".name";
	std::map<std::string, std::string, std::less<>> names;   // unique name -> display name
	const bool read = for_each_row(db, "localization", "SELECT key, enUS FROM localization WHERE key LIKE 'item.%.name'",
		[&names, prefix, suffix](sqlite3_stmt* row)
		{
			const std::string key = column_text(row, 0);
			if (key.size() <= prefix.size() + suffix.size()) return;
			names[key.substr(prefix.size(), key.size() - prefix.size() - suffix.size())] = column_text(row, 1);
		});
	if (!read) return false;
	for (auto& [id, item] : m_items)
	{
		const auto found = names.find(item.name);
		item.display_name = found != names.end() && !found->second.empty() ? found->second : item.name;
	}
	return true;
}

bool game_data::read_drop_chances(sqlite3* db)
{
	// The server's base chances a kill rolls each tier (entity_manager.cpp BASE_PRIMARY_DROP_CHANCE, BASE_SECONDARY_DROP_CHANCE, of 10000)
	constexpr double primary_chance = 0.10;
	constexpr double secondary_chance = 0.05;
	struct drop_row
	{
		int table = 0;
		int tier = 0;
		int item_id = 0;
		int weight = 0;
	};
	std::vector<drop_row> rows;
	const bool read = for_each_row(db, "drop_entries", "SELECT drop_table_id, tier, item_id, weight FROM drop_entries",
		[&rows](sqlite3_stmt* row)
		{
			rows.push_back({sqlite3_column_int(row, 0), sqlite3_column_int(row, 1), sqlite3_column_int(row, 2), sqlite3_column_int(row, 3)});
		});
	if (!read) return false;
	std::map<std::pair<int, int>, long long> totals;   // (table, tier) -> summed weight
	for (const drop_row& row : rows) totals[{row.table, row.tier}] += std::max(row.weight, 0);
	for (const drop_row& row : rows)
	{
		const long long total = totals[{row.table, row.tier}];
		if (total <= 0 || row.weight <= 0) continue;
		const double chance = (row.tier == 1 ? primary_chance : secondary_chance) * static_cast<double>(row.weight) / static_cast<double>(total);
		double& best = m_drop_chance[row.item_id];
		best = std::max(best, chance);
	}
	return true;
}

bool game_data::sold_in_shop(int item_id) const
{
	return std::any_of(m_shops.begin(), m_shops.end(), [item_id](const auto& shop)
	{
		return std::any_of(shop.second.begin(), shop.second.end(), [item_id](const shop_entry& entry) { return entry.item_id == item_id; });
	});
}

double game_data::drop_chance(int item_id) const
{
	const auto found = m_drop_chance.find(item_id);
	return found != m_drop_chance.end() ? found->second : 0.0;
}

bool game_data::read_formulas(const std::filesystem::path& formulas_dir)
{
	// The server's own reader (server/formula_files.cpp) cannot be linked here; this one reads the same files the same way
	std::error_code code;
	std::vector<std::filesystem::path> files;
	for (std::filesystem::directory_iterator it(formulas_dir, code), end; !code && it != end; it.increment(code))
	{
		std::error_code entry_code;
		if (it->is_regular_file(entry_code) && it->path().extension() == ".json") files.push_back(it->path());
	}
	if (code || files.empty())
	{
		hb::logger::error("formulas: cannot read {} ({})", formulas_dir.string(), code ? code.message() : "no .json files");
		return false;
	}
	std::sort(files.begin(), files.end());

	for (const auto& file : files)
	{
		std::ifstream stream(file, std::ios::binary);
		const std::string bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
		try
		{
			// allow_exceptions, ignore_comments: the files open with // comments, as the server reads them
			const nlohmann::json document = nlohmann::json::parse(bytes, nullptr, true, true);
			for (const auto& [id, value] : document.items())
			{
				const auto expression = value.find("expression");
				if (expression == value.end() || !expression->is_string()
					|| !m_formulas.add_formula(id, expression->get<std::string>(), value.value("description", std::string())))
				{
					hb::logger::error("formulas: {}: formula '{}' cannot be used", file.filename().string(), id);
					return false;
				}
			}
		}
		catch (const std::exception& failure)
		{
			hb::logger::error("formulas: {}: not valid JSON ({})", file.filename().string(), failure.what());
			return false;
		}
	}
	for (const char* id : required_formulas)
	{
		if (!m_formulas.has_formula(id))
		{
			hb::logger::error("formulas: {} has no '{}' formula", formulas_dir.string(), id);
			return false;
		}
	}

	// As the server builds m_level_exp_table (game_boot.cpp): index = level, up to the cap and one past it
	constexpr int top = hb::shared::limits::PlayerMaxLevel + 1;
	m_level_exp.assign(static_cast<std::size_t>(top) + 1, 0);
	for (int level = 1; level <= top; ++level)
	{
		m_level_exp[static_cast<std::size_t>(level)] = calc::level_exp(m_formulas, calc::level{static_cast<double>(level)});
	}
	return true;
}

std::uint32_t game_data::exp_to_next(int level) const
{
	const std::size_t next = static_cast<std::size_t>(std::max(level, 0)) + 1;
	return next < m_level_exp.size() ? m_level_exp[next] : 0;
}

std::uint64_t game_data::total_exp(int level, std::uint32_t exp) const
{
	std::uint64_t total = exp;
	for (int earlier = 1; earlier < level; ++earlier) total += exp_to_next(earlier);
	return total;
}

int game_data::max_level() const
{
	return hb::shared::limits::PlayerMaxLevel;
}

int game_data::max_hp(int level, int str, int vit) const
{
	return calc::max_hp(m_formulas, calc::level{double(level)}, calc::str{double(str)}, calc::vit{double(vit)}, calc::angelic_str{0.0});
}

int game_data::max_mp(int level, int intel, int mag) const
{
	return calc::max_mp(m_formulas, calc::level{double(level)}, calc::intel{double(intel)}, calc::mag{double(mag)}, calc::angelic_int{0.0},
		calc::angelic_mag{0.0});
}

int game_data::max_sp(int level, int str) const
{
	return calc::max_sp(m_formulas, calc::level{double(level)}, calc::str{double(str)}, calc::angelic_str{0.0});
}

int game_data::max_load(int level, int str) const
{
	return calc::max_load(m_formulas, calc::level{double(level)}, calc::str{double(str)}, calc::angelic_str{0.0});
}

template <typename row_type>
static const row_type* find_row(const std::map<int, row_type>& rows, int id)
{
	const auto found = rows.find(id);
	return found != rows.end() ? &found->second : nullptr;
}

const item_info* game_data::item(int id) const { return find_row(m_items, id); }
const npc_info* game_data::npc(int id) const { return find_row(m_npcs, id); }
const magic_info* game_data::magic(int id) const { return find_row(m_magics, id); }
const skill_info* game_data::skill(int id) const { return find_row(m_skills, id); }

const std::vector<shop_entry>& game_data::shop_of_npc(int npc_config_id) const
{
	static const std::vector<shop_entry> none;
	const auto mapped = m_npc_shops.find(npc_config_id);
	if (mapped == m_npc_shops.end()) return none;
	const auto shop = m_shops.find(mapped->second);
	return shop != m_shops.end() ? shop->second : none;
}

} // namespace hb::bot_host
