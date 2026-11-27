#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>
#include "appearance.h"
#include "player_database.h"

// The accounts, characters and block lists in player.db (HH-0146). Every function below that takes an account_db
// is given hb::server::db::open_player_database(); the global checks open it themselves.
using account_db = hb::server::db::player_db;

struct AccountDbAccountData
{
	char name[11];
	char password_hash[65];
	char password_salt[33];
	char email[52];
	char created_at[32];
	char password_changed_at[32];
	char last_ip[32];
};

struct AccountDbCharacterData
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

struct AccountDbCharacterSummary
{
	char character_name[11];
	hb::shared::entity::PlayerAppearance appearance;
	uint16_t sex;
	uint16_t skin;
	uint16_t level;
	uint32_t exp;
	char map_name[11];
};

struct AccountDbCharacterState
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

struct AccountDbItemRow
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

struct AccountDbBankItemRow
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

struct AccountDbIndexedValue
{
	int index;
	int value;
};

struct AccountDbEquippedItem
{
	int item_id;
	int item_color;
};

class CClient;

bool load_account_record(account_db* db, const char* account_name, AccountDbAccountData& outData);
bool update_account_password(account_db* db, const char* account_name, const char* passwordHash, const char* passwordSalt);
bool list_character_summaries(account_db* db, const char* account_name, std::vector<AccountDbCharacterSummary>& outChars);
bool load_character_state(account_db* db, const char* character_name, AccountDbCharacterState& outState);
bool load_character_items(account_db* db, const char* character_name, std::vector<AccountDbItemRow>& outItems);
bool load_character_bank_items(account_db* db, const char* character_name, std::vector<AccountDbBankItemRow>& outItems);
bool load_character_item_positions(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outPositionsX, std::vector<AccountDbIndexedValue>& outPositionsY);
bool load_character_item_equips(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outEquips);
bool load_character_magic_mastery(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outMastery);
bool load_character_skill_mastery(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outMastery);
bool load_character_skill_ssn(account_db* db, const char* character_name, std::vector<AccountDbIndexedValue>& outValues);
bool load_equipped_item_appearances(account_db* db, const char* character_name, std::vector<AccountDbEquippedItem>& outItems);
bool insert_character_state(account_db* db, const AccountDbCharacterState& state);
bool insert_character_items(account_db* db, const char* character_name, const std::vector<AccountDbItemRow>& items);
bool insert_character_bank_items(account_db* db, const char* character_name, const std::vector<AccountDbBankItemRow>& items);
bool insert_character_item_positions(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& positionsX, const std::vector<AccountDbIndexedValue>& positionsY);
bool insert_character_item_equips(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& equips);
bool insert_character_magic_mastery(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& mastery);
bool insert_character_skill_mastery(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& mastery);
bool insert_character_skill_ssn(account_db* db, const char* character_name, const std::vector<AccountDbIndexedValue>& values);
bool insert_account_record(account_db* db, const AccountDbAccountData& data);
bool insert_character_record(account_db* db, const AccountDbCharacterData& data);
bool save_character_snapshot(account_db* db, const CClient* client);
// Deletes the character (child rows cascade) only when account_name owns it; false when no row was deleted.
bool delete_character_data(account_db* db, const char* account_name, const char* character_name);

// Block list of one account: (blocked account, blocked character) pairs. Save replaces the account's rows.
bool load_block_list(account_db* db, const char* account_name, std::vector<std::pair<std::string, std::string>>& outBlocks);
bool save_block_list(account_db* db, const char* account_name, const std::vector<std::pair<std::string, std::string>>& blocks);
bool resolve_character_to_account(const char* character_name, char* outAccountName, size_t accountNameSize);

// Global name checks (names compare without case)
bool character_name_exists_globally(const char* character_name);
bool account_name_exists(const char* account_name);

// Global counts
struct account_stats
{
	int accounts;
	int characters;
	std::vector<std::pair<std::string, int>> over_limit; // accounts with >4 characters
};
account_stats count_account_stats();
