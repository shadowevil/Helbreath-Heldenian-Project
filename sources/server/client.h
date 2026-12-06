#pragma once


#include "common_types.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "asio_socket.h"
#include "item.h"
#include "magic.h"
#include "global_def.h"
#include "net_constants.h"
#include <cstdint>
#include <fstream>
#include <memory>
#include <vector>
#include <string>
#include <set>
#include "game_geometry.h"
#include "game/localization_language.h"
#include <optional>
#include "appearance.h"
#include "player_status_data.h"
#include "string_compat.h"
#include "direction_helpers.h"
#include "action/action_state.h"
#include "entity_stream.h"
#include "db/player_store.h"
#include "db/saved_rows.h"
#include "forced_logout.h"
#include "spectate.h"
using hb::shared::direction::direction;
using namespace std;

namespace hb::server::config { constexpr int ClientSocketBlockLimit = 2000; } // Queue size per client

// hb::shared::limits::MaxMagicType and hb::shared::limits::MaxSkillType are defined in net_constants.h

namespace hb::server::config { constexpr int SpecialAbilityTimeSec = 1200; }

class CClient  
{
public:

	int m_angelic_str, m_angelic_int, m_angelic_dex, m_angelic_mag;
		
	char m_var;
	short m_v1;
	char m_hero_armour_bonus;

	/// <summary>Starts a party led by this client with a new guid and no other members; returns false when the client already has a party rank.</summary>
	/// <tags>party</tags>
	bool create_new_party();

	bool m_magic_item;
	hb::server::action::action_state m_action_state; // server-clock action timeline and budget (action pipeline)
	int m_spell_count;
	bool m_magic_pause_time;

	bool m_is_client_connected;
	uint32_t m_last_msg_id;
	uint32_t m_last_msg_time;
	size_t m_last_msg_size;

	CClient(asio::io_context& ctx);
	/// <summary>Closes the socket and frees the item and bank item lists.</summary>
	/// <remarks>Runs on every path that deletes a client (delete_client, failed sends, shutdown). Pending socket handlers hold the socket until they end aborted and report nothing; the cancel and close run on its strand (HH-0178).</remarks>
	virtual ~CClient();

	char m_char_name[hb::shared::limits::CharNameLen];
	char m_account_name[hb::shared::limits::AccountNameLen];

	bool  m_is_init_complete;
	// Set when request_init_data_handler has finished: the session state it sets (crusade and Heldenian ids,
	// construction points, war location, position on the map) is in place, so gameplay messages are accepted (HH-0281)
	bool  m_is_init_data_sent;
	bool  m_is_msg_send_available;

	char  m_map_name[11];
	char  m_map_index;
	short m_x, m_y;
	
	char  m_location[11];

	direction m_dir;
	short m_type;
	short m_original_type;
	hb::shared::entity::PlayerAppearance m_appearance;
	hb::shared::entity::PlayerStatus m_status;

	/// <summary>Returns the weapon_class of the equipped weapon (right hand, else two hand), or weapon_class::none when unarmed.</summary>
	/// <tags>weapon, equipment</tags>
	/// <remarks>Reads directly from the equipped item's config.</remarks>
	hb::shared::item::weapon_class::weapon_class get_equipped_weapon_class() const
	{
		using hb::shared::item::EquipPos;
		using hb::shared::item::to_int;
		int slot = m_item_equipment_status[to_int(EquipPos::RightHand)];
		if (slot == -1) slot = m_item_equipment_status[to_int(EquipPos::TwoHand)];
		if (slot == -1 || !m_item_list[slot]) return hb::shared::item::weapon_class::none;
		return m_item_list[slot]->get_weapon_class();
	}

	/// <summary>Whether the number is a skill's. An item or a quest may name none (-1).</summary>
	/// <tags>skill</tags>
	static constexpr bool is_skill(int skill)
	{
		return skill >= 0 && skill < hb::shared::limits::MaxSkillType;
	}

	/// <summary>The level of a skill, 0 when the number is no skill's.</summary>
	/// <tags>skill, mastery</tags>
	int skill_level(int skill) const
	{
		return is_skill(skill) ? m_skill_mastery[skill] : 0;
	}

	uint32_t m_time, m_hp_time, m_mp_time, m_sp_time, m_auto_save_time, m_hunger_time, m_warm_effect_time;
	uint32_t m_afk_activity_time;

	char m_sex, m_skin, m_hair_style, m_hair_color, m_underwear;

	int  m_hp;						// Hit Point
	int  m_hp_stock;
	int  m_mp;
	int  m_sp;
	uint32_t  m_exp;
	uint32_t m_next_level_exp;
	bool m_is_killed;

	int  m_defense_ratio;		// Defense Ratio
	int  m_hit_ratio;			// Hit Ratio


	int  m_damage_absorption_armor[hb::shared::item::DEF_MAXITEMEQUIPPOS];		// Damage
	int  m_damage_absorption_shield;	// Parrying ?  Damage

	int  m_level;
	int  m_str, m_int, m_vit, m_dex, m_mag, m_charisma;
	int  m_luck; 
	int  m_levelup_pool;
	char m_aura;
	int m_gizon_item_upgrade_left;

	int m_add_trans_mana, m_add_charge_critical;


	uint32_t m_reward_gold;
	int  m_enemy_kill_count, m_player_kill_count;
	int  m_cur_weight_load;

	char m_side;
	
	bool m_inhibition;

	short total_item_repair;
	struct
	{
		char index;
		int32_t price;
		short item_id; // the item quoted for, which confirm repairs only if the slot still holds it (HH-0273)
		hb::shared::item::item_instance_data item_data;
	} m_repair_all[hb::shared::limits::MaxItems];

	int m_attack_dice_throw_sm;
	int m_attack_dice_range_sm;
	int m_attack_dice_throw_l;
	int m_attack_dice_range_l;
	int m_attack_bonus_sm;
	int m_attack_bonus_l;

	CItem * m_item_list[hb::shared::limits::MaxItems];
	hb::shared::geometry::GamePoint m_item_pos_list[hb::shared::limits::MaxItems];
	CItem * m_item_in_bank_list[hb::shared::limits::MaxBankItems];
	std::vector<item_row> m_kept_items;           // stored bag rows that cannot be loaded, saved back as they are (HH-0538)
	std::vector<bank_item_row> m_kept_bank_items; // the same for the bank
	hb::server::db::saved_rows m_saved_rows;      // what the database holds of this session's rows (HH-0554)
	
	bool  m_is_item_equipped[hb::shared::limits::MaxItems];
	short m_item_equipment_status[hb::shared::item::DEF_MAXITEMEQUIPPOS];
	char  m_arrow_index;		// ?   .  -1( )

	char           m_magic_mastery[hb::shared::limits::MaxMagicType];
	unsigned char  m_skill_mastery[hb::shared::limits::MaxSkillType]; // v1.4

	int   m_skill_progress[hb::shared::limits::MaxSkillType];
	bool  m_skill_using_status[hb::shared::limits::MaxSkillType];
	int   m_skill_using_time_id[hb::shared::limits::MaxSkillType]; //v1.12

	char  m_magic_effect_status[hb::server::config::MaxMagicEffects];

	int   m_whisper_player_index;
	char  m_profile[256];

	int   m_hunger_status;

	uint32_t m_war_begin_time;
	bool  m_is_war_location;

	bool  m_is_poisoned;
	int   m_poison_level;
	uint32_t m_poison_time;
	
	int   m_penalty_block_year, m_penalty_block_month, m_penalty_block_day; // v1.4

	// Shared: pending async reads and writes and the posted close hold it too, so they can end after this client is
	// gone (HH-0178)
	std::shared_ptr<hb::shared::net::ASIOSocket> m_socket;
	// Which connection this slot holds; socket error events carry it so a stale one is ignored (HH-0178)
	std::uint64_t m_connection_id = 0;
	hb::server::forced_logout::body_state m_body;
	bool m_is_init_player_requested = false; // a connection binds one character, once
	bool m_is_bot_channel = false; // came through the bot port's handshake (HH-0651)

	int   m_rating;

	int   m_time_left_rating;
	int   m_time_left_force_recall;
	int   m_time_left_firm_stamina;

	bool is_force_set;   //hbest
	time_t m_force_start;

	bool  m_is_on_server_change;

	uint32_t   m_exp_stock;
	uint32_t m_exp_stock_time;		 // ExpStock ? .

	uint32_t   m_auto_exp_amount;		 // Auto-Exp
	uint32_t m_auto_exp_time;		 // Auto-Exp ? .

	uint32_t m_recent_attack_time;

	int   m_allocated_fish;
	int   m_fish_chance;
	
	char  m_ip_address[21];		 // IP address
	bool  m_is_safe_attack_mode;

	bool  m_is_on_waiting_process;
	
	int   m_super_attack_left;
	int   m_super_attack_count;

	short m_using_weapon_skill;

	int   m_mana_save_ratio;
	
	bool  m_is_lucky_effect;
	int   m_side_effect_max_hp_down;

	int   m_combo_attack_count;
	int   m_down_skill_index;

	int   m_magic_damage_save_item_index;

	short m_char_id_num1, m_char_id_num2, m_char_id_num3;

	int   m_abuse_count;
	

	bool  m_is_exchange_mode;			// Is In Exchange Mode? 
	int   m_exchange_h;					// Client ID to Exchanging with 
	char  m_exchange_name[hb::shared::limits::CharNameLen];	// Name of Client to Exchanging with
	static constexpr int max_exchange_items = 4; // the exchange window holds 4 offers a side
	short m_exchange_item_id[max_exchange_items];	// Item ID to validate exchange hasn't been tampered

	char  m_exchange_item_index[max_exchange_items];		// ItemID to Exchange
	int   m_exchange_item_amount[max_exchange_items];		// Ammount to exchange with
	// each offered item as the partner was shown it; confirm refuses a slot that no longer matches (HH-0272, H4)
	hb::shared::item::item_instance_data m_exchange_item_data[max_exchange_items]{};

	uint32_t m_exchange_revision{};
	bool  m_is_exchange_confirm;			// Has the user hit confirm? 
	int	  exchange_count;				//Keeps track of items which are on list

	int   m_quest;				 // ? Quest
	int   m_quest_id;			 // ? Quest ID
	int   m_asked_quest;
	int   m_asked_quest_map_index;	// the map the offer was made on; an accept on another map finds no offer
	int   m_cur_quest_count;
	
	int   m_quest_reward_type;
	int   m_quest_reward_amount;

	int   m_contribution;

	bool  m_quest_match_flag_loc;
	bool  m_is_quest_completed;

	int   m_custom_item_value_attack;
	int   m_custom_item_value_defense;

	int   m_min_attack_power_sm;			// Custom-Item    AP
	int   m_min_attack_power_l;

	int   m_max_attack_power_sm;			// Custom-Item    AP
	int   m_max_attack_power_l;

	bool  m_is_neutral;

	int   m_special_event_id;

	int   m_special_weapon_effect_type;
	int   m_special_weapon_effect_value;

	int   m_add_hp, m_add_sp, m_add_mp; 
	int   m_add_attack_ratio, m_add_poison_resistance, m_add_defense_ratio;
	int   m_add_magic_resistance, m_add_abs_physical_defense, m_add_abs_magical_defense; 
	int   m_add_combo_damage, m_add_exp, m_add_gold;

	int   m_add_resist_magic;
	int   m_add_physical_damage;
	int   m_add_magical_damage;	

	int   m_add_abs_air;
	int   m_add_abs_earth;
	int   m_add_abs_fire;
	int   m_add_abs_water;
	
	int   m_last_damage;

	int   m_skill_msg_recv_count;

	int   m_special_ability_time;
	bool  m_is_special_ability_enabled;
	uint32_t m_special_ability_start_time;
	int   m_special_ability_last_sec;

	int   m_special_ability_type;
	int   m_special_ability_equip_pos;
	int   m_alter_item_drop_index;

	int   m_war_contribution;

	uint32_t m_speed_hack_check_time;
	int   m_speed_hack_check_exp;		

	uint32_t m_initial_check_time_received;
	uint32_t m_initial_check_time;

	char  m_locked_map_name[11];
	int   m_locked_map_time;

	int   m_crusade_duty;						// : 1-. 2-. 3-
	uint32_t m_crusade_guid;						// GUID
	uint32_t m_heldenian_guid;
	bool m_in_recall_impossible_map;

	struct {
		char type;
		char side;
		short x, y;
	} m_crusade_structure_info[hb::shared::limits::MaxCrusadeStructures];
	int m_crusade_info_send_point;

	char m_sending_map_name[11];
	bool m_is_sending_map_status;

	int  m_construction_point;

	bool m_is_player_civil;

	int m_party_id;
	int m_party_status;
	int m_req_join_party_client_h;
	char m_req_join_party_name[hb::shared::limits::CharNameLen];

	int   m_party_rank;										// Party . -1 . 1  . 12 ?
	int   m_party_member_count;
	int   m_party_guid;										// v1.42 Party GUID
	struct {
	int  index;
	char name[hb::shared::limits::CharNameLen];
	} m_party_member_name[hb::shared::limits::MaxPartyMembers];

	uint32_t m_last_action_time;
	int m_dead_penalty_time;

	char m_whisper_player_name[hb::shared::limits::CharNameLen];
	bool m_is_inside_warehouse;
	bool m_is_inside_wizard_tower;
	bool m_is_inside_own_town;
	bool m_is_checking_whisper_player;
	bool m_is_own_location;
	bool m_is_processing_allowed;

	char m_hero_armor_bonus;

	bool m_is_being_resurrected;

	/// <summary>GameClock ms at which the resurrection offer in m_is_being_resurrected was made; the answer is good for resurrect_offer_ms (HH-0451).</summary>
	uint32_t m_resurrect_offer_time;

	char m_save_count;

	uint32_t m_last_version_warning_time = 0;
	uint32_t m_last_config_request_time = 0;
	std::optional<hb::shared::localization_language> m_localization_language;
	uint32_t m_last_damage_taken_time = 0;
	uint32_t m_last_hurt_time = 0; // by any cause; m_last_damage_taken_time knows swings and spells only
	uint32_t m_last_item_use_time = 0; // when the last potion or scroll use was accepted (d-076)
	uint32_t m_last_aimed_item_use_time = 0; // when the last aimed item use (kit, flag, seed, dye) was accepted (d-076)

	bool m_is_gm_mode = false;
	bool m_is_admin_invisible = false;
	uint32_t m_last_gm_immune_notify_time = 0;
	int m_admin_index = -1;
	int m_admin_level = 0;
	std::optional<uint32_t> m_last_online_list_time; // when the last /online list was sent (HH-0676); none yet
	std::optional<uint32_t> m_last_online_push_time; // when the last pushed /online snapshot was sent (viewer_changed); none yet
	std::optional<hb::server::spectate::link> m_spectating; // the player this GM watches (HH-0679); none when not spectating
	bool m_spectate_was_invisible = false;                  // the GM's admin invisibility before its spectate began
	std::vector<hb::server::spectate::link> m_spectators;   // the GMs watching this player

	// The entity wire ids this client holds (HH-0248): set when it is sent an entity's body, cleared with a leave
	hb::server::entity_stream::known_entities m_known_entities;

	struct CaseInsensitiveLess {
		bool operator()(const std::string& a, const std::string& b) const {
			return hb_stricmp(a.c_str(), b.c_str()) < 0;
		}
	};
	std::set<std::string, CaseInsensitiveLess> m_blocked_accounts;
	std::vector<std::pair<std::string, std::string>> m_blocked_accounts_list;
	bool m_block_list_dirty = false;

private:
	/// <summary>Creates the socket and clears the profile, names and location.</summary>
	void init_socket_and_names(asio::io_context& ctx);
	/// <summary>Resets the connection, message and activity state and the angelic and level-up stats.</summary>
	void init_connection_state();
	/// <summary>Resets the repair table, the equipment status and the item and bank item lists.</summary>
	void init_items();
	/// <summary>Resets the magic and skill mastery and skill use state.</summary>
	void init_masteries();
	/// <summary>Resets the position, direction, type, appearance and status.</summary>
	void init_position_and_appearance();
	/// <summary>Resets the attack and defence values, the killed flag, magic effects, whisper and hunger.</summary>
	void init_combat_and_whisper();
	/// <summary>Resets the war, poison, rating, server change, stock, fish, ability and combo state.</summary>
	void init_war_poison_and_fish();
	/// <summary>Resets the character ids, party, exchange and quest state.</summary>
	void init_party_exchange_and_quest();
	/// <summary>Resets the contribution, bonuses, special ability, experience and locked map state.</summary>
	void init_special_abilities_and_lock();
	/// <summary>Resets the crusade, map status, location flags, resurrection and spell state.</summary>
	void init_crusade_and_flags();
};
