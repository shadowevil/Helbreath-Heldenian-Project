// bot_game_data.h: the game's rules as the brain reads them (HH-0663): world.db's content tables and the server's formulas, loaded
// read-only once at start-up and shared by every bot as const game_data&.

#pragma once

#include "bot_world_db.h"
#include "formula_engine.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>An items row: what a bot needs to judge, equip, stack, sell and carry an item.</summary>
/// <tags>items, world.db, game data</tags>
struct item_info
{
	int id = 0;
	std::string name;
	int type = 0;
	int sub_type = 0;
	int equip_pos = 0;               // hb::shared::item::EquipPos; 0 not equippable
	int weapon_class = 0;
	int effect_type = 0;
	std::vector<int> effect_values;  // item_effect_value1..6
	int durability = 0;
	int sell_price = 0;
	int weight = 0;                  // a hundredth of a stone: STR needed to wield is ceil(weight / 1000) (item_manager.cpp)
	int swing_speed = 0;
	int level_requirement = 0;
	int gender_requirement = 0;
	int related_skill = 0;
	bool stackable = false;
	std::string display_name;        // the localization's item.<name>.name (enUS), what a player calls it; the row's name when it has none
};

/// <summary>An npc_configs row: what a bot needs to pick, fight and value a monster.</summary>
/// <tags>npc configs, monsters, world.db, game data</tags>
struct npc_info
{
	int id = 0;
	std::string name;
	int type = 0;
	int hp_min = 0;
	int hp_max = 0;
	int exp_min = 0;
	int exp_max = 0;
	int gold_min = 0;
	int gold_max = 0;
	int min_damage = 0;
	int max_damage = 0;
	int side = 0;                    // 1 aresden, 2 elvine, 0 neutral, 10 monsters (entity_manager.cpp target_search)
	int attack_range = 0;
	int target_search_range = 0;     // how far it looks for a target, and then walks up to it (HH-0695)
	int magic_level = 0;
	int resist_magic = 0;            // against a spell's hit ratio (combat_manager.cpp check_resisting_magic_success)
	int action_time = 0;             // ms between its actions, a step among them (HH-0788: the threat memory's step time)
	int hit_ratio = 0;               // its melee hit ratio (for IQ 3's risk, HH-0789)
};

/// <summary>A magic_configs row.</summary>
/// <tags>magic, spells, world.db, game data</tags>
struct magic_info
{
	int id = 0;
	std::string name;
	int type = 0;
	int delay_time = 0;
	int mana_cost = 0;               // value1
	int int_limit = 0;
	int gold_cost = 0;               // -1: not for sale
	int category = 0;
	int last_time = 0;               // seconds an effect lasts (protect, hold)
	std::vector<int> values;         // value1..value12; value(n) reads them (magic_manager.cpp: 4-6 the spot dice, 7-9 the area dice,
	                                 // 2 and 3 the area's half width and height)

	/// <summary>valueN (1-based) of the row; 0 past the end.</summary>
	int value(std::size_t n) const { return n >= 1 && n <= values.size() ? values[n - 1] : 0; }
};

/// <summary>A skill_configs row.</summary>
/// <tags>skills, world.db, game data</tags>
struct skill_info
{
	int id = 0;
	std::string name;
	int type = 0;
	bool useable = false;
	int use_method = 0;
};

/// <summary>A potion_configs row (an alchemy recipe).</summary>
/// <tags>alchemy, potions, world.db, game data</tags>
struct potion_info
{
	int id = 0;
	int result_item_id = 0;
	std::vector<int> ingredients;    // array0..11
	int skill_limit = 0;
	int difficulty = 0;
};

/// <summary>A teleport_destinations row: a paid teleporter's (William's) destination.</summary>
/// <tags>teleport, william, world.db, game data</tags>
struct paid_teleport
{
	int id = 0;
	std::string npc_name;
	std::string source_location;
	std::string dest_map;
	int dest_x = 0;
	int dest_y = 0;
	int cost = 0;
	int min_level = 0;
	int max_level = 0;                // exclusive (3.82, teleport_list_manager.cpp refusal)
	std::string side;                 // aresden, elvine, both, all or heldenian (the column is text)
	bool hunter_allowed = false;
	bool neutral_allowed = false;
	bool criminal_allowed = false;
};

/// <summary>A map_spot_mob_generators row: a fixed spawn area.</summary>
/// <tags>spawn, monsters, world.db, game data</tags>
struct spot_generator
{
	std::string map;
	int index = 0;
	int type = 0;
	int x = 0;
	int y = 0;
	int width = 0;
	int height = 0;
	int npc_config_id = 0;
	int max_mobs = 0;
};

/// <summary>A map_npcs row: a fixed NPC (shopkeeper, guard, teleporter).</summary>
/// <tags>npcs, world.db, game data</tags>
struct map_npc
{
	std::string map;
	int npc_config_id = 0;
	int move_type = 0;
	std::string name_prefix;
};

/// <summary>One shop's stock entry.</summary>
/// <tags>shops, world.db, game data</tags>
struct shop_entry
{
	int item_id = 0;
	int made_plus = 0;
};

/// <summary>One monster kind at a spot and how many of it are about: the spot's own spawns, or kinds that reach it from around
/// (HH-0669: a spawn area nearby, the map's random generator).</summary>
/// <tags>planner, hunting spot, spawn</tags>
struct mix_entry
{
	int npc_config_id = 0;
	double weight = 0.0;      // monsters of the kind about the spot (random_mix: its share of the spawns)
	bool roaming = false;     // reaches the spot from around it; not the spot's own spawn
	bool operator==(const mix_entry&) const = default;
};

/// <summary>The kinds a map's random generator spawns at a generator level, by share of the spawns: a mirror of the server's
/// process_random_spawns (entity_manager.cpp, the level switch and spawn_table), counted per master spawn (groups not counted). Empty
/// for a level the server has no mix for.</summary>
/// <tags>spots, spawn, random generator</tags>
/// <remarks>Kept in code, not bots.json: it is the server's rule, not a behaviour (d-167). Change it with entity_manager.cpp. A result
/// whose spawn_table row has no config (-1) spawns nothing and is left out; a dice face the switch misses falls to the table's default
/// (orc, config 5), as the server does.</remarks>
const std::vector<mix_entry>& random_mix(int generator_level);

/// <summary>Everything the brain reads about the game, loaded once; never changed after load.</summary>
/// <tags>game data, world.db, formulas, brain</tags>
/// <remarks>The bot host reads world.db read-only and never writes it; the deployed copy is the one the server plays by (its seed may
/// differ). A missing table or formula fails the load with one log line, and the host does not start.</remarks>
class game_data
{
public:
	/// <summary>Reads world.db and every formulas/*.json; nullopt, with one log line, when either cannot be read.</summary>
	static std::optional<game_data> load(const std::filesystem::path& world_db, const std::filesystem::path& formulas_dir);

	/// <summary>The navigation part: teleports and maps.</summary>
	const world_data& world() const { return m_world; }

	/// <summary>The exp a character of this level needs for the next (the server's m_level_exp_table[level + 1]); 0 past the cap.</summary>
	std::uint32_t exp_to_next(int level) const;
	/// <summary>All the exp a character of this level with this progress into it has earned since level 1.</summary>
	std::uint64_t total_exp(int level, std::uint32_t exp) const;
	/// <summary>The highest level the table holds (hb::shared::limits::PlayerMaxLevel).</summary>
	int max_level() const;

	/// <summary>The server's max_hp, max_mp, max_sp and max_load formulas for these stats (angelic pendants not counted).</summary>
	int max_hp(int level, int str, int vit) const;
	int max_mp(int level, int intel, int mag) const;
	int max_sp(int level, int str) const;
	int max_load(int level, int str) const;

	/// <summary>The row with this id; nullptr when there is none.</summary>
	const item_info* item(int id) const;
	const npc_info* npc(int id) const;
	const magic_info* magic(int id) const;
	const skill_info* skill(int id) const;

	/// <summary>The stock of the shop an NPC config keeps (npc_shop_mapping, then shop_items); empty when it keeps none.</summary>
	const std::vector<shop_entry>& shop_of_npc(int npc_config_id) const;

	const std::map<int, item_info>& items() const { return m_items; }
	const std::map<int, npc_info>& npcs() const { return m_npcs; }
	const std::map<int, magic_info>& magics() const { return m_magics; }
	const std::map<int, skill_info>& skills() const { return m_skills; }
	const std::vector<potion_info>& potions() const { return m_potions; }
	const std::vector<paid_teleport>& paid_teleports() const { return m_paid_teleports; }
	const std::vector<spot_generator>& spot_generators() const { return m_spot_generators; }
	/// <summary>The monsters a map keeps alive, by kind (HH-0783), built at load: its spawn areas' max_mobs, and on a random-spawn map the
	/// maximum_object - 30 less those that its generator fills by random_mix (spot_catalogue::build's count). Empty for a map with neither.</summary>
	const std::vector<mix_entry>& map_population(std::string_view map) const;
	const std::vector<map_npc>& map_npcs() const { return m_map_npcs; }
	const std::map<int, std::vector<shop_entry>>& shops() const { return m_shops; }
	const std::map<int, int>& npc_shops() const { return m_npc_shops; }

	/// <summary>Whether any shop stocks the item.</summary>
	bool sold_in_shop(int item_id) const;
	/// <summary>The best chance a single kill drops the item (HH-0670): over every drop table and tier, the tier's base chance (the server's
	/// 10% primary, 5% secondary) times the item's share of the tier's weight; 0 when no table drops it.</summary>
	double drop_chance(int item_id) const;

private:
	bool read_tables(sqlite3* db);
	bool read_formulas(const std::filesystem::path& formulas_dir);
	/// <summary>The localization's item names onto the items read before (HH-0670).</summary>
	bool read_item_names(sqlite3* db);
	/// <summary>drop_entries into m_drop_chance (HH-0670).</summary>
	bool read_drop_chances(sqlite3* db);
	/// <summary>m_map_populations from the spawn areas and maps read before (HH-0783).</summary>
	void build_map_populations();

	world_data m_world;
	hb::shared::formula_engine m_formulas;
	std::vector<std::uint32_t> m_level_exp;   // index: level
	std::map<int, item_info> m_items;
	std::map<int, npc_info> m_npcs;
	std::map<int, magic_info> m_magics;
	std::map<int, skill_info> m_skills;
	std::vector<potion_info> m_potions;
	std::vector<paid_teleport> m_paid_teleports;
	std::vector<spot_generator> m_spot_generators;
	std::vector<map_npc> m_map_npcs;
	std::map<int, std::vector<shop_entry>> m_shops;   // shop_id -> stock in sort order
	std::map<int, int> m_npc_shops;                   // npc_config_id -> shop_id
	std::map<int, double> m_drop_chance;              // item_id -> best chance a kill drops it (drop_chance)
	std::map<std::string, std::vector<mix_entry>, std::less<>> m_map_populations;   // map -> map_population
};

} // namespace hb::bot_host
