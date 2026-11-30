#pragma once
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <array>
#include "player_controller.h"
#include "net_constants.h"
#include "appearance.h"
#include "player_status_data.h"
#include "action_id.h"
#include "direction_helpers.h"

class CItem;
class CGame;

using hb::shared::direction::direction;

namespace hb::client::config
{
constexpr int PlayerNameLength = 12;
constexpr int PlayerMaxMagicType = 100;
constexpr int PlayerMaxSkillType = 60;
} // namespace hb::client::config

class CPlayer
{
public:
    CPlayer();
    ~CPlayer();
    void reset();
    /// <summary>Drops an unsent knockback so a respawn or new map never replays it to the server.</summary>
    /// <tags>knockback, motion</tags>
    void clear_pending_knockback();

    CPlayerController m_Controller;

    std::string m_player_name;
    short m_player_object_id;
    short m_player_type;
    short m_player_x, m_player_y;
    direction m_player_dir;
    short m_damage_move;
    int m_damage_move_amount;

    int m_hp, m_mp, m_sp, m_hunger_status;
    bool m_stats_initialized = false;

    int m_str, m_vit, m_dex, m_int, m_mag, m_charisma;
    int m_angelic_str, m_angelic_int, m_angelic_dex, m_angelic_mag;

    int m_level;
    uint32_t m_exp;
    int m_lu_point;
    int16_t m_lu_str, m_lu_vit, m_lu_dex, m_lu_int, m_lu_mag, m_lu_char;
    int8_t m_stat_mod_str, m_stat_mod_vit, m_stat_mod_dex, m_stat_mod_int, m_stat_mod_mag, m_stat_mod_chr;

    int m_ac, m_thac0;
    hb::shared::entity::PlayerStatus m_playerStatus;
    int m_pk_count, m_enemy_kill_count, m_reward_gold, m_contribution;
    int m_super_attack_left, m_special_ability_type, m_special_ability_time_left_sec;

    hb::shared::entity::PlayerAppearance m_playerAppearance;

    hb::shared::entity::PlayerStatus m_illusionStatus;
    hb::shared::entity::PlayerAppearance m_illusionAppearance;
    int8_t m_gender, m_skin_col, m_hair_style, m_hair_col, m_under_col;

    std::array<int8_t, hb::client::config::PlayerMaxMagicType> m_magic_mastery{};
    std::array<uint8_t, hb::client::config::PlayerMaxSkillType> m_skill_mastery{};

    bool m_is_poisoned, m_is_confusion, m_paralyze;
    bool m_is_combat_mode, m_is_safe_attack_mode, m_force_attack;
    bool m_super_attack_mode, m_is_special_ability_enabled;
    bool m_hunter, m_aresden, m_citizen;

    bool m_is_gm_mode = false;

    int m_crusade_duty, m_war_contribution, m_construction_point;
    int m_construct_loc_x, m_construct_loc_y;

    std::array<std::unique_ptr<CItem>, hb::shared::limits::MaxItems> m_item_list;

    std::array<std::unique_ptr<CItem>, hb::shared::limits::MaxBankItems> m_bank_list;
};

namespace hb::client
{
	/// <summary>Returns the experience the player needs to reach the given level.</summary>
	/// <tags>level, experience, formula</tags>
	uint32_t get_level_exp(CGame* game, int level);
}
