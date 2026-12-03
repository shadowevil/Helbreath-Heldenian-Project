#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "appearance.h"
#include "net_constants.h"
#include "player_database.h"

/// <summary>An account's row in player.db.</summary>
/// <tags>player db, account, character save</tags>
/// <remarks>The accounts, characters and block lists live in player.db (HH-0146). Every function below that takes a player_db is given hb::server::db::open_player_database(); the global checks open it themselves.</remarks>
struct account_record
{
	char name[11];
	char password_hash[65];
	char password_salt[33];
	char email[52];
	char created_at[32];
	char password_changed_at[32];
	char last_ip[32];
};

struct character_record
{
	char account_name[11];
	char character_name[11];
	char created_at[32];
	hb::shared::entity::PlayerAppearance appearance;
	int level;
	uint32_t exp;
	char map_name[11];
	int map_x;
	int map_y;
	int hp;
	int mp;
	int sp;
	int str;
	int vit;
	int dex;
	int intl;
	int mag;
	int chr;
	int gender;
	int skin;
	int hair_style;
	int hair_color;
	int underwear;
};

struct character_summary
{
	char character_name[11];
	hb::shared::entity::PlayerAppearance appearance;
	uint16_t sex;
	uint16_t skin;
	uint16_t level;
	uint32_t exp;
	char map_name[11];
};

struct character_state
{
	char account_name[11];
	char character_name[11];
	char profile[256];
	char location[11];
	char map_name[11];
	int map_x;
	int map_y;
	int hp;
	int mp;
	int sp;
	int level;
	int rating;
	int str;
	int intl;
	int vit;
	int dex;
	int mag;
	int chr;
	int luck;
	uint32_t exp;
	int lu_pool;
	int enemy_kill_count;
	int pk_count;
	uint32_t reward_gold;
	int down_skill_index;
	int id_num1;
	int id_num2;
	int id_num3;
	int sex;
	int skin;
	int hair_style;
	int hair_color;
	int underwear;
	int hunger_status;
	int timeleft_rating;
	int timeleft_force_recall;
	int timeleft_firm_stamina;
	int penalty_block_year;
	int penalty_block_month;
	int penalty_block_day;
	int quest_number;
	int quest_id;
	int current_quest_count;
	int quest_reward_type;
	int quest_reward_amount;
	int contribution;
	int war_contribution;
	int quest_completed;
	int special_event_id;
	int super_attack_left;
	int special_ability_time;
	char locked_map_name[11];
	int locked_map_time;
	int crusade_job;
	uint32_t crusade_guid;
	int construct_point;
	int dead_penalty_time;
	int party_id;
	int gizon_item_upgrade_left;
	hb::shared::entity::PlayerAppearance appearance;
};

struct item_row
{
	int slot;
	int item_id;
	int64_t count;
	int touch_effect_type;
	int touch_effect_value1;
	int touch_effect_value2;
	int touch_effect_value3;
	int item_color;
	int spec_effect_value1;
	int spec_effect_value2;
	int spec_effect_value3;
	int cur_durability;
	int custom_made;
	int prefix_type;
	int prefix_value;
	int secondary_type;
	int secondary_value;
	int enchant_bonus;
	int pos_x;
	int pos_y;
	int is_equipped;
};

struct bank_item_row
{
	int slot;
	int item_id;
	int64_t count;
	int touch_effect_type;
	int touch_effect_value1;
	int touch_effect_value2;
	int touch_effect_value3;
	int item_color;
	int spec_effect_value1;
	int spec_effect_value2;
	int spec_effect_value3;
	int cur_durability;
	int custom_made;
	int prefix_type;
	int prefix_value;
	int secondary_type;
	int secondary_value;
	int enchant_bonus;
};

/// <summary>The slot of the first kept row, a stored item that cannot be loaded (HH-0538); no real slot reaches it.</summary>
/// <tags>kept items, character save</tags>
constexpr int kept_item_first_slot = 100000;
static_assert(kept_item_first_slot > hb::shared::limits::MaxItems && kept_item_first_slot > hb::shared::limits::MaxBankItems);

struct indexed_value
{
	int index;
	int value;
};

struct equipped_item
{
	int item_id;
	int item_color;
};

class CClient;

/// <summary>What a query for one row came to: a database failure is never taken for a missing row.</summary>
enum class row_lookup
{
	found,
	missing,
	failed,
};

/// <summary>Reads the account's record; names compare without case. outData is written only when found.</summary>
/// <remarks>A row without a password hash or salt is a failure: no password can match it.</remarks>
[[nodiscard]] row_lookup find_account(hb::server::db::player_db* db, std::string_view account_name, account_record& outData);
bool update_account_password(hb::server::db::player_db* db, std::string_view account_name, std::string_view passwordHash, std::string_view passwordSalt);
/// <summary>The account's characters, ordered by name.</summary>
/// <returns>False on any database failure, a read error part way included (HH-0186).</returns>
bool list_character_summaries(hb::server::db::player_db* db, std::string_view account_name, std::vector<character_summary>& outChars);
bool load_character_state(hb::server::db::player_db* db, std::string_view character_name, character_state& outState);
/// <summary>Loads the character's inventory rows, ordered by slot.</summary>
/// <returns>False on a failed load: a read error ends the loop early, and anything but done is a failure (HH-0186). The loaders below follow the same rule.</returns>
bool load_character_items(hb::server::db::player_db* db, std::string_view character_name, std::vector<item_row>& outItems);
/// <summary>Loads the character's bank rows, ordered by slot.</summary>
bool load_character_bank_items(hb::server::db::player_db* db, std::string_view character_name, std::vector<bank_item_row>& outItems);
/// <summary>Loads the x and y position of each inventory slot.</summary>
bool load_character_item_positions(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outPositionsX, std::vector<indexed_value>& outPositionsY);
/// <summary>Loads which inventory slots are equipped.</summary>
bool load_character_item_equips(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outEquips);
/// <summary>Loads the mastery value of each magic.</summary>
bool load_character_magic_mastery(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outMastery);
/// <summary>Loads the mastery value of each skill.</summary>
bool load_character_skill_mastery(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outMastery);
/// <summary>Loads the skill-use counter (ssn) of each skill.</summary>
bool load_character_skill_ssn(hb::server::db::player_db* db, std::string_view character_name, std::vector<indexed_value>& outValues);
bool load_equipped_item_appearances(hb::server::db::player_db* db, std::string_view character_name, std::vector<equipped_item>& outItems);
bool insert_character_state(hb::server::db::player_db* db, const character_state& state);
bool insert_character_items(hb::server::db::player_db* db, std::string_view character_name, const std::vector<item_row>& items);
bool insert_character_bank_items(hb::server::db::player_db* db, std::string_view character_name, const std::vector<bank_item_row>& items);
bool insert_character_item_positions(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& positionsX, const std::vector<indexed_value>& positionsY);
bool insert_character_item_equips(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& equips);
bool insert_character_magic_mastery(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& mastery);
bool insert_character_skill_mastery(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& mastery);
bool insert_character_skill_ssn(hb::server::db::player_db* db, std::string_view character_name, const std::vector<indexed_value>& values);
bool insert_account_record(hb::server::db::player_db* db, const account_record& data);
bool insert_character_record(hb::server::db::player_db* db, const character_record& data);
// Every writer of the seven tables of character rows (db/saved_rows.h) is in player_store.cpp, and it either takes the
// session, as the save does, or calls player_db::mark_rows_unknown(): a session remembers what it stored and would
// not write it again. A session that another one of its character has replaced never saves after that one has loaded.

/// <summary>Saves a character's whole state (character row, items, bank, positions, equips, magic and skill values) in one transaction that rolls back on any failure.</summary>
/// <tags>character save, snapshot, player db</tags>
bool save_character_snapshot(hb::server::db::player_db* db, CClient* client);
/// <summary>The rows of save_character_snapshot alone, inside the caller's transaction, which the caller rolls back when this returns false, and after whose end it calls m_saved_rows.note_ended(). Numbered rows are written only when they changed; the character row always, as exactly one row must be there (HH-0501).</summary>
/// <tags>character save, snapshot, group save, player db</tags>
bool write_character_rows(hb::server::db::player_db* db, CClient* client);
/// <summary>Updates only the saved map and coordinates of a character owned by the specified account.</summary>
/// <returns>The stored character name after a successful update, or nullopt on failure.</returns>
std::optional<std::string> update_character_location(hb::server::db::player_db* db, std::string_view account_name,
	std::string_view character_name, std::string_view map_name, int map_x, int map_y);
/// <summary>Deletes the character (child rows cascade) only when account_name owns it; false when no row was deleted.</summary>
/// <remarks>Scoped to the owning account because player.db holds every account's characters in one table.</remarks>
bool delete_character_data(hb::server::db::player_db* db, std::string_view account_name, std::string_view character_name);

/// <summary>Loads one account's block list as (blocked account, blocked character) pairs; save replaces the account's rows.</summary>
bool load_block_list(hb::server::db::player_db* db, std::string_view account_name, std::vector<std::pair<std::string, std::string>>& outBlocks);
/// <summary>The rows of save_block_list alone, inside the caller's transaction.</summary>
bool write_block_list(hb::server::db::player_db* db, std::string_view account_name, const std::vector<std::pair<std::string, std::string>>& blocks);
bool save_block_list(hb::server::db::player_db* db, std::string_view account_name, const std::vector<std::pair<std::string, std::string>>& blocks);
/// <summary>The account that owns the character, nullopt when no character of that name exists; names compare without case.</summary>
std::optional<std::string> resolve_character_to_account(std::string_view character_name);
/// <summary>Legacy form of resolve_character_to_account that copies the account name into a char buffer, truncating to fit.</summary>
/// <remarks>Callers outside db/: cmd_set_admin.cpp, game_cmd_block.cpp, game_cmd_goto.cpp.</remarks>
bool resolve_character_to_account(std::string_view character_name, char* outAccountName, size_t accountNameSize);

/// <summary>Whether a character of that name exists in any account. Names compare without case.</summary>
[[nodiscard]] row_lookup find_character_name(std::string_view character_name);
/// <summary>Whether an account of that name exists; reads nothing else of it. Names compare without case.</summary>
[[nodiscard]] row_lookup find_account_name(std::string_view account_name);

/// <summary>Counts of accounts and characters, and the accounts above the four-character limit.</summary>
struct account_stats
{
	int accounts;
	int characters;
	std::vector<std::pair<std::string, int>> over_limit; // accounts with >4 characters
};
account_stats count_account_stats();
